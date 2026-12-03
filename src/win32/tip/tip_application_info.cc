// Copyright 2026 Run with you contributors (BSD-3-Clause, same terms as Mozc).
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
//     * Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//     * Redistributions in binary form must reproduce the above
// copyright notice, this list of conditions and the following disclaimer
// in the documentation and/or other materials provided with the
// distribution.
//     * Neither the name of Google Inc. nor the names of its
// contributors may be used to endorse or promote products derived from
// this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.


#include "win32/tip/tip_application_info.h"

// clang-format off
#include <windows.h>
// clang-format on

#include <cstddef>
#include <string>
#include <string_view>

#include "base/win32/wide_char.h"
#include "protocol/commands.pb.h"

namespace mozc {
namespace win32 {
namespace tsf {
namespace {

constexpr std::string_view kBrowsers[] = {
    "chrome.exe",  "msedge.exe",   "firefox.exe", "brave.exe",
    "vivaldi.exe", "opera.exe",    "arc.exe",     "iexplore.exe",
    "chromium.exe", "thorium.exe", "floorp.exe",  "librewolf.exe",
    "waterfox.exe", "zen.exe",
};

// File name of this process' executable (UTF-8), computed once.
const std::string& CurrentExeName() {
  static const std::string* name = [] {
    wchar_t path[MAX_PATH];
    const DWORD length = ::GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
      return new std::string();
    }
    std::wstring_view full(path, length);
    const size_t slash = full.find_last_of(L"\\/");
    if (slash != std::wstring_view::npos) {
      full.remove_prefix(slash + 1);
    }
    return new std::string(WideToUtf8(full));
  }();
  return *name;
}

}  // namespace

bool ReadClipboardTextIfChanged(std::string* utf8) {
  static DWORD last_sequence = 0;
  const DWORD sequence = ::GetClipboardSequenceNumber();
  if (sequence == 0 || sequence == last_sequence) return false;
  // Do not retry the same clipboard content, whatever happens below.
  last_sequence = sequence;

  static const UINT kExcludeFormat = ::RegisterClipboardFormatW(
      L"ExcludeClipboardContentFromMonitorProcessing");
  static const UINT kHistoryFormat =
      ::RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
  if (!::IsClipboardFormatAvailable(CF_UNICODETEXT)) return false;
  if (kExcludeFormat != 0 && ::IsClipboardFormatAvailable(kExcludeFormat)) {
    return false;
  }
  // The format exists only when the copying application sets it; a value of 0
  // means "do not keep in history".
  const bool has_history_flag =
      kHistoryFormat != 0 && ::IsClipboardFormatAvailable(kHistoryFormat);

  // Never wait for another process that holds the clipboard.
  if (!::OpenClipboard(nullptr)) return false;
  bool ok = false;
  do {
    if (has_history_flag) {
      HANDLE flag = ::GetClipboardData(kHistoryFormat);
      if (flag != nullptr) {
        const void* data = ::GlobalLock(flag);
        if (data != nullptr) {
          const bool allowed = ::GlobalSize(flag) < sizeof(DWORD) ||
                               *static_cast<const DWORD*>(data) != 0;
          ::GlobalUnlock(flag);
          if (!allowed) break;
        }
      }
    }
    HANDLE handle = ::GetClipboardData(CF_UNICODETEXT);
    if (handle == nullptr) break;
    const wchar_t* text = static_cast<const wchar_t*>(::GlobalLock(handle));
    if (text == nullptr) break;
    const size_t bytes = ::GlobalSize(handle);
    size_t length = 0;
    const size_t max_length = bytes / sizeof(wchar_t);
    while (length < max_length && text[length] != L'\0') ++length;
    std::wstring_view view(text, length);
    if (view.size() > kMaxClipboardUnits) {
      // Too long to be a snippet worth keeping.
      ::GlobalUnlock(handle);
      break;
    }
    *utf8 = WideToUtf8(view);
    ::GlobalUnlock(handle);
    ok = !utf8->empty();
  } while (false);
  ::CloseClipboard();
  return ok;
}

bool IsBrowserExeName(std::string_view exe_name) {
  const size_t slash = exe_name.find_last_of("\\/");
  if (slash != std::string_view::npos) {
    exe_name.remove_prefix(slash + 1);
  }
  std::string lower(exe_name);
  for (char& c : lower) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  for (const std::string_view browser : kBrowsers) {
    if (lower == browser) return true;
  }
  return false;
}

std::wstring_view TruncateWindowTitle(std::wstring_view title) {
  if (title.size() <= kMaxWindowTitleUnits) {
    return title;
  }
  size_t length = kMaxWindowTitleUnits;
  // Do not end in the middle of a surrogate pair.
  if (title[length - 1] >= 0xD800 && title[length - 1] <= 0xDBFF) {
    --length;
  }
  return title.substr(0, length);
}

void FillApplicationInfo(commands::Context* context) {
  if (context == nullptr) {
    return;
  }
  const std::string& exe_name = CurrentExeName();
  if (exe_name.empty()) {
    return;
  }
  context->set_application_exe_name(exe_name);
  if (!IsBrowserExeName(exe_name)) {
    return;
  }

  // Only the window of this very process is looked at; the IME never reads
  // captions of other applications.
  const HWND window = ::GetForegroundWindow();
  if (window == nullptr) {
    return;
  }
  DWORD process_id = 0;
  if (::GetWindowThreadProcessId(window, &process_id) == 0 ||
      process_id != ::GetCurrentProcessId()) {
    return;
  }
  wchar_t title[kMaxWindowTitleUnits + 1];
  const int length =
      ::GetWindowTextW(window, title, static_cast<int>(kMaxWindowTitleUnits + 1));
  if (length <= 0) {
    return;
  }
  context->set_foreground_window_title(WideToUtf8(
      TruncateWindowTitle(std::wstring_view(title, static_cast<size_t>(length)))));
}

}  // namespace tsf
}  // namespace win32
}  // namespace mozc
