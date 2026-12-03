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


// Run with you: which "tone" (polite / casual / instruction) fits the
// application the user is typing in, and which endings fit that tone.
//
// The tables are general-purpose (data/continuation/app_tone_*.inc). Users
// can add or override rows in <user profile>/app_tone_user.tsv. The window
// title is only used inside Resolve() and is never stored.

#ifndef MOZC_PREDICTION_APP_TONE_H_
#define MOZC_PREDICTION_APP_TONE_H_

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/string_view.h"

namespace mozc::prediction {

enum class Tone {
  kDefault = 0,
  kPolite,
  kCasual,
  kInstruction,
};

class AppTone {
 public:
  // "polite", "casual", "instruction", "default" (also ていねい / くだけた /
  // 指示 / ふつう). Returns false for anything else.
  static bool ParseTone(absl::string_view name, Tone* tone);
  static const char* ToneName(Tone tone);

  // "C:\\Program Files\\Slack\\SLACK.EXE" -> "slack.exe".
  static std::string NormalizeExeName(absl::string_view exe_name);

  // The tone for the application. User rows win over built-in rows; a row for
  // the executable wins over a title keyword. `window_title` may be empty.
  static Tone Resolve(absl::string_view exe_name,
                      absl::string_view window_title);

  // The key under which per-application learning is stored: the normalized
  // executable name, plus "#<keyword>" for a web browser whose tab title names
  // a well-known site ("chrome.exe#slack"). The title is only compared, never
  // stored. `window_title` may be empty.
  static std::string AppKey(absl::string_view exe_name,
                            absl::string_view window_title);

  // Endings that fit `tone`, best first: (word, score 1..99). `closed` is
  // true when the text before the cursor ends a sentence. Built-in rows plus
  // the user's "word" rows.
  static std::vector<std::pair<std::string, int>> Words(Tone tone, bool closed);

  // True when the user turned the continuation candidates off for this
  // application (`off<TAB>exe name` row of the user file).
  static bool IsOff(absl::string_view exe_name);

  // User rows. One line per row, tab separated, '#' starts a comment:
  //   app    <exe name>   <tone>
  //   title  <keyword>    <tone>
  //   word   <tone>       <word>   <score>
  //   off    <exe name>            (no continuation candidates in this app)
  // Replaces the previously loaded rows. Returns the number of valid rows.
  static size_t SetUserData(absl::string_view tsv);
  static void ClearUserData();
  static size_t UserSize();

  // Loads <user profile dir>/app_tone_user.tsv when it exists or changed.
  // Checked at most once a minute. Nothing is ever written.
  static void MaybeLoadUserData();

  // For tests.
  static size_t BuiltInAppCount();
};

}  // namespace mozc::prediction

#endif  // MOZC_PREDICTION_APP_TONE_H_
