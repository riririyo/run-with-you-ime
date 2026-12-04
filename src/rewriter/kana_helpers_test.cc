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

#include "rewriter/kana_helpers.h"

#include "testing/gunit.h"

namespace mozc::rewrite {
namespace {

TEST(KanaHelpersTest, TeIi) {
  EXPECT_TRUE(IsAuxiliaryKana("食べても", "いい"));
  EXPECT_TRUE(IsAuxiliaryKana("見て", "いいですか"));
  EXPECT_TRUE(IsAuxiliaryKana("これで", "いい"));
  // 天気がいい: not an auxiliary use.
  EXPECT_FALSE(IsAuxiliaryKana("天気が", "いい"));
  EXPECT_FALSE(IsAuxiliaryKana("", "いい"));
}

TEST(KanaHelpersTest, TeKudasai) {
  EXPECT_TRUE(IsAuxiliaryKana("確認して", "ください"));
  EXPECT_TRUE(IsAuxiliaryKana("読んで", "くださいね"));
  EXPECT_FALSE(IsAuxiliaryKana("これを", "ください"));
}

TEST(KanaHelpersTest, FormalNouns) {
  EXPECT_TRUE(IsAuxiliaryKana("勉強する", "ことが"));
  EXPECT_TRUE(IsAuxiliaryKana("行く", "とき"));
  EXPECT_TRUE(IsAuxiliaryKana("駅に着いた", "ところ"));
  EXPECT_TRUE(IsAuxiliaryKana("忙しくない", "ときは"));
  // After a noun + の the real noun (事, 時, 所) is meant.
  EXPECT_FALSE(IsAuxiliaryKana("彼の", "こと"));
  EXPECT_FALSE(IsAuxiliaryKana("あの", "ところ"));
  // Different words that only start with the same kana.
  EXPECT_FALSE(IsAuxiliaryKana("話す", "ことば"));
  EXPECT_FALSE(IsAuxiliaryKana("走る", "ときめき"));
  EXPECT_FALSE(IsAuxiliaryKana("食べる", "ところてん"));
}

}  // namespace
}  // namespace mozc::rewrite
