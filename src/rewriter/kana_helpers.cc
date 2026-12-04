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

#include <initializer_list>
#include <string>

namespace mozc::rewrite {
namespace {

bool EndsWith(const std::string& s, const std::string& suffix) {
  return s.size() >= suffix.size() &&
         s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool EndsWithAny(const std::string& s,
                 std::initializer_list<const char*> suffixes) {
  for (const char* e : suffixes) {
    if (EndsWith(s, e)) return true;
  }
  return false;
}

bool InList(const std::string& s, std::initializer_list<const char*> list) {
  for (const char* e : list) {
    if (s == e) return true;
  }
  return false;
}

// What may follow the word inside the same segment.
bool IsParticleTail(const std::string& tail) {
  return InList(tail, {"", "は", "が", "を", "に", "で", "も", "の", "と", "へ",
                       "から", "まで", "だ", "です", "でした", "だった", "ね",
                       "よ", "か", "だけ", "なら", "ですか", "ですね", "ですよ"});
}

// The preceding text ends like a verb / adjective in a form that can take a
// formal noun: する, した, ない, ず, ん, ... (not a particle such as の).
bool EndsLikePredicate(const std::string& preceding) {
  return EndsWithAny(preceding,
                     {"る", "た", "い", "ん", "だ", "う", "く", "す", "つ",
                      "ず", "ぬ", "ぶ", "む", "ぐ"});
}

bool SplitKey(const std::string& key, const std::string& target,
              std::string* tail) {
  if (key.size() < target.size() || key.compare(0, target.size(), target) != 0) {
    return false;
  }
  *tail = key.substr(target.size());
  return true;
}

}  // namespace

bool IsAuxiliaryKana(const std::string& preceding, const std::string& key) {
  if (preceding.empty() || key.empty()) return false;
  std::string tail;
  // ～ていい / ～てもいい / ～でいい
  if (SplitKey(key, "いい", &tail)) {
    return IsParticleTail(tail) &&
           EndsWithAny(preceding, {"て", "で", "ても", "でも"});
  }
  // ～てください
  if (SplitKey(key, "ください", &tail)) {
    return InList(tail, {"", "ね", "よ"}) && EndsWithAny(preceding, {"て", "で"});
  }
  // Formal nouns after a predicate: ～すること, ～するとき, ～したところ.
  if (SplitKey(key, "こと", &tail) || SplitKey(key, "とき", &tail) ||
      SplitKey(key, "ところ", &tail)) {
    // "ことば" / "ときめき" ...: the tail must be a particle-like ending.
    return IsParticleTail(tail) && EndsLikePredicate(preceding);
  }
  return false;
}

}  // namespace mozc::rewrite
