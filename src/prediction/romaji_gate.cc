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

#include <memory>
#include <mutex>  // NOLINT
#include <string>

#include "absl/base/no_destructor.h"
#include "absl/strings/string_view.h"
#include "base/util.h"
#include "composer/composer.h"
#include "composer/table.h"
#include "protocol/config.pb.h"
#include "protocol/commands.pb.h"
#include "transliteration/transliteration.h"

namespace mozc::prediction {
namespace {

bool IsKanaOrLongMark(const std::string& ch) {
  if (ch.size() != 3) return false;
  const unsigned char b0 = static_cast<unsigned char>(ch[0]);
  const unsigned char b1 = static_cast<unsigned char>(ch[1]);
  const unsigned char b2 = static_cast<unsigned char>(ch[2]);
  if (b0 != 0xE3) return false;
  if (b1 == 0x81 || b1 == 0x82) return true;     // hiragana
  return b1 == 0x83 && b2 == 0xBC;                // U+30FC prolonged sound
}

}  // namespace

bool RomajiToKanaStrict(absl::string_view typed, const commands::Request& request,
                        const config::Config& config, std::string* kana) {
  if (typed.size() < 5 || typed.size() > 48) return false;
  std::string lower;
  for (const char c : typed) {
    if (c >= 'A' && c <= 'Z') {
      lower.push_back(static_cast<char>(c - 'A' + 'a'));
    } else if ((c >= 'a' && c <= 'z') || c == '-') {
      lower.push_back(c);
    } else {
      return false;
    }
  }
  static absl::NoDestructor<std::mutex> mutex;
  static absl::NoDestructor<composer::TableManager> tables;
  std::shared_ptr<const composer::Table> table;
  {
    std::lock_guard<std::mutex> lock(*mutex);
    table = tables->GetTable(request, config);
  }
  if (table == nullptr) return false;
  composer::Composer composer(table, request, config);
  composer.SetInputMode(transliteration::HIRAGANA);
  for (const char c : lower) composer.InsertCharacter(std::string(1, c));
  const std::string preedit = composer.GetStringForPreedit();
  if (preedit.empty()) return false;
  for (const std::string& ch : Util::SplitStringToUtf8Chars(preedit)) {
    if (!IsKanaOrLongMark(ch)) return false;  // leftover letters
  }
  *kana = preedit;
  return true;
}

}  // namespace mozc::prediction
