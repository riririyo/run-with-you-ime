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


// Run with you: tells the server which application the user is typing in.
//
// The TIP is loaded into the application's own process, so the process
// executable name is known without looking at any other application. For web
// browsers the caption of this process' own foreground window is sent too,
// only so that the server can recognise e.g. a tab titled "Gmail". The
// caption is never stored or logged on either side.

#ifndef MOZC_WIN32_TIP_TIP_APPLICATION_INFO_H_
#define MOZC_WIN32_TIP_TIP_APPLICATION_INFO_H_

#include <string>
#include <string_view>

#include "protocol/commands.pb.h"

namespace mozc {
namespace win32 {
namespace tsf {

// True for the executable name (file name or full path, any case) of a major
// web browser, e.g. "chrome.exe".
bool IsBrowserExeName(std::string_view exe_name);

// The longest caption (in UTF-16 code units) that is sent.
constexpr size_t kMaxWindowTitleUnits = 100;

// Cuts a caption to kMaxWindowTitleUnits without splitting a surrogate pair.
std::wstring_view TruncateWindowTitle(std::wstring_view title);

// Sets application_exe_name (always) and foreground_window_title (browsers
// only, and only when the foreground window belongs to this process).
void FillApplicationInfo(commands::Context* context);

// Run with you: the text on the clipboard, when it changed since this process
// last looked (UTF-8, at most kMaxClipboardUnits UTF-16 units; texts that the
// copying application marked as excluded from clipboard history, for example
// by a password manager, are never returned). The first call in a process
// returns the current text. Returns false when there is nothing new.
constexpr size_t kMaxClipboardUnits = 500;
bool ReadClipboardTextIfChanged(std::string* utf8);

}  // namespace tsf
}  // namespace win32
}  // namespace mozc

#endif  // MOZC_WIN32_TIP_TIP_APPLICATION_INFO_H_
