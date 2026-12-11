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
#include <utility>
#include <vector>

#include "absl/strings/ascii.h"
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

int PickInlineCompletionIndex(
    absl::string_view typed_key,
    const std::vector<InlineCompletionCandidate>& candidates) {
  if (!IsKanaOnly(typed_key)) return -1;
  const size_t typed_chars = Util::CharsLen(typed_key);
  if (typed_chars < kInlineMinTypedCharsForHistory) return -1;
  const size_t looked_at =
      candidates.size() < kInlineLookedAtCandidates ? candidates.size()
                                                    : kInlineLookedAtCandidates;

  // 1. The user's own phrase (user history) among the first suggestions.
  for (size_t i = 0; i < looked_at; ++i) {
    const InlineCompletionCandidate& c = candidates[i];
    if (c.user_history && IsCompletionOf(c, typed_key)) {
      return SuffixIfShort(c, typed_key).empty() ? -1 : static_cast<int>(i);
    }
  }

  // 2. A dictionary completion: only when it is the first suggestion, or the
  //    second right after the typed reading itself, and every other
  //    completion among the first suggestions agrees on the next two kana.
  if (typed_chars < kInlineMinTypedChars) return -1;
  size_t index = looked_at;
  for (size_t i = 0; i < looked_at; ++i) {
    if (IsCompletionOf(candidates[i], typed_key)) {
      index = i;
      break;
    }
  }
  if (index == looked_at) return -1;
  if (index == 1 && candidates[0].key != typed_key) return -1;
  if (index > 1) return -1;
  const InlineCompletionCandidate& first = candidates[index];
  const std::string suffix = SuffixIfShort(first, typed_key);
  if (suffix.empty()) return -1;
  for (size_t i = index + 1; i < looked_at; ++i) {
    const InlineCompletionCandidate& other = candidates[i];
    if (!IsCompletionOf(other, typed_key) || other.key == first.key) continue;
    const absl::string_view other_suffix =
        absl::string_view(other.key).substr(typed_key.size());
    if (Util::Utf8SubString(suffix, 0, 2) !=
        Util::Utf8SubString(other_suffix, 0, 2)) {
      return -1;  // The suggestions do not agree: not confident.
    }
  }
  return static_cast<int>(index);
}

std::string PickInlineCompletion(
    absl::string_view typed_key,
    const std::vector<InlineCompletionCandidate>& candidates) {
  const int index = PickInlineCompletionIndex(typed_key, candidates);
  if (index < 0) return "";
  return SuffixIfShort(candidates[index], typed_key);
}

namespace {

bool IsHiragana(char32_t cp) { return cp >= 0x3041 && cp <= 0x309F; }
bool IsKatakana(char32_t cp) { return cp >= 0x30A1 && cp <= 0x30F6; }
constexpr char32_t kProlongedSound = 0x30FC;  // ー

// Small kana and "ー" cannot start a piece of text on their own.
bool CannotStartText(char32_t cp) {
  switch (cp) {
    case 0x3041: case 0x3043: case 0x3045: case 0x3047: case 0x3049:  // ぁぃぅぇぉ
    case 0x3063: case 0x3083: case 0x3085: case 0x3087: case 0x308E:  // っゃゅょゎ
    case 0x30A1: case 0x30A3: case 0x30A5: case 0x30A7: case 0x30A9:  // ァィゥェォ
    case 0x30C3: case 0x30E3: case 0x30E5: case 0x30E7: case 0x30EE:  // ッャュョヮ
    case kProlongedSound:
      return true;
    default:
      return false;
  }
}

std::vector<char32_t> Codepoints(absl::string_view text) {
  std::vector<char32_t> result;
  for (const std::string& c : Util::SplitStringToUtf8Chars(text)) {
    result.push_back(Util::Utf8ToCodepoint(c));
  }
  return result;
}

}  // namespace

std::vector<size_t> InlineWordStarts(absl::string_view key,
                                     absl::string_view value) {
  const std::vector<char32_t> k = Codepoints(key);
  const std::vector<char32_t> v = Codepoints(value);
  // Each value character is one of: hiragana or "ー" (the same character in
  // the reading), katakana (its hiragana in the reading), or something else
  // (kanji, latin, digits: one or more reading characters, unknown).
  enum Kind { kHira, kKata, kOther };
  // "ー" belongs to the katakana word it follows.
  std::vector<Kind> kinds;
  for (const char32_t cp : v) {
    Kind kind = kOther;
    if (cp == kProlongedSound) {
      kind = !kinds.empty() && kinds.back() == kKata ? kKata : kHira;
    } else if (IsHiragana(cp)) {
      kind = kHira;
    } else if (IsKatakana(cp)) {
      kind = kKata;
    }
    kinds.push_back(kind);
  }
  auto reading_of = [](char32_t cp, Kind kind) -> char32_t {
    return kind == kKata && cp != kProlongedSound ? cp - 0x60 : cp;
  };
  std::vector<size_t> starts;
  size_t pos = 0;  // in k
  size_t i = 0;    // in v
  bool after_hiragana = false;
  bool has_other_run = false;
  while (i < v.size()) {
    const Kind kind = kinds[i];
    if (kind != kHira) {
      has_other_run = true;
      if (after_hiragana && pos > 0) starts.push_back(pos);
    }
    if (kind != kOther) {
      // Lined up character by character (katakana runs included).
      while (i < v.size() && kinds[i] == kind) {
        if (pos >= k.size() || k[pos] != reading_of(v[i], kind)) return {};
        ++pos;
        ++i;
      }
      after_hiragana = kind == kHira;
      continue;
    }
    // A run of other characters reads as at least one reading character, up
    // to the next character that lines up literally.
    while (i < v.size() && kinds[i] == kOther) ++i;
    if (i == v.size()) {
      if (pos >= k.size()) return {};
      pos = k.size();
      break;
    }
    const char32_t next = reading_of(v[i], kinds[i]);
    size_t n = pos + 1;
    while (n < k.size() && k[n] != next) ++n;
    if (n >= k.size()) return {};
    pos = n;
    after_hiragana = false;
  }
  if (pos != k.size() || !has_other_run) return {};
  return starts;
}

std::string NextInlineWord(absl::string_view full_key,
                           const std::vector<size_t>& word_starts,
                           size_t typed_chars, size_t min_chars) {
  const size_t total = Util::CharsLen(full_key);
  if (typed_chars >= total || min_chars == 0) return "";
  size_t end = total;
  if (!word_starts.empty()) {
    for (const size_t start : word_starts) {
      if (start >= typed_chars + min_chars && start < end) end = start;
    }
  } else if (end - typed_chars > kInlineMaxShownChars) {
    // No word boundary known: cut at the cap, but not right before a small
    // kana or "ー" (they belong to the character before).
    end = typed_chars + kInlineMaxShownChars;
    const std::vector<char32_t> k = Codepoints(full_key);
    while (end > typed_chars + min_chars && CannotStartText(k[end])) --end;
  }
  const size_t len = end - typed_chars;
  if (len < min_chars || len > kInlineMaxShownChars) return "";
  return std::string(Util::Utf8SubString(full_key, typed_chars, len));
}

bool SplitPendingRomaji(absl::string_view key, std::string* kana,
                        std::string* tail) {
  size_t split = key.size();
  while (split > 0 && absl::ascii_isalpha(static_cast<unsigned char>(
                          key[split - 1]))) {
    --split;
  }
  const size_t tail_size = key.size() - split;
  if (tail_size > 3) return false;
  const absl::string_view kana_part = key.substr(0, split);
  if (!kana_part.empty() && !IsKanaOnly(kana_part)) return false;
  if (kana != nullptr) *kana = std::string(kana_part);
  if (tail != nullptr) *tail = std::string(key.substr(split));
  return true;
}

namespace {

// The letters a romaji spelling of a hiragana character can start with.
absl::string_view RomajiInitials(char32_t cp) {
  if (IsKatakana(cp)) cp -= 0x60;
  if (cp == kProlongedSound) return "-";
  // Small kana are written with x or l ("っ" also by doubling a consonant,
  // see RomajiCouldStart).
  if (CannotStartText(cp)) return "xl";
  if (cp >= 0x3042 && cp <= 0x304A) {  // あいうえお
    switch (cp) {
      case 0x3044: return "iy";  // い (yi)
      case 0x3046: return "uw";  // う (wu)
      default: break;
    }
    constexpr absl::string_view kVowels = "aiueo";
    return kVowels.substr((cp - 0x3042) / 2, 1);
  }
  struct Row {
    char32_t first, last;
    absl::string_view initials;
  };
  static constexpr Row kRows[] = {
      {0x304B, 0x3054, ""},       // かがきぎくぐけげこご
      {0x3055, 0x305E, ""},       // さざしじすずせぜそぞ
      {0x305F, 0x3069, ""},       // ただちぢっつづてでとど
      {0x306A, 0x306E, "n"},      // なにぬねの
      {0x306F, 0x307D, ""},       // はばぱひびぴふぶぷへべぺほぼぽ
      {0x307E, 0x3082, "m"},      // まみむめも
      {0x3084, 0x3088, "y"},      // やゆよ
      {0x3089, 0x308D, "r"},      // らりるれろ
      {0x308F, 0x3092, "w"},      // わゐゑを
      {0x3093, 0x3093, "nx"},     // ん
      {0x3094, 0x3094, "v"},      // ゔ
  };
  for (const Row& row : kRows) {
    if (cp < row.first || cp > row.last) continue;
    if (!row.initials.empty()) return row.initials;
    const size_t offset = cp - row.first;
    switch (row.first) {
      case 0x304B:  // か行: even = unvoiced
        return offset % 2 == 0 ? (cp == 0x304F ? "kcq" : "kc") : "g";
      case 0x3055:  // さ行
        if (offset % 2 == 1) return cp == 0x3058 ? "zj" : "z";
        return (cp == 0x3057 || cp == 0x305B) ? "sc" : "s";
      case 0x305F:  // た行 (with っ at 0x3063)
        switch (cp) {
          case 0x3061: return "tc";  // ち
          case 0x3064: return "t";   // つ
          case 0x3062: case 0x3065: return "d";  // ぢ づ
          default: break;
        }
        return (cp == 0x305F || cp == 0x3066 || cp == 0x3068) ? "t" : "d";
      case 0x306F: {  // は行: plain, voiced, half-voiced
        static constexpr absl::string_view kHa[] = {"h", "b", "p"};
        if (cp == 0x3075) return "hf";  // ふ
        return kHa[offset % 3];
      }
      default:
        break;
    }
  }
  return "";
}

}  // namespace

bool RomajiCouldStart(absl::string_view tail, absl::string_view kana_ahead) {
  if (tail.empty()) return true;
  const std::vector<char32_t> ahead = Codepoints(kana_ahead);
  if (ahead.empty()) return false;
  const char letter = absl::ascii_tolower(static_cast<unsigned char>(tail[0]));
  if (absl::StrContains(RomajiInitials(ahead[0]), letter)) return true;
  // "っ" is usually typed by doubling the next consonant ("tte" -> "って").
  const char32_t first = IsKatakana(ahead[0]) ? ahead[0] - 0x60 : ahead[0];
  return first == 0x3063 && ahead.size() > 1 &&
         absl::StrContains(RomajiInitials(ahead[1]), letter);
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

bool IsInlineWordKey(const commands::KeyEvent& key) {
  return IsPlainSpecialKey(key, commands::KeyEvent::TAB);
}

bool IsPlainBackspace(const commands::KeyEvent& key) {
  return IsPlainSpecialKey(key, commands::KeyEvent::BACKSPACE);
}

void PrepareInlineReplay(commands::Output* output) {
  if (output == nullptr) return;
  output->clear_result();
  output->clear_callback();
  output->clear_inline_completion_callback();
  output->clear_deletion_range();
  output->clear_launch_tool_mode();
  output->clear_url();
  output->clear_key();
  output->clear_config();
  output->clear_notice();
  output->clear_command_sequence_resume_generation();
  output->clear_engine_reload_response();
  output->clear_config_update_result();
  output->clear_dictionary_cost_lookup_result();
  output->clear_removed_candidate_words_for_debug();
  output->set_consumed(true);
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
