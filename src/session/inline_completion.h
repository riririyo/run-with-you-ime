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
// The gray text is short: at least 2 and at most 10 characters.
inline constexpr size_t kInlineMinSuffixChars = 2;
inline constexpr size_t kInlineMaxSuffixChars = 10;
// Only the first few suggestions are looked at.
inline constexpr size_t kInlineLookedAtCandidates = 3;

// The reading that would follow `typed_key` (the gray text), or "" when the
// suggestions are not confident enough:
// - the typed reading is long enough and is kana only (no pending romaji),
// - one of the first suggestions is a completion (its reading starts with the
//   typed reading and is longer), the first such one is used,
// - the rest is 2 to 10 kana characters,
// - when two of the first suggestions are completions that disagree on the
//   next two characters, nothing is shown unless the first one comes from
//   the user's own history.
std::string PickInlineCompletion(
    absl::string_view typed_key,
    const std::vector<InlineCompletionCandidate>& candidates);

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

// A plain Backspace (no modifiers).
bool IsPlainBackspace(const commands::KeyEvent& key);

// Removes trailing gray segments (Preedit.Segment.is_inline_completion) from
// the output; returns true when there was one.
bool StripInlineCompletion(commands::Output* output);

// Appends `suffix` as a gray segment after the preedit. The cursor stays where
// it was (before the gray text).
void AppendInlineCompletion(absl::string_view suffix, commands::Output* output);

}  // namespace session
}  // namespace mozc

#endif  // MOZC_SESSION_INLINE_COMPLETION_H_
