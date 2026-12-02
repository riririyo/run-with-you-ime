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


// Run with you: general-purpose "continuation" data.
//
// Two read-only tables generated from public text (see
// data/continuation/README.md). They contain no user data.
//   assoc: word -> words that often appear in the same text (topic words)
//   flow : word -> words that often follow it

#ifndef MOZC_PREDICTION_CONTINUATION_DATA_H_
#define MOZC_PREDICTION_CONTINUATION_DATA_H_

#include <string>
#include <utility>
#include <vector>

#include "absl/strings/string_view.h"

namespace mozc::prediction {

using ContinuationRow = std::vector<std::pair<std::string, int>>;

// Returns the associated words of `key` (best first, score 1..99) or an
// empty row.
ContinuationRow LookupAssoc(absl::string_view key);
ContinuationRow LookupFlow(absl::string_view key);

// Personal rows made on the user's own PC by tools/run_with_you/levelup.py.
// One line per row: kind <TAB> key <TAB> word <TAB> score, where kind is
// "assoc" or "flow". The personal rows are added to the built-in ones.
// Replaces the previously loaded personal rows. Returns the number of rows.
size_t SetPersonalData(absl::string_view tsv);
void ClearPersonalData();
size_t PersonalSize();

// True when `word` is a candidate word of a personal row (see above). The
// IME prefers the user's own words to the common ones.
bool IsPersonalWord(absl::string_view word);

// The optional first category (a light preset): 1 = student, 2 = work in
// general, 3 = engineer; 0 = none. True when `word` belongs to the category's
// small word list (data/continuation/category_words.inc).
bool InCategory(int category, absl::string_view word);

// Number of entries; for tests.
size_t AssocSize();
size_t FlowSize();

}  // namespace mozc::prediction

#endif  // MOZC_PREDICTION_CONTINUATION_DATA_H_
