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

#include "base/sakiyomi_tip_files.h"

#include <string>
#include <vector>

#include "testing/gunit.h"

namespace mozc::sakiyomi_tip {
namespace {

TEST(SakiyomiTipFilesTest, MakeVersionedTipName) {
  EXPECT_EQ(MakeVersionedTipName("mozc_tip64.dll", 0x1a),
            "mozc_tip64_000000000000001a.dll");
  EXPECT_EQ(MakeVersionedTipName("mozc_tip32.dll", 0),
            "mozc_tip32_0000000000000000.dll");
  EXPECT_EQ(MakeVersionedTipName("mozc_tip64.dll", 0x01DB4C2A9F10ABCDull),
            "mozc_tip64_01db4c2a9f10abcd.dll");
  EXPECT_EQ(MakeVersionedTipName("mozc_tip64.dll", 0xFFFFFFFFFFFFFFFFull),
            "mozc_tip64_ffffffffffffffff.dll");
  // The extension is matched case-insensitively and kept as it is.
  EXPECT_EQ(MakeVersionedTipName("MOZC_TIP64.DLL", 0x1a),
            "MOZC_TIP64_000000000000001a.DLL");
  // No ".dll" suffix: append.
  EXPECT_EQ(MakeVersionedTipName("mozc_tip64", 0x1a),
            "mozc_tip64_000000000000001a");
  EXPECT_EQ(MakeVersionedTipName("", 1), "_0000000000000001");
}

TEST(SakiyomiTipFilesTest, MadeNamesAreVersioned) {
  EXPECT_TRUE(IsVersionedTipName(MakeVersionedTipName("mozc_tip64.dll", 42)));
  EXPECT_TRUE(IsVersionedTipName(MakeVersionedTipName("mozc_tip32.dll", 42)));
}

TEST(SakiyomiTipFilesTest, IsVersionedTipName) {
  EXPECT_TRUE(IsVersionedTipName("mozc_tip64_000000000000001a.dll"));
  EXPECT_TRUE(IsVersionedTipName("mozc_tip32_0123456789abcdef.dll"));
  EXPECT_TRUE(IsVersionedTipName("MOZC_TIP64_0123456789ABCDEF.DLL"));
  EXPECT_TRUE(IsVersionedTipName("Mozc_Tip32_0123456789aBcDeF.Dll"));

  EXPECT_FALSE(IsVersionedTipName("mozc_tip64.dll"));
  EXPECT_FALSE(IsVersionedTipName("mozc_tip32.dll"));
  EXPECT_FALSE(IsVersionedTipName("mozc_tip64x.dll"));
  EXPECT_FALSE(IsVersionedTipName("mozc_tip64arm.dll"));
  EXPECT_FALSE(IsVersionedTipName(""));
  EXPECT_FALSE(IsVersionedTipName("mozc_server.exe"));
  // Wrong number of hex digits.
  EXPECT_FALSE(IsVersionedTipName("mozc_tip64_000000000000001.dll"));
  EXPECT_FALSE(IsVersionedTipName("mozc_tip64_000000000000001a0.dll"));
  // Not hex.
  EXPECT_FALSE(IsVersionedTipName("mozc_tip64_000000000000001g.dll"));
  EXPECT_FALSE(IsVersionedTipName("mozc_tip64_00000000000000-1.dll"));
  // Other bitness or prefix.
  EXPECT_FALSE(IsVersionedTipName("mozc_tip16_000000000000001a.dll"));
  EXPECT_FALSE(IsVersionedTipName("xmozc_tip64_00000000000001a.dll"));
  // Wrong extension or trailing characters.
  EXPECT_FALSE(IsVersionedTipName("mozc_tip64_000000000000001a.exe"));
  EXPECT_FALSE(IsVersionedTipName("mozc_tip64_000000000000001a.dll.bak"));
  EXPECT_FALSE(IsVersionedTipName("mozc_tip64_000000000000001a"));
}

TEST(SakiyomiTipFilesTest, TipFilesToRemove) {
  const std::vector<std::string> files = {
      "mozc_tip64.dll",
      "mozc_tip64_0000000000000001.dll",
      "mozc_tip32_0000000000000001.dll",
      "mozc_tip64x.dll",
      "mozc_tip64_0000000000000002.dll",
      "mozc_tip32_0000000000000002.dll",
      "mozc_tip64arm.dll",
      "mozc_server.exe",
  };
  const std::vector<std::string> keep = {
      "MOZC_TIP64_0000000000000002.DLL",
      "mozc_tip32_0000000000000002.dll",
  };
  const std::vector<std::string> expected = {
      "mozc_tip64_0000000000000001.dll",
      "mozc_tip32_0000000000000001.dll",
  };
  EXPECT_EQ(TipFilesToRemove(files, keep), expected);
}

TEST(SakiyomiTipFilesTest, TipFilesToRemoveWithoutKeep) {
  const std::vector<std::string> files = {
      "mozc_tip32_0000000000000002.dll",
      "mozc_tip32.dll",
      "mozc_tip64_0000000000000001.dll",
  };
  const std::vector<std::string> expected = {
      "mozc_tip32_0000000000000002.dll",
      "mozc_tip64_0000000000000001.dll",
  };
  EXPECT_EQ(TipFilesToRemove(files, {}), expected);
  EXPECT_TRUE(TipFilesToRemove({}, {}).empty());
}

}  // namespace
}  // namespace mozc::sakiyomi_tip
