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


// Run with you: what the user decided about the continuation candidates.
// Everything here is small, local, and readable by a person:
//   continuation_suppress.tsv  words the user removed ("never show again")
//   continuation_learned.tsv   what was chosen / ignored, and the number of
//                              commits (used to fade out the first category)
// both in the Mozc user profile directory. Delete a file to reset it.
//
// Nothing about the text the user types is stored. A row only names a word
// that the IME itself offered, the known word it was offered after ("context")
// and three counters.

#ifndef MOZC_PREDICTION_CONTINUATION_USER_H_
#define MOZC_PREDICTION_CONTINUATION_USER_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "absl/strings/string_view.h"

namespace mozc::prediction {

class ContinuationUser {
 public:
  // A candidate is not offered once its weight is at or below this.
  static constexpr int kHideWeight = -2;
  static constexpr int kMaxWeight = 20;
  static constexpr int kMinWeight = -6;
  // A chosen candidate adds this much weight.
  static constexpr int kChosenGain = 2;
  // This many ignored displays in a row (same context) start to lower it.
  static constexpr int kIgnoreStreak = 3;
  // Score points per weight unit (a table score of 40 is 1.0).
  static constexpr double kScorePerWeight = 0.1;
  // Remembered "shown" sets expire after this many seconds.
  static constexpr int64_t kShownExpireSeconds = 10 * 60;
  // The first-category boost reaches 0 after this many commits.
  static constexpr int64_t kCategoryFadeCommits = 1000;

  // ---- suppression list (continuation_suppress.tsv) ----
  static bool IsSuppressed(absl::string_view word);
  // Replaces the list. One word per line, '#' starts a comment.
  static size_t SetSuppressData(absl::string_view tsv);
  static std::string SuppressData();
  static size_t SuppressSize();
  // The delete-candidate operation of Mozc reached a candidate. If it is one
  // of the continuation candidates shown lately, it is added to the list and
  // saved. Returns true when it was added (or already there).
  static bool SuppressIfShown(absl::string_view word);
  // Adds without checking (used by tests and tools).
  static void Suppress(absl::string_view word);

  // ---- learning from choices (continuation_learned.tsv) ----
  // The weight of `word` offered after `context` (a known word, or empty for
  // topic-only suggestions). 0 when nothing is known.
  static int LearnedWeight(absl::string_view context, absl::string_view word);
  static bool IsHidden(absl::string_view context, absl::string_view word);
  // True when the user has chosen this word in any context.
  static bool IsChosenWord(absl::string_view word);
  // The continuation candidates just offered after `context`.
  static void NoteShown(absl::string_view context,
                        const std::vector<std::string>& words, int64_t now);
  // The user committed `values` (the committed segments). Chosen candidates get
  // a positive example, the other shown ones an ignored count. Also counts
  // the commit. Does nothing for the shown set when it is too old.
  static void NoteCommit(const std::vector<std::string>& values, int64_t now);
  static bool WasShownRecently(absl::string_view word);
  static size_t SetLearnedData(absl::string_view tsv);
  static std::string LearnedData();
  static size_t LearnedSize();

  // ---- number of commits (fades the first-category boost) ----
  static int64_t CommitCount();
  static void SetCommitCount(int64_t count);
  // 1.0 for a new user, 0.0 from kCategoryFadeCommits on.
  static double CategoryFactor();

  // ---- files ----
  // Loads both files when they exist or changed (at most once a minute) and
  // clears the memory when a file was deleted. Writes nothing.
  static void MaybeLoad();
  // Writes changed data (at most every 30 seconds unless `force`).
  static void FlushIfDue(int64_t now, bool force = false);
  // Tests turn the writing off.
  static void SetPersistenceEnabled(bool enabled);
  // Forgets everything in memory (not the files).
  static void ClearAll();
};

}  // namespace mozc::prediction

#endif  // MOZC_PREDICTION_CONTINUATION_USER_H_
