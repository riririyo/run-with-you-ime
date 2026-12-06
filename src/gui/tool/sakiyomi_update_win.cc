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

#include "gui/tool/sakiyomi_update_win.h"

#include <cstddef>
#include <string>

#include "base/file_util.h"
#include "base/sakiyomi_update.h"
#include "base/small_lm_model.h"
#include "client/client.h"
#include "client/client_interface.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"

#ifdef _WIN32

#include <windows.h>
#include <winhttp.h>
#include <wininet.h>
#include <wincrypt.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "wininet.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")

namespace mozc::gui {
namespace {

namespace upd = ::mozc::sakiyomi_update;

constexpr DWORD kTimeoutMs = 10000;
constexpr size_t kMaxJsonBytes = 1 << 20;            // 1 MiB
constexpr uint64_t kMaxMsiBytes = 400ull << 20;      // 400 MiB

std::wstring Widen(const std::string& s) {
  if (s.empty()) return L"";
  const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(),
                                      static_cast<int>(s.size()), nullptr, 0);
  std::wstring out(static_cast<size_t>(n), L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                        out.data(), n);
  return out;
}

void Say(const wchar_t* text, UINT icon = MB_ICONINFORMATION) {
  ::MessageBoxW(nullptr, text, L"sakiyomi",
                MB_OK | icon | MB_SETFOREGROUND | MB_TOPMOST);
}

// A failure: the text (with the detail line) and the way out that always
// works, the download page in the browser. "はい" opens it.
void SayFailure(const std::wstring& text, const char* page_url) {
  const std::wstring full =
      text + L"\n\nブラウザでダウンロードページを開きますか？\n"
             L"（はい＝ブラウザで開く　いいえ＝閉じる）";
  const int answer = ::MessageBoxW(
      nullptr, full.c_str(), L"sakiyomi",
      MB_YESNO | MB_ICONWARNING | MB_SETFOREGROUND | MB_TOPMOST);
  if (answer == IDYES) {
    ::ShellExecuteW(nullptr, L"open", Widen(page_url).c_str(), nullptr, nullptr,
                    SW_SHOWNORMAL);
  }
}

#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3 0x00002000
#endif

std::string Detail(const char* call, DWORD error) {
  return std::string(call) + " " + std::to_string(error);
}

// One try with the given proxy mode. `*failed_before_data` is true when the
// failure happened before the first byte reached `sink` (so a retry is safe).
bool HttpGetOnce(const std::string& url, const std::wstring& extra_headers,
                 const std::function<bool(const char*, DWORD)>& sink,
                 DWORD access_type, const std::wstring* named_proxy,
                 bool set_protocols, std::string* detail,
                 bool* failed_before_data) {
  *failed_before_data = true;
  const std::wstring wurl = Widen(url);
  URL_COMPONENTSW parts = {};
  parts.dwStructSize = sizeof(parts);
  wchar_t host[256] = {};
  wchar_t path[2048] = {};
  parts.lpszHostName = host;
  parts.dwHostNameLength = 255;
  parts.lpszUrlPath = path;
  parts.dwUrlPathLength = 2047;
  if (!::WinHttpCrackUrl(wurl.c_str(), 0, 0, &parts)) {
    *detail = Detail("WinHttpCrackUrl", ::GetLastError());
    *failed_before_data = false;
    return false;
  }
  if (parts.nScheme != INTERNET_SCHEME_HTTPS) {
    *detail = "not https";
    *failed_before_data = false;
    return false;
  }

  HINTERNET session = ::WinHttpOpen(
      L"sakiyomi-update-check", access_type,
      named_proxy != nullptr ? named_proxy->c_str() : WINHTTP_NO_PROXY_NAME,
      WINHTTP_NO_PROXY_BYPASS, 0);
  if (session == nullptr) {
    *detail = Detail("WinHttpOpen", ::GetLastError());
    return false;
  }
  ::WinHttpSetTimeouts(session, kTimeoutMs, kTimeoutMs, kTimeoutMs, kTimeoutMs);
  // Ask for TLS 1.2 / 1.3 explicitly (older Windows 10 builds do not enable
  // them for WinHTTP by default). If 1.3 is not known to this Windows, 1.2
  // alone; if even that fails, keep the system default.
  if (set_protocols) {
    DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 |
                      WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
    if (!::WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS,
                            &protocols, sizeof(protocols))) {
      protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
      ::WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols,
                         sizeof(protocols));
    }
  }

  bool ok = false;
  HINTERNET connect = ::WinHttpConnect(session, host, parts.nPort, 0);
  HINTERNET request = nullptr;
  if (connect == nullptr) {
    *detail = Detail("WinHttpConnect", ::GetLastError());
  } else {
    request = ::WinHttpOpenRequest(connect, L"GET", path, nullptr,
                                   WINHTTP_NO_REFERER,
                                   WINHTTP_DEFAULT_ACCEPT_TYPES,
                                   WINHTTP_FLAG_SECURE);
    if (request == nullptr) {
      *detail = Detail("WinHttpOpenRequest", ::GetLastError());
    }
  }
  if (request != nullptr) {
    const wchar_t* headers =
        extra_headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS
                              : extra_headers.c_str();
    const DWORD header_len =
        extra_headers.empty() ? 0 : static_cast<DWORD>(extra_headers.size());
    if (!::WinHttpSendRequest(request, headers, header_len,
                              WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
      *detail = Detail("WinHttpSendRequest", ::GetLastError());
    } else if (!::WinHttpReceiveResponse(request, nullptr)) {
      *detail = Detail("WinHttpReceiveResponse", ::GetLastError());
    } else {
      DWORD status = 0;
      DWORD size = sizeof(status);
      if (!::WinHttpQueryHeaders(
              request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
              WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
              WINHTTP_NO_HEADER_INDEX)) {
        *detail = Detail("WinHttpQueryHeaders", ::GetLastError());
      } else if (status != 200) {
        *detail = "HTTP " + std::to_string(status);
        *failed_before_data = false;
      } else {
        ok = true;
        char buffer[16384];
        while (true) {
          DWORD got = 0;
          if (!::WinHttpReadData(request, buffer, sizeof(buffer), &got)) {
            *detail = Detail("WinHttpReadData", ::GetLastError());
            ok = false;
            break;
          }
          if (got == 0) break;
          *failed_before_data = false;
          if (!sink(buffer, got)) {
            *detail = "stopped (size limit or write error)";
            ok = false;
            break;
          }
        }
      }
    }
  }
  if (request != nullptr) ::WinHttpCloseHandle(request);
  if (connect != nullptr) ::WinHttpCloseHandle(connect);
  ::WinHttpCloseHandle(session);
  return ok;
}

// The proxy that the browser uses: the manual proxy of the user's Internet
// options, or the one that the auto-config (PAC) script names for `url`.
// Returns false when there is none.
bool ResolveBrowserProxy(const std::string& url, std::wstring* proxy) {
  WINHTTP_CURRENT_USER_IE_PROXY_CONFIG ie = {};
  if (!::WinHttpGetIEProxyConfigForCurrentUser(&ie)) return false;
  proxy->clear();
  if (ie.lpszProxy != nullptr && ie.lpszProxy[0] != L'\0') {
    *proxy = ie.lpszProxy;
  } else if (ie.lpszAutoConfigUrl != nullptr &&
             ie.lpszAutoConfigUrl[0] != L'\0') {
    HINTERNET session =
        ::WinHttpOpen(L"sakiyomi-update-check", WINHTTP_ACCESS_TYPE_NO_PROXY,
                      WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session != nullptr) {
      ::WinHttpSetTimeouts(session, kTimeoutMs, kTimeoutMs, kTimeoutMs,
                           kTimeoutMs);
      WINHTTP_AUTOPROXY_OPTIONS options = {};
      options.dwFlags = WINHTTP_AUTOPROXY_CONFIG_URL;
      options.lpszAutoConfigUrl = ie.lpszAutoConfigUrl;
      options.fAutoLogonIfChallenged = TRUE;
      WINHTTP_PROXY_INFO info = {};
      const std::wstring wurl = Widen(url);
      if (::WinHttpGetProxyForUrl(session, wurl.c_str(), &options, &info)) {
        if (info.lpszProxy != nullptr) *proxy = info.lpszProxy;
        if (info.lpszProxy != nullptr) ::GlobalFree(info.lpszProxy);
        if (info.lpszProxyBypass != nullptr) ::GlobalFree(info.lpszProxyBypass);
      }
      ::WinHttpCloseHandle(session);
    }
  }
  if (ie.lpszProxy != nullptr) ::GlobalFree(ie.lpszProxy);
  if (ie.lpszProxyBypass != nullptr) ::GlobalFree(ie.lpszProxyBypass);
  if (ie.lpszAutoConfigUrl != nullptr) ::GlobalFree(ie.lpszAutoConfigUrl);
  return !proxy->empty();
}

// Second way: WinINet (what Internet Explorer / many installers use).
bool HttpGetWinInet(const std::string& url, const std::wstring& extra_headers,
                    const std::function<bool(const char*, DWORD)>& sink,
                    std::string* detail, bool* failed_before_data) {
  *failed_before_data = true;
  HINTERNET session = ::InternetOpenW(L"sakiyomi-update-check",
                                      INTERNET_OPEN_TYPE_PRECONFIG, nullptr,
                                      nullptr, 0);
  if (session == nullptr) {
    *detail = Detail("InternetOpen", ::GetLastError());
    return false;
  }
  DWORD timeout = kTimeoutMs;
  ::InternetSetOptionW(session, INTERNET_OPTION_CONNECT_TIMEOUT, &timeout,
                       sizeof(timeout));
  ::InternetSetOptionW(session, INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout,
                       sizeof(timeout));
  const std::wstring wurl = Widen(url);
  HINTERNET file = ::InternetOpenUrlW(
      session, wurl.c_str(), extra_headers.empty() ? nullptr : extra_headers.c_str(),
      extra_headers.empty() ? 0 : static_cast<DWORD>(extra_headers.size()),
      INTERNET_FLAG_SECURE | INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE |
          INTERNET_FLAG_NO_UI,
      0);
  bool ok = false;
  if (file == nullptr) {
    *detail = Detail("InternetOpenUrl", ::GetLastError());
  } else {
    DWORD status = 0;
    DWORD size = sizeof(status);
    if (!::HttpQueryInfoW(file, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER,
                          &status, &size, nullptr)) {
      *detail = Detail("HttpQueryInfo", ::GetLastError());
    } else if (status != 200) {
      *detail = "HTTP " + std::to_string(status);
      *failed_before_data = false;
    } else {
      ok = true;
      char buffer[16384];
      while (true) {
        DWORD got = 0;
        if (!::InternetReadFile(file, buffer, sizeof(buffer), &got)) {
          *detail = Detail("InternetReadFile", ::GetLastError());
          ok = false;
          break;
        }
        if (got == 0) break;
        *failed_before_data = false;
        if (!sink(buffer, got)) {
          *detail = "stopped (size limit or write error)";
          ok = false;
          break;
        }
      }
    }
    ::InternetCloseHandle(file);
  }
  ::InternetCloseHandle(session);
  return ok;
}

// Third way: the curl.exe that comes with Windows 10 (1803) and later.
// Only the URL (already checked to be https) and fixed header text are given
// on the command line; nothing about the user.
bool HttpGetCurl(const std::string& url, const std::wstring& extra_headers,
                 const std::function<bool(const char*, DWORD)>& sink,
                 std::string* detail, bool* failed_before_data) {
  *failed_before_data = true;
  wchar_t windir[MAX_PATH] = {};
  if (::GetWindowsDirectoryW(windir, MAX_PATH) == 0) {
    *detail = Detail("GetWindowsDirectory", ::GetLastError());
    return false;
  }
  std::wstring curl = std::wstring(windir) + L"\\System32\\curl.exe";
  BOOL wow64 = FALSE;
  if (::IsWow64Process(::GetCurrentProcess(), &wow64) && wow64) {
    curl = std::wstring(windir) + L"\\Sysnative\\curl.exe";  // 64-bit one
  }
  if (::GetFileAttributesW(curl.c_str()) == INVALID_FILE_ATTRIBUTES) {
    *detail = "curl.exe not found";
    return false;
  }
  wchar_t temp_dir[MAX_PATH] = {};
  wchar_t temp_file[MAX_PATH] = {};
  if (::GetTempPathW(MAX_PATH, temp_dir) == 0 ||
      ::GetTempFileNameW(temp_dir, L"sky", 0, temp_file) == 0) {
    *detail = Detail("GetTempFileName", ::GetLastError());
    return false;
  }
  // The headers of the callers are fixed strings of one line each.
  std::wstring header = extra_headers;
  while (!header.empty() && (header.back() == L'\r' || header.back() == L'\n')) {
    header.pop_back();
  }
  const bool api_call = !header.empty();
  std::wstring cmd = L"\"" + curl + L"\" -fsSL --proto =https "
                     L"--proto-redir =https --connect-timeout 20 --max-time " +
                     (api_call ? L"60" : L"900");
  if (api_call) cmd += L" -H \"" + header + L"\"";
  cmd += L" -o \"" + std::wstring(temp_file) + L"\" \"" + Widen(url) + L"\"";

  STARTUPINFOW si = {};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi = {};
  std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
  mutable_cmd.push_back(L'\0');
  if (!::CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
    *detail = Detail("CreateProcess curl", ::GetLastError());
    ::DeleteFileW(temp_file);
    return false;
  }
  const DWORD waited = ::WaitForSingleObject(pi.hProcess, api_call ? 70000 : 960000);
  DWORD exit_code = 1;
  if (waited != WAIT_OBJECT_0) {
    ::TerminateProcess(pi.hProcess, 1);
    *detail = "curl timed out";
  } else {
    ::GetExitCodeProcess(pi.hProcess, &exit_code);
    if (exit_code != 0) *detail = "curl exit " + std::to_string(exit_code);
  }
  ::CloseHandle(pi.hThread);
  ::CloseHandle(pi.hProcess);

  bool ok = false;
  if (waited == WAIT_OBJECT_0 && exit_code == 0) {
    HANDLE f = ::CreateFileW(temp_file, GENERIC_READ, FILE_SHARE_READ, nullptr,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
      *detail = Detail("open curl output", ::GetLastError());
    } else {
      ok = true;
      char buffer[16384];
      while (true) {
        DWORD got = 0;
        if (!::ReadFile(f, buffer, sizeof(buffer), &got, nullptr)) {
          *detail = Detail("read curl output", ::GetLastError());
          ok = false;
          break;
        }
        if (got == 0) break;
        *failed_before_data = false;
        if (!sink(buffer, got)) {
          *detail = "stopped (size limit or write error)";
          ok = false;
          break;
        }
      }
      ::CloseHandle(f);
    }
  }
  ::DeleteFileW(temp_file);
  return ok;
}

// GET `url` (https only). The body goes to `sink`, which returns false to
// stop (too big). Returns true only for HTTP 200 and a complete body. On
// failure `*detail` lists every attempt with its error. The ways, in order
// (each is tried only while no data has reached `sink` yet):
//   1. WinHTTP with the system proxy settings (automatic detection), TLS 1.2/1.3
//   2. WinHTTP with the default (netsh winhttp) proxy, system TLS defaults
//   3. WinHTTP direct, system TLS defaults
//   4. WinHTTP with the proxy of the user's Internet options (manual / PAC)
//   5. WinINet
//   6. curl.exe of Windows
bool HttpGet(const std::string& url, const std::wstring& extra_headers,
             const std::function<bool(const char*, DWORD)>& sink,
             std::string* detail) {
  if (url.rfind("https://", 0) != 0) {
    *detail = "not https";
    return false;
  }
  std::string all;
  const auto note = [&all](const char* name, const std::string& d) {
    if (!all.empty()) all += " / ";
    all += std::string(name) + ": " + d;
  };
  bool before_data = true;
  std::string d;
  if (HttpGetOnce(url, extra_headers, sink,
                  WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, true, &d,
                  &before_data)) {
    return true;
  }
  note("WinHTTP", d);
  if (!before_data) {
    *detail = all;
    return false;
  }
  if (HttpGetOnce(url, extra_headers, sink, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                  nullptr, false, &d, &before_data)) {
    return true;
  }
  note("WinHTTP default proxy, system TLS", d);
  if (!before_data) {
    *detail = all;
    return false;
  }
  if (HttpGetOnce(url, extra_headers, sink, WINHTTP_ACCESS_TYPE_NO_PROXY,
                  nullptr, false, &d, &before_data)) {
    return true;
  }
  note("WinHTTP direct", d);
  if (!before_data) {
    *detail = all;
    return false;
  }
  std::wstring proxy;
  if (ResolveBrowserProxy(url, &proxy)) {
    if (HttpGetOnce(url, extra_headers, sink, WINHTTP_ACCESS_TYPE_NAMED_PROXY,
                    &proxy, true, &d, &before_data)) {
      return true;
    }
    note("browser proxy", d);
    if (!before_data) {
      *detail = all;
      return false;
    }
  }
  if (HttpGetWinInet(url, extra_headers, sink, &d, &before_data)) return true;
  note("WinINet", d);
  if (!before_data) {
    *detail = all;
    return false;
  }
  if (HttpGetCurl(url, extra_headers, sink, &d, &before_data)) return true;
  note("curl", d);
  *detail = all;
  return false;
}

// Where this process runs: integrity level, AppContainer or not, and the
// parent process exe name. Only added to the failure detail line.
std::string ProcessContext() {
  std::string out;
  HANDLE token = nullptr;
  if (::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) {
    DWORD size = 0;
    ::GetTokenInformation(token, TokenIntegrityLevel, nullptr, 0, &size);
    if (size > 0) {
      std::string buf(size, '\0');
      auto* label = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(buf.data());
      if (::GetTokenInformation(token, TokenIntegrityLevel, label, size,
                                &size)) {
        const DWORD count = *::GetSidSubAuthorityCount(label->Label.Sid);
        const DWORD rid =
            *::GetSidSubAuthority(label->Label.Sid, count > 0 ? count - 1 : 0);
        out += "IL=";
        if (rid < SECURITY_MANDATORY_MEDIUM_RID) {
          out += "low";
        } else if (rid < SECURITY_MANDATORY_HIGH_RID) {
          out += "medium";
        } else {
          out += "high";
        }
      }
    }
    DWORD app = 0;
    DWORD got = 0;
    if (::GetTokenInformation(token, TokenIsAppContainer, &app, sizeof(app),
                              &got)) {
      out += app ? " appcontainer=yes" : " appcontainer=no";
    }
    ::CloseHandle(token);
  }
  // Parent process exe name.
  const DWORD me = ::GetCurrentProcessId();
  HANDLE snap = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap != INVALID_HANDLE_VALUE) {
    PROCESSENTRY32W e = {};
    e.dwSize = sizeof(e);
    DWORD parent = 0;
    if (::Process32FirstW(snap, &e)) {
      do {
        if (e.th32ProcessID == me) {
          parent = e.th32ParentProcessID;
          break;
        }
      } while (::Process32NextW(snap, &e));
    }
    if (parent != 0 && ::Process32FirstW(snap, &e)) {
      do {
        if (e.th32ProcessID == parent) {
          std::wstring name = e.szExeFile;
          out += " parent=";
          for (const wchar_t c : name) {
            out.push_back(c < 128 ? static_cast<char>(c) : '?');
          }
          break;
        }
      } while (::Process32NextW(snap, &e));
    }
    ::CloseHandle(snap);
  }
  return out;
}

std::wstring DetailLine(const std::string& detail) {
  if (detail.empty()) return L"";
  const std::string ctx = ProcessContext();
  return L"\n（詳細: " + Widen(detail) +
         (ctx.empty() ? L"" : L" / " + Widen(ctx)) + L"）";
}

bool Sha256OfFile(const std::wstring& file, std::string* hex) {
  HANDLE h = ::CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  HCRYPTPROV prov = 0;
  HCRYPTHASH hash = 0;
  bool ok = false;
  if (::CryptAcquireContextW(&prov, nullptr, nullptr, PROV_RSA_AES,
                             CRYPT_VERIFYCONTEXT) &&
      ::CryptCreateHash(prov, CALG_SHA_256, 0, 0, &hash)) {
    char buffer[65536];
    ok = true;
    while (true) {
      DWORD got = 0;
      if (!::ReadFile(h, buffer, sizeof(buffer), &got, nullptr)) {
        ok = false;
        break;
      }
      if (got == 0) break;
      if (!::CryptHashData(hash, reinterpret_cast<BYTE*>(buffer), got, 0)) {
        ok = false;
        break;
      }
    }
    if (ok) {
      BYTE digest[32];
      DWORD len = sizeof(digest);
      if (::CryptGetHashParam(hash, HP_HASHVAL, digest, &len, 0) && len == 32) {
        static const char kHex[] = "0123456789abcdef";
        hex->clear();
        for (BYTE b : digest) {
          hex->push_back(kHex[b >> 4]);
          hex->push_back(kHex[b & 15]);
        }
      } else {
        ok = false;
      }
    }
  }
  if (hash != 0) ::CryptDestroyHash(hash);
  if (prov != 0) ::CryptReleaseContext(prov, 0);
  ::CloseHandle(h);
  return ok;
}

}  // namespace

int RunUpdateCheck() {
  // 1. Ask for the latest release. Only this question is sent.
  std::string json;
  std::string detail;
  const bool got = HttpGet(
      upd::kLatestReleaseApiUrl, L"Accept: application/vnd.github+json\r\n",
      [&json](const char* data, DWORD size) {
        if (json.size() + size > kMaxJsonBytes) return false;
        json.append(data, size);
        return true;
      },
      &detail);
  upd::ReleaseInfo info;
  if (!got || !upd::ParseLatestRelease(json, &info)) {
    if (got) detail = "release data could not be read";
    SayFailure(std::wstring(L"確認できませんでした。\n\nネットワークにつながっているか確認して、"
                            L"もう一度試してください。") +
                   DetailLine(detail),
               upd::kLatestReleasePageUrl);
    return 0;
  }

  // 2. Is it newer?
  if (!upd::IsNewer(upd::CurrentBuildId(), info.tag)) {
    Say(L"いま入っている版が最新です。");
    return 0;
  }
  if (!upd::IsTrustedDownloadUrl(info.msi_url)) {
    Say(L"確認できませんでした。（ダウンロード先が正しくありません）",
        MB_ICONWARNING);
    return 0;
  }

  // 3. Ask. Nothing is downloaded before "yes".
  const int answer = ::MessageBoxW(
      nullptr, L"新しい版があります。ダウンロードして入れますか？", L"sakiyomi",
      MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND | MB_TOPMOST);
  if (answer != IDYES) return 0;

  // 4. Download to a temporary folder.
  wchar_t temp[MAX_PATH + 2] = {};
  const DWORD temp_len = ::GetTempPathW(MAX_PATH, temp);
  if (temp_len == 0 || temp_len > MAX_PATH) {
    Say(L"ダウンロードできませんでした。", MB_ICONWARNING);
    return 0;
  }
  const std::wstring dir = std::wstring(temp) + L"sakiyomi-update\\";
  ::CreateDirectoryW(dir.c_str(), nullptr);
  const std::wstring file = dir + L"sakiyomi.msi";
  HANDLE out = ::CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (out == INVALID_HANDLE_VALUE) {
    Say(L"ダウンロードできませんでした。", MB_ICONWARNING);
    return 0;
  }
  uint64_t total = 0;
  std::string download_detail;
  const bool downloaded = HttpGet(
      info.msi_url, L"",
      [&](const char* data, DWORD size) {
        total += size;
        if (total > kMaxMsiBytes) return false;
        DWORD written = 0;
        return ::WriteFile(out, data, size, &written, nullptr) != 0 &&
               written == size;
      },
      &download_detail);
  ::CloseHandle(out);
  if (!downloaded || total == 0) {
    ::DeleteFileW(file.c_str());
    SayFailure(std::wstring(L"ダウンロードできませんでした。") +
                   DetailLine(download_detail),
               upd::kLatestReleasePageUrl);
    return 0;
  }

  // 5. When GitHub gave a checksum, it must match.
  if (!info.msi_sha256.empty()) {
    std::string actual;
    if (!Sha256OfFile(file, &actual) || actual != info.msi_sha256) {
      ::DeleteFileW(file.c_str());
      Say(L"ダウンロードしたファイルを確認できませんでした。入れずに終わります。",
          MB_ICONWARNING);
      return 0;
    }
  }

  // 6. Run the installer (it asks for permission by itself).
  const std::wstring args = L"/i \"" + file + L"\"";
  const HINSTANCE result = ::ShellExecuteW(nullptr, L"open", L"msiexec.exe",
                                           args.c_str(), nullptr, SW_SHOWNORMAL);
  if (reinterpret_cast<INT_PTR>(result) <= 32) {
    Say(L"インストーラーを開始できませんでした。", MB_ICONWARNING);
  }
  return 0;
}

// sakiyomi small AI: the "download the model" button. Asks first (size and
// source are shown), downloads to a .part file, checks size and SHA-256, and
// only then gives it its final name.
int RunSmallLmDownload() {
  namespace sm = ::mozc::small_lm_model;
  if (sm::Present()) {
    Say(L"小さなAIのモデルはすでに入っています。");
    return 0;
  }
  const int answer = ::MessageBoxW(
      nullptr,
      L"小さなAI（次の言葉の予測を良くする）のモデルをダウンロードします。\n\n"
      L"・大きさ: 約103MB\n"
      L"・入手先: github.com/riririyo/run-with-you-ime の small-lm-v1\n"
      L"  （llm-jp-3-150m, Apache-2.0）\n"
      L"・送るのは「ダウンロードしたい」という要求だけです。入力した文字は送りません。\n\n"
      L"ダウンロードしますか？",
      L"sakiyomi", MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND | MB_TOPMOST);
  if (answer != IDYES) return 0;

  mozc::FileUtil::CreateDirectory(sm::Directory()).IgnoreError();
  const std::wstring final_path = Widen(sm::Path());
  const std::wstring part_path = final_path + L".part";
  HANDLE out = ::CreateFileW(part_path.c_str(), GENERIC_WRITE, 0, nullptr,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (out == INVALID_HANDLE_VALUE) {
    Say(L"ダウンロードできませんでした。", MB_ICONWARNING);
    return 0;
  }
  // GitHub release downloads can take a while; the idle timeouts of HttpGet
  // still apply to each read.
  uint64_t total = 0;
  std::string detail;
  const bool downloaded = HttpGet(
      sm::kUrl, L"",
      [&](const char* data, DWORD size) {
        total += size;
        if (total > static_cast<uint64_t>(sm::kBytes)) return false;
        DWORD written = 0;
        return ::WriteFile(out, data, size, &written, nullptr) != 0 &&
               written == size;
      },
      &detail);
  ::CloseHandle(out);
  if (!downloaded || total != static_cast<uint64_t>(sm::kBytes)) {
    ::DeleteFileW(part_path.c_str());
    if (downloaded) detail = "size " + std::to_string(total);
    SayFailure(std::wstring(L"ダウンロードできませんでした。\n\n"
                            L"ネットワークを確認して、もう一度試してください。") +
                   DetailLine(detail),
               "https://github.com/riririyo/run-with-you-ime/releases/tag/small-lm-v1");
    return 0;
  }
  std::string actual;
  if (!Sha256OfFile(part_path, &actual) || actual != sm::kSha256) {
    ::DeleteFileW(part_path.c_str());
    Say(L"ダウンロードしたファイルを確認できませんでした。使わずに消しました。",
        MB_ICONWARNING);
    return 0;
  }
  if (!::MoveFileExW(part_path.c_str(), final_path.c_str(),
                     MOVEFILE_REPLACE_EXISTING)) {
    ::DeleteFileW(part_path.c_str());
    Say(L"保存できませんでした。", MB_ICONWARNING);
    return 0;
  }
  Say(L"ダウンロードできました。\n設定の「小さなAI」をオンにすると使われます。");
  return 0;
}

// sakiyomi small AI: the tray / language bar item. Switches the setting. When
// it is turned on and the model is missing, the download is offered first.
int RunSmallLmToggle() {
  namespace sm = ::mozc::small_lm_model;
  std::unique_ptr<mozc::client::ClientInterface> client =
      mozc::client::ClientFactory::NewClient();
  mozc::config::Config config;
  if (!client->CheckVersionOrRestartServer() || !client->GetConfig(&config)) {
    Say(L"設定を読めませんでした。", MB_ICONWARNING);
    return 0;
  }
  const mozc::config::Config before = config;
  const bool turn_on = !config.run_with_you_small_lm();
  if (turn_on && !sm::Present()) {
    RunSmallLmDownload();
    if (!sm::Present()) return 0;
  }
  config.set_run_with_you_small_lm(turn_on);
  mozc::config::Config committed;
  const auto result = client->CompareAndSetConfig(before, config, &committed);
  if (result != mozc::commands::Output::CONFIG_UPDATE_SUCCESS &&
      result != mozc::commands::Output::CONFIG_UPDATE_UNKNOWN) {
    Say(L"設定を保存できませんでした。", MB_ICONWARNING);
    return 0;
  }
  Say(turn_on ? L"小さなAIをオンにしました。\nこのPCで遅いと自動で止まります。"
              : L"小さなAIをオフにしました。");
  return 0;
}

}  // namespace mozc::gui

#else  // _WIN32

namespace mozc::gui {
int RunUpdateCheck() { return 1; }
int RunSmallLmDownload() { return 1; }
int RunSmallLmToggle() { return 1; }
}  // namespace mozc::gui

#endif  // _WIN32
