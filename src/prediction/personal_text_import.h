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

// sakiyomi: learn from text the user pastes in the settings dialog ("過去の
// 文章を貼って覚えさせる…").
//
// The dialog uses this library twice:
//  1. HistoryEntries(): short phrases and content words that are sent to the
//     server one by one (ADD_USER_HISTORY), so that Mozc's own user history
//     suggests them while typing.
//  2. BuildRows() + MergePersonalTable(): word pairs ("assoc" / "flow" rows,
//     the format of tools/run_with_you/levelup.py) merged into
//     continuation_personal.tsv in the user profile folder.
// The pasted text itself is never stored.
//
// Standard library and absl only, so that it can be tested on Linux.

#ifndef MOZC_PREDICTION_PERSONAL_TEXT_IMPORT_H_
#define MOZC_PREDICTION_PERSONAL_TEXT_IMPORT_H_

#include <cstddef>
#include <string>
#include <vector>

#include "absl/strings/string_view.h"
#include "absl/types/span.h"

namespace mozc::prediction::personal_text_import {

// File name of the personal table in the user profile folder.
inline constexpr char kPersonalTableFileName[] = "continuation_personal.tsv";
// First line of the personal table (same as levelup.py writes).
inline constexpr char kPersonalTableHeader[] =
    "# sakiyomi personal table. Do not share or commit this file.";

// At most this many user history entries are sent per press of the button.
inline constexpr size_t kMaxHistoryEntries = 3000;
// A phrase has 2 to 40 characters (code points).
inline constexpr size_t kMinPhraseChars = 2;
inline constexpr size_t kMaxPhraseChars = 40;
// The converter refuses values of 128 bytes or more
// (Converter::AddUserHistory).
inline constexpr size_t kMaxPhraseBytes = 127;
// Rows: a pair must be seen in this many texts (levelup.py --min-count).
inline constexpr int kDefaultMinCount = 2;
// At most this many words per (kind, key), and rows in the whole file.
inline constexpr size_t kMaxWordsPerKey = 8;
inline constexpr size_t kMaxTableRows = 20000;

// One row of continuation_personal.tsv: kind ("assoc" or "flow"), key, word,
// score (1..99).
struct PersonalRow {
  std::string kind;
  std::string key;
  std::string word;
  int score = 0;
};

// One entry per non-empty line of `pasted`, with spaces (ASCII and the
// ideographic space) trimmed. A blank line is just skipped, so a message of
// several lines gives several texts.
std::vector<std::string> SplitIntoTexts(absl::string_view pasted);

// Splits `text` at 。．！？!?、，, and runs of white space. Keeps pieces of
// kMinPhraseChars..kMaxPhraseChars characters (and under 128 bytes) that
// contain hiragana, katakana or kanji and start with a letter (kana, kanji or
// a latin letter; pieces that start with a punctuation mark, a bracket or a
// digit are dropped, the user history refuses most of them anyway). Pieces
// that look like an URL, an e-mail address or code (://, @, {, }, ;, <, >)
// are dropped. Duplicates are removed, the first order is kept.
std::vector<std::string> SplitIntoPhrases(absl::string_view text);

// Content words of `text`: TopicMemory::ExtractWords (kanji runs and katakana
// runs of 2 or more characters, latin words of 3 or more, at most 16).
std::vector<std::string> ContentWords(absl::string_view text);

// The user history entries for `texts`: for each text its phrases, then its
// content words that contain kanji or katakana. Each entry once, at most
// `max_entries` of them; `truncated` (may be null) tells whether some were
// left out because of the limit.
std::vector<std::string> HistoryEntries(absl::Span<const std::string> texts,
                                        size_t max_entries, bool* truncated);

// Port of build() of tools/run_with_you/levelup.py with the word rule of
// TopicMemory::ExtractWords. For each text (URLs and e-mail addresses removed
// first; texts without kana or kanji are skipped):
//  - assoc: each distinct word with the next 7 distinct words of the same text
//    (levelup.py: uniq[i + 1:i + 8]), both directions, once per text;
//  - flow: two words in a row separated only by 0 to 4 hiragana, 、。 or
//    spaces.
// A pair needs `min_count` counts; score = min(99, round(25 * ln(1 + count)));
// at most kMaxWordsPerKey words per (kind, key). Latin words that start with a
// digit, and long letter+digit mixes (which may be passwords or ids), are not
// used. Rows are sorted by (kind, key, word).
std::vector<PersonalRow> BuildRows(absl::Span<const std::string> texts,
                                   int min_count = kDefaultMinCount);

struct MergeStats {
  size_t added = 0;   // rows that were not in the file before
  size_t raised = 0;  // rows whose score went up
  size_t total = 0;   // rows in the result
};

// Merges `new_rows` into the contents of an existing personal table and
// returns the new contents: kPersonalTableHeader first, then the rows sorted
// by (kind, key, word). Existing rows are kept; for the same (kind, key, word)
// the higher score wins; at most kMaxWordsPerKey words per (kind, key) (the
// best scores) and kMaxTableRows rows in all (the best scores). Comment lines
// other than the header and malformed lines are dropped. `stats` may be null.
std::string MergePersonalTable(absl::string_view existing_file_contents,
                               absl::Span<const PersonalRow> new_rows,
                               MergeStats* stats = nullptr);

}  // namespace mozc::prediction::personal_text_import

#endif  // MOZC_PREDICTION_PERSONAL_TEXT_IMPORT_H_
