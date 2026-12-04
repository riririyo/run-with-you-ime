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


// Run with you: "continuation" prediction.
//
// Suggests the next word before the user types it. It looks at
//   * the word the user has just committed ("小沢健二の" -> アルバム ...), and
//   * the topics of the last 30 minutes (TopicMemory),
// using only general-purpose data (continuation_data.h). It never reads the
// content of other applications; it only sees what Mozc itself received.

#ifndef MOZC_PREDICTION_CONTINUATION_DECODER_H_
#define MOZC_PREDICTION_CONTINUATION_DECODER_H_

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "prediction/app_tone.h"
#include "prediction/result.h"
#include "prediction/topic_memory.h"
#include "protocol/commands.pb.h"
#include "request/conversion_request.h"

namespace mozc::prediction {

// What is known about where the user is typing. Nothing here is stored.
struct ContinuationContext {
  // Executable name in lower case ("slack.exe"); empty when unknown.
  std::string app;
  // Tone chosen from the application (and, for browsers, the window title).
  Tone tone = Tone::kDefault;
  // Text after the cursor, when the application exposes it.
  std::string following_text;
  // Candidates scoring below max(this, the built-in threshold) are not shown.
  double min_score = 0.0;
  // 0 = the built-in limit.
  size_t max_results = 0;
  // Skip this many of the best candidates (scrolling the list).
  size_t offset = 0;
};

class ContinuationDecoder {
 public:
  // At most this many candidates are added to a zero-query suggestion (the
  // most confident first).
  static constexpr size_t kMaxResults = 3;
  // A candidate after a known word needs at least this score (a table score of
  // 20 is 0.5; the best words of a row are 0.7 to 1.0).
  static constexpr double kMinScore = 0.5;
  // Words the user chose before / words from the user's own table count more
  // than the common words of the general table.
  static constexpr double kPersonalFactor = 1.4;
  static constexpr double kChosenWordBonus = 0.1;
  // Without a word the user has just typed, only this many may be added.
  static constexpr size_t kMaxTopicOnlyResults = 2;
  // The largest cost reduction (in Mozc cost units) given to a kana-typing
  // candidate that matches the current topic.
  static constexpr int kMaxTopicCostBonus = 300;
  // At most this many tone words (endings / closing phrases) are added.
  static constexpr size_t kMaxToneResults = 1;

  // `memory` is not owned. The default is the process-wide memory.
  explicit ContinuationDecoder(TopicMemory* memory = &TopicMemory::Global());

  // Zero-query candidates for the text just before the cursor.
  std::vector<Result> Decode(const ConversionRequest& request) const;

  // The scored words for `history` (the text before the cursor). Best first.
  // `context` (application, tone, text after the cursor) is optional.
  // `anchor_out`, when given, receives the known word the candidates follow
  // (empty for topic-only suggestions).
  std::vector<std::pair<std::string, double>> Suggest(
      absl::string_view history, int64_t now_seconds,
      const ContinuationContext& context = ContinuationContext(),
      std::string* anchor_out = nullptr) const;

  // True when the user has the continuation candidates switched on (setting
  // `run_with_you_continuation`, on by default). When it is off nothing is
  // offered, recorded or boosted: the IME behaves like plain Mozkey.
  static bool IsEnabled(const ConversionRequest& request);
  // Chain of taken candidates (see the .cc): true while the last commits were
  // all taken from the offered list; with a word, true when it was one of them.
  static bool InChain();
  static bool InChain(absl::string_view word);
  // The session took `committed` from the offered list (extends the chain);
  // any other commit calls ClearChain().
  static void TakeChain(absl::string_view committed);
  static void ClearChain();

  // True for words that are too short to be offered alone: one character, or
  // two characters without kanji (reading of 2 or less), and particles on
  // their own. Phrases such as "の音楽" are fine.
  static bool IsTooShort(absl::string_view word);

  // The application / tone / following text of a client context. The window
  // title is only used to choose the tone.
  static ContinuationContext ContextOf(const commands::Context& context);

  // True where no continuation candidate may be offered or recorded:
  // password, number, telephone, e-mail address and URL fields.
  static bool IsSuppressedField(const ConversionRequest& request);

  // The text before the cursor: the surrounding text of the application when
  // it is available (so that a cursor moved into the middle of a sentence is
  // handled), otherwise the last committed value.
  static std::string PrecedingTextOf(const ConversionRequest& request);

  // Remembers the committed text as the current topic. Nothing is recorded in
  // password fields, incognito mode or when history learning is off.
  void RecordCommit(const ConversionRequest& request,
                    absl::Span<const Result> committed) const;

  // The same for a commit that did not go through the converter (live
  // conversion, Zenz correction, punctuation that commits the visible text):
  // Mozc's Finish() is not called there, so the session calls this. Skipped
  // when RecordCommit saw the same text less than 3 seconds ago (some paths
  // do both).
  void RecordDirectCommit(const ConversionRequest& request,
                          absl::string_view text) const;

  // Words that match the current topic -> weight in (0, 1]. Used to give a
  // small bonus to kana-typing candidates.
  // `app` is the application being typed in (same-application topics count
  // fully, others less); `context_text` is the text before the cursor, whose
  // own words count as a topic too (not stored).
  std::unordered_map<std::string, double> TopicBoostWeights(
      int64_t now_seconds, absl::string_view app = "",
      absl::string_view context_text = "") const;

  // The same, taking application and text from `request`.
  std::unordered_map<std::string, double> TopicBoostWeights(
      const ConversionRequest& request, int64_t now_seconds) const;

  // Loads <user profile dir>/continuation_personal.tsv (made by
  // tools/run_with_you/levelup.py on this PC) when it exists or has changed.
  // Checked at most once a minute. Nothing is ever written.
  static void MaybeLoadPersonalData();

  // Run with you: the text just copied to the clipboard, offered once after a
  // commit when it was copied at most a minute ago, or at most ten minutes ago
  // and it contains a word of the current topic (`topic_words`). Never more
  // than 3 times for the same text, and never a text that is already in
  // `history` (the text before the cursor). Returns "" when there is none.
  // Needs `copy_history_size > 0` (the setting).
  static std::string CopiedTextSuggestion(
      absl::string_view history, int64_t now_seconds,
      const std::vector<std::string>& topic_words);
  static void ResetCopiedTextCounter();

  // Current unix time from mozc::Clock.
  static int64_t NowSeconds();

  // Strips trailing particles / punctuation / spaces ("小沢健二の" ->
  // "小沢健二"). Exposed for tests.
  static std::string StripTrailingParticles(absl::string_view text);

 private:
  TopicMemory* memory_;
};

}  // namespace mozc::prediction

#endif  // MOZC_PREDICTION_CONTINUATION_DECODER_H_
