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

// sakiyomi: gray text inside the input field (inline completion).
// The pure decision logic, kept apart from Session so that it can be tested
// without a converter. Nothing here runs a model: the candidates are the
// suggestions that were already computed for the keystroke.

#ifndef MOZC_SESSION_INLINE_COMPLETION_H_
#define MOZC_SESSION_INLINE_COMPLETION_H_

#include <string>
#include <vector>

#include "absl/strings/string_view.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"

namespace mozc {
namespace session {

struct InlineCompletionCandidate {
  std::string key;    // reading (hiragana)
  std::string value;  // shown value (not used for the gray text)
  bool user_history = false;
};

// The minimum number of typed reading characters before gray text is shown
// (two when the completion comes from the user's own history).
inline constexpr size_t kInlineMinTypedChars = 3;
inline constexpr size_t kInlineMinTypedCharsForHistory = 2;
// A completion is used only when the reading after the typed text is 2 to 10
// characters (longer ones are less reliable). Of that only the next word is
// shown as gray text: at least 2 and at most 6 characters.
inline constexpr size_t kInlineMinSuffixChars = 2;
inline constexpr size_t kInlineMaxSuffixChars = 10;
inline constexpr size_t kInlineMaxShownChars = 6;
// Only the first few suggestions are looked at.
inline constexpr size_t kInlineLookedAtCandidates = 3;
// New gray text appears only after the user stopped typing this long.
inline constexpr int kInlinePauseMsec = 350;

// The reading that would follow `typed_key` (the gray text), or "" when the
// suggestions are not confident enough. Only the first 3 suggestions are
// looked at, the typed reading must be kana only (no unfinished romaji) and
// the rest of the completion 2 to 10 kana (only its next word is shown, see
// NextInlineWord).
// 1. A completion from the user's own history wins (from 2 typed kana).
// 2. Otherwise a dictionary completion, from 3 typed kana, only when it is
//    the first suggestion (or the second right after the typed reading
//    itself) and no other completion disagrees on the next two kana.
std::string PickInlineCompletion(
    absl::string_view typed_key,
    const std::vector<InlineCompletionCandidate>& candidates);

// The same choice as PickInlineCompletion, as an index into `candidates`
// (-1 when nothing is confident enough).
int PickInlineCompletionIndex(
    absl::string_view typed_key,
    const std::vector<InlineCompletionCandidate>& candidates);

// Where words start in the reading of a completion (`key`), as character
// offsets, found by lining the reading up with the shown value: a kanji,
// katakana or latin run right after hiragana starts a new word
// ("きょうはいいてんき" / "今日はいい天気" -> {6}). Empty when the value has no
// such run or does not line up with the reading (no boundary is known then).
std::vector<size_t> InlineWordStarts(absl::string_view key,
                                     absl::string_view value);

// The next word of the completion `full_key` after its first `typed_chars`
// characters, i.e. the gray text to show: up to the first word start that
// leaves at least `min_chars` characters. When that word is longer than
// kInlineMaxShownChars nothing is shown (a word is never cut). Without a known
// word start: at most kInlineMaxShownChars characters, never stopping right
// before a small kana or "ー".
std::string NextInlineWord(absl::string_view full_key,
                           const std::vector<size_t>& word_starts,
                           size_t typed_chars,
                           size_t min_chars = kInlineMinSuffixChars);

// Splits a typed reading into its kana part and an unfinished romaji tail
// ("きょうはt" -> "きょうは" + "t"). False when the rest after the kana is not 1
// to 3 ASCII letters.
bool SplitPendingRomaji(absl::string_view key, std::string* kana,
                        std::string* tail);

// Whether an unfinished romaji tail can still become the first kana of
// `kana_ahead` (checked on its first letter: "t" for "て", "c" or "t" for
// "ち", a consonant of the following kana for "っ").
bool RomajiCouldStart(absl::string_view tail, absl::string_view kana_ahead);

// The candidates of a suggestion output (all_candidate_words, which carry
// the reading).
std::vector<InlineCompletionCandidate> InlineCandidatesFromOutput(
    const commands::Output& output);

// The user kept typing along the gray text: the part of `suffix` (computed
// for `base_key`) that is still ahead of `current_key`, or "" when the typed
// text left it.
std::string RemainingInlineSuffix(absl::string_view base_key,
                                  absl::string_view suffix,
                                  absl::string_view current_key);

// True for kana-only text (hiragana, katakana, the long vowel mark).
bool IsKanaOnly(absl::string_view text);

// Whether `key` is the configured accept key (Enter / Tab / Right arrow,
// without modifiers).
bool IsInlineAcceptKey(const commands::KeyEvent& key,
                       config::Config::InlineCompletionAcceptKey accept);

// A plain Tab (no modifiers): takes only the next word of the gray text,
// whatever the accept key is.
bool IsInlineWordKey(const commands::KeyEvent& key);

// A plain Backspace (no modifiers).
bool IsPlainBackspace(const commands::KeyEvent& key);

// Prepares a copy of an output that is already on screen to be sent again
// (the delayed gray text refresh): drops what must happen only once (result,
// callbacks, deletion, tool launch, ...).
void PrepareInlineReplay(commands::Output* output);

// Removes trailing gray segments (Preedit.Segment.is_inline_completion) from
// the output; returns true when there was one.
bool StripInlineCompletion(commands::Output* output);

// Appends `suffix` as a gray segment after the preedit. The cursor stays where
// it was (before the gray text).
void AppendInlineCompletion(absl::string_view suffix, commands::Output* output);

}  // namespace session
}  // namespace mozc

#endif  // MOZC_SESSION_INLINE_COMPLETION_H_
