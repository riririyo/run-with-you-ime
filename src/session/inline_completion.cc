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

#include "session/inline_completion.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "absl/strings/match.h"
#include "absl/strings/string_view.h"
#include "base/util.h"
#include "protocol/candidate_window.pb.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"

namespace mozc {
namespace session {
namespace {

bool HasModifiers(const commands::KeyEvent& key) {
  constexpr uint32_t kModifierMask =
      commands::KeyEvent::CTRL | commands::KeyEvent::ALT |
      commands::KeyEvent::SHIFT | commands::KeyEvent::LEFT_CTRL |
      commands::KeyEvent::LEFT_ALT | commands::KeyEvent::LEFT_SHIFT |
      commands::KeyEvent::RIGHT_CTRL | commands::KeyEvent::RIGHT_ALT |
      commands::KeyEvent::RIGHT_SHIFT | commands::KeyEvent::KEY_UP;
  for (const int modifier : key.modifier_keys()) {
    if (static_cast<uint32_t>(modifier) & kModifierMask) return true;
  }
  return (key.modifiers() & kModifierMask) != 0;
}

bool IsPlainSpecialKey(const commands::KeyEvent& key,
                       commands::KeyEvent::SpecialKey special) {
  return key.has_special_key() && key.special_key() == special &&
         !key.has_key_code() && !HasModifiers(key);
}

}  // namespace

bool IsKanaOnly(absl::string_view text) {
  if (text.empty()) return false;
  for (const std::string& c : Util::SplitStringToUtf8Chars(text)) {
    const char32_t cp = Util::Utf8ToCodepoint(c);
    const bool hiragana = cp >= 0x3041 && cp <= 0x309F;
    const bool katakana = cp >= 0x30A0 && cp <= 0x30FF;
    if (!hiragana && !katakana) return false;
  }
  return true;
}

namespace {
bool IsCompletionOf(const InlineCompletionCandidate& c,
                    absl::string_view typed_key) {
  return c.key.size() > typed_key.size() && absl::StartsWith(c.key, typed_key);
}

std::string SuffixIfShort(const InlineCompletionCandidate& c,
                          absl::string_view typed_key) {
  const absl::string_view suffix =
      absl::string_view(c.key).substr(typed_key.size());
  const size_t suffix_chars = Util::CharsLen(suffix);
  if (suffix_chars < kInlineMinSuffixChars ||
      suffix_chars > kInlineMaxSuffixChars || !IsKanaOnly(suffix)) {
    return "";
  }
  return std::string(suffix);
}
}  // namespace

std::string PickInlineCompletion(
    absl::string_view typed_key,
    const std::vector<InlineCompletionCandidate>& candidates) {
  if (!IsKanaOnly(typed_key)) return "";
  const size_t typed_chars = Util::CharsLen(typed_key);
  if (typed_chars < kInlineMinTypedCharsForHistory) return "";
  const size_t looked_at =
      candidates.size() < kInlineLookedAtCandidates ? candidates.size()
                                                    : kInlineLookedAtCandidates;

  // 1. The user's own phrase (user history) among the first suggestions.
  for (size_t i = 0; i < looked_at; ++i) {
    const InlineCompletionCandidate& c = candidates[i];
    if (c.user_history && IsCompletionOf(c, typed_key)) {
      return SuffixIfShort(c, typed_key);
    }
  }

  // 2. A dictionary completion: only when it is the first suggestion, or the
  //    second right after the typed reading itself, and every other
  //    completion among the first suggestions agrees on the next two kana.
  if (typed_chars < kInlineMinTypedChars) return "";
  size_t index = looked_at;
  for (size_t i = 0; i < looked_at; ++i) {
    if (IsCompletionOf(candidates[i], typed_key)) {
      index = i;
      break;
    }
  }
  if (index == looked_at) return "";
  if (index == 1 && candidates[0].key != typed_key) return "";
  if (index > 1) return "";
  const InlineCompletionCandidate& first = candidates[index];
  const std::string suffix = SuffixIfShort(first, typed_key);
  if (suffix.empty()) return "";
  for (size_t i = index + 1; i < looked_at; ++i) {
    const InlineCompletionCandidate& other = candidates[i];
    if (!IsCompletionOf(other, typed_key) || other.key == first.key) continue;
    const absl::string_view other_suffix =
        absl::string_view(other.key).substr(typed_key.size());
    if (Util::Utf8SubString(suffix, 0, 2) !=
        Util::Utf8SubString(other_suffix, 0, 2)) {
      return "";  // The suggestions do not agree: not confident.
    }
  }
  return suffix;
}

std::vector<InlineCompletionCandidate> InlineCandidatesFromOutput(
    const commands::Output& output) {
  std::vector<InlineCompletionCandidate> result;
  if (!output.has_all_candidate_words()) return result;
  const commands::CandidateList& list = output.all_candidate_words();
  if (list.category() != commands::SUGGESTION) return result;
  for (const commands::CandidateWord& word : list.candidates()) {
    if (result.size() >= kInlineLookedAtCandidates) break;
    InlineCompletionCandidate c;
    c.key = word.key();
    c.value = word.value();
    for (const int attribute : word.attributes()) {
      if (attribute == commands::USER_HISTORY) c.user_history = true;
    }
    result.push_back(std::move(c));
  }
  return result;
}

std::string RemainingInlineSuffix(absl::string_view base_key,
                                  absl::string_view suffix,
                                  absl::string_view current_key) {
  if (base_key.empty() || suffix.empty() ||
      !absl::StartsWith(current_key, base_key)) {
    return "";
  }
  const absl::string_view typed_more = current_key.substr(base_key.size());
  if (!absl::StartsWith(suffix, typed_more)) return "";
  return std::string(suffix.substr(typed_more.size()));
}

bool IsInlineAcceptKey(const commands::KeyEvent& key,
                       config::Config::InlineCompletionAcceptKey accept) {
  switch (accept) {
    case config::Config::INLINE_ACCEPT_TAB:
      return IsPlainSpecialKey(key, commands::KeyEvent::TAB);
    case config::Config::INLINE_ACCEPT_RIGHT:
      return IsPlainSpecialKey(key, commands::KeyEvent::RIGHT);
    case config::Config::INLINE_ACCEPT_ENTER:
    default:
      return IsPlainSpecialKey(key, commands::KeyEvent::ENTER);
  }
}

bool IsPlainBackspace(const commands::KeyEvent& key) {
  return IsPlainSpecialKey(key, commands::KeyEvent::BACKSPACE);
}

bool StripInlineCompletion(commands::Output* output) {
  if (output == nullptr || !output->has_preedit()) return false;
  commands::Preedit* preedit = output->mutable_preedit();
  bool stripped = false;
  while (preedit->segment_size() > 0 &&
         preedit->segment(preedit->segment_size() - 1).is_inline_completion()) {
    preedit->mutable_segment()->RemoveLast();
    stripped = true;
  }
  if (stripped) output->clear_inline_completion();
  return stripped;
}

void AppendInlineCompletion(absl::string_view suffix,
                            commands::Output* output) {
  if (output == nullptr || suffix.empty() || !output->has_preedit()) return;
  commands::Preedit::Segment* segment = output->mutable_preedit()->add_segment();
  segment->set_annotation(commands::Preedit::Segment::NONE);
  segment->set_value(std::string(suffix));
  segment->set_value_length(Util::CharsLen(suffix));
  segment->set_key(std::string(suffix));
  segment->set_is_inline_completion(true);
  output->set_inline_completion(std::string(suffix));
}

}  // namespace session
}  // namespace mozc
