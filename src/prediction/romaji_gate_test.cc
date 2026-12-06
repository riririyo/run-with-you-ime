// Copyright 2010-2021, Google Inc.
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


#include "prediction/romaji_gate.h"

#include <string>

#include "config/config_handler.h"
#include "protocol/commands.pb.h"
#include "testing/gunit.h"

namespace mozc::prediction {
namespace {

std::string Kana(const std::string& typed, bool* ok) {
  const commands::Request request;
  const config::Config config = config::ConfigHandler::DefaultConfig();
  std::string kana;
  *ok = RomajiToKanaStrict(typed, request, config, &kana);
  return kana;
}

TEST(RomajiGateTest, AcceptsCleanRomaji) {
  bool ok = false;
  EXPECT_EQ(Kana("me-rumitekure", &ok), "めーるみてくれ");
  EXPECT_TRUE(ok);
  EXPECT_EQ(Kana("Arigatou", &ok), "ありがとう");
  EXPECT_TRUE(ok);
}

TEST(RomajiGateTest, RejectsLeftoverConsonantsAndOtherText) {
  bool ok = true;
  Kana("hello", &ok);        // "へっろ"? no: l is leftover
  EXPECT_FALSE(ok);
  Kana("i cant", &ok);       // space
  EXPECT_FALSE(ok);
  Kana("meetingk", &ok);     // trailing k
  EXPECT_FALSE(ok);
  Kana("abc", &ok);          // too short
  EXPECT_FALSE(ok);
  Kana("mail12", &ok);       // digits
  EXPECT_FALSE(ok);
}

}  // namespace
}  // namespace mozc::prediction
