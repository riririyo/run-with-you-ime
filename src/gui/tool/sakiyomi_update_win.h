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

// sakiyomi stage 6: "更新を確認" (language bar menu). Runs only when the user
// presses the menu item (mozc_tool --mode=update_check). It asks GitHub
// (api.github.com, unauthenticated GET) for the latest release, and only after
// a "yes" downloads the msi and starts msiexec. Nothing the user typed is
// sent; the only request is the version question. On any failure it says
// "確認できませんでした" and ends.

#ifndef MOZC_GUI_TOOL_SAKIYOMI_UPDATE_WIN_H_
#define MOZC_GUI_TOOL_SAKIYOMI_UPDATE_WIN_H_

namespace mozc::gui {

// Returns the process exit code (0 on success or "nothing to do").
int RunUpdateCheck();
// sakiyomi small AI: download the optional model (button in the settings),
// and switch the setting (language bar menu item).
int RunSmallLmDownload();
int RunSmallLmToggle();

}  // namespace mozc::gui

#endif  // MOZC_GUI_TOOL_SAKIYOMI_UPDATE_WIN_H_
