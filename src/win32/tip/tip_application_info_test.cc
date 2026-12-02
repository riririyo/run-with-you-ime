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

#include <string>

#include "protocol/commands.pb.h"
#include "testing/gunit.h"

namespace mozc {
namespace win32 {
namespace tsf {
namespace {

TEST(TipApplicationInfoTest, IsBrowserExeName) {
  EXPECT_TRUE(IsBrowserExeName("chrome.exe"));
  EXPECT_TRUE(IsBrowserExeName("MSEDGE.EXE"));
  EXPECT_TRUE(IsBrowserExeName("C:\\Program Files\\Mozilla Firefox\\firefox.exe"));
  EXPECT_FALSE(IsBrowserExeName("slack.exe"));
  EXPECT_FALSE(IsBrowserExeName("notepad.exe"));
  EXPECT_FALSE(IsBrowserExeName(""));
}

TEST(TipApplicationInfoTest, TruncateWindowTitle) {
  EXPECT_EQ(TruncateWindowTitle(L"Gmail"), L"Gmail");
  const std::wstring long_title(500, L'a');
  EXPECT_EQ(TruncateWindowTitle(long_title).size(), kMaxWindowTitleUnits);
  // A surrogate pair that would be cut in the middle is dropped whole.
  std::wstring pair_at_end(kMaxWindowTitleUnits - 1, L'a');
  pair_at_end.push_back(static_cast<wchar_t>(0xD83D));
  pair_at_end.push_back(static_cast<wchar_t>(0xDE00));
  pair_at_end.append(L"tail");
  EXPECT_EQ(TruncateWindowTitle(pair_at_end).size(), kMaxWindowTitleUnits - 1);
}

TEST(TipApplicationInfoTest, FillApplicationInfoSetsTheExecutableName) {
  commands::Context context;
  FillApplicationInfo(&context);
  EXPECT_TRUE(context.has_application_exe_name());
  EXPECT_FALSE(context.application_exe_name().empty());
  // No path, and the test runner is not a browser: no caption is sent.
  EXPECT_EQ(context.application_exe_name().find('\\'), std::string::npos);
  EXPECT_FALSE(context.has_foreground_window_title());
  FillApplicationInfo(nullptr);
}

}  // namespace
}  // namespace tsf
}  // namespace win32
}  // namespace mozc
