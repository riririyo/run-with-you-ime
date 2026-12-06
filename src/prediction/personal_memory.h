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

// Run with you: small personal helpers that do not need a language model.
//   AppConversionMemory  which candidate the user chose, per application
//   MyInfo               "my information" (e-mail, phone, ...) by reading
//   CopyHistory          texts copied to the clipboard
//   EnglishWords         is the typed romaji an English word?
// Everything lives in the Mozc user profile folder (plain text, readable by a
// person) or in RAM only. Nothing is sent anywhere.

#ifndef MOZC_PREDICTION_PERSONAL_MEMORY_H_
#define MOZC_PREDICTION_PERSONAL_MEMORY_H_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>  // NOLINT
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/string_view.h"

namespace mozc::prediction {

// ---------------------------------------------------------------------------
// Which candidate was chosen in which application.
//
// `app` is the executable name ("slack.exe"); for web browsers it is
// "chrome.exe#slack" when the tab title names a well-known site.
// A choice counts 1 (2 when it was clearly deliberate: a return to kana, a
// reranked candidate). A different choice for the same reading halves the
// older ones, so the latest habit wins. A choice is applied once it counts 2.
class AppConversionMemory {
 public:
  static constexpr size_t kMaxRows = 3000;
  static constexpr int kApplyThreshold = 2;
  static constexpr int kMaxCount = 20;
  static constexpr size_t kMaxKeyChars = 32;

  // Returns true when this choice has just become strong enough to be applied
  // (it was not applied before): the moment to tell the user "learned".
  bool Record(absl::string_view app, absl::string_view key,
              absl::string_view value, bool strong, int64_t now);
  // The value to put first for `key` in `app`, or "" when nothing is
  // remembered strongly enough.
  std::string Preferred(absl::string_view app, absl::string_view key) const;

  size_t size() const;
  void Clear();
  // "app<TAB>key<TAB>value<TAB>count<TAB>time" lines.
  std::string Serialize() const;
  size_t Load(absl::string_view tsv);

  // The process-wide instance, persisted to app_conversion_memory.tsv.
  static AppConversionMemory& Global();
  // Loads the file when it exists or changed (at most once a minute).
  static void MaybeLoadFile();
  // Writes the file when something changed (at most every 30 seconds).
  static void FlushIfDue(int64_t now, bool force);
  // Used by tests: no file access.
  static void SetPersistenceEnabled(bool enabled);

 private:
  struct Row {
    int count = 0;
    int64_t time = 0;
  };
  // (app, key) -> value -> Row
  using Key = std::pair<std::string, std::string>;
  mutable std::mutex mutex_;
  std::map<Key, std::map<std::string, Row>> rows_;
  size_t total_ = 0;
  bool dirty_ = false;
};

// ---------------------------------------------------------------------------
// "My information": rows of my_info.tsv, `reading<TAB>value<TAB>label`.
// "めあど<TAB>me@example.com<TAB>メールアドレス". A reading matches when the
// typed reading is equal to it, or (from 2 characters on) is its beginning.
class MyInfo {
 public:
  struct Entry {
    std::string reading;
    std::string value;
    std::string label;
  };
  size_t Set(absl::string_view tsv);
  void Clear();
  size_t size() const;
  // Entries whose reading is `key` or starts with `key` (exact first).
  std::vector<Entry> Lookup(absl::string_view key) const;

  static MyInfo& Global();
  static void MaybeLoadFile();

 private:
  mutable std::mutex mutex_;
  std::vector<Entry> entries_;
};

// ---------------------------------------------------------------------------
// Copy history. Newest first. RAM only, except pinned items (copy_pins.tsv).
class CopyHistory {
 public:
  static constexpr size_t kMaxChars = 500;

  explicit CopyHistory(size_t capacity = 20) : capacity_(capacity) {}
  void SetCapacity(size_t capacity);
  size_t capacity() const;
  // Adds a copied text. Returns false when it was ignored (empty, too long,
  // only whitespace, or capacity 0). The same text moves to the front.
  bool Add(absl::string_view text, int64_t now);
  void Pin(absl::string_view text, bool pinned);
  bool IsPinned(absl::string_view text) const;
  void Remove(absl::string_view text);
  void Clear();
  // Newest first, at most `max` (0 = all).
  std::vector<std::string> Items(size_t max) const;
  // The newest item that was copied at most `within_seconds` before `now`
  // (and is not pinned-only), or "".
  std::string RecentItem(int64_t now, int64_t within_seconds) const;
  // The items with a word of `topic_words` in them come first (stable).
  std::vector<std::string> ItemsForTopic(
      size_t max, const std::vector<std::string>& topic_words) const;
  std::string SerializePins() const;
  size_t LoadPins(absl::string_view tsv);

  static CopyHistory& Global();
  static void MaybeLoadFile();
  static void FlushIfDue(int64_t now, bool force);
  static void SetPersistenceEnabled(bool enabled);

 private:
  struct Item {
    std::string text;
    bool pinned = false;
    int64_t time = 0;
  };
  void TrimLocked();
  mutable std::mutex mutex_;
  size_t capacity_;
  std::deque<Item> items_;  // newest first
  bool dirty_ = false;
};

// ---------------------------------------------------------------------------
// English words (data/continuation/english_words.inc).
class EnglishWords {
 public:
  // True for a lower case word of the list with at least 4 letters (3 for
  // programming words).
  static bool IsWord(absl::string_view word);
  // True for programming / IT words.
  static bool IsDevWord(absl::string_view word);
  // True for editors, terminals and other developer tools ("code.exe").
  static bool IsDevApp(absl::string_view normalized_exe_name);
  static size_t Size();
};

// The extra candidates for one reading (what the rewriter inserts).
struct ExtraRequest {
  std::string app;  // normalized executable name ("code.exe"), may be empty
  std::string key;  // the reading of the segment ("めあど")
  std::string raw;  // the typed romaji ("meeting"), may be empty
  bool english = true;
  bool my_info = true;
  bool copy_history = true;
  // Content words of the current topic (TopicMemory), strongest first.
  std::vector<std::string> topic_words;
};

struct ExtraCandidate {
  std::string value;
  std::string description;
  // True when it should come before the native top candidate (an English word
  // while the user is writing code); otherwise it follows the top one.
  bool top = false;
};

// The readings that open the copy history.
bool IsCopyHistoryReading(absl::string_view key);

// "My information", copy history and English word candidates for `request`.
std::vector<ExtraCandidate> ComputeExtraCandidates(const ExtraRequest& request,
                                                   const MyInfo& my_info,
                                                   const CopyHistory& history);

// ---------------------------------------------------------------------------
// Number style: single digits full-width, longer numbers half-width, digit
// groups of 3 from 4 digits on, except where a comma would be wrong (years,
// phone and postal numbers, codes). Learned per application from the user's
// corrections.
struct NumberStyle {
  bool fullwidth_single = true;
  bool comma = true;
};

// True when `digits` (ASCII digits) may get thousands separators given the
// text before the cursor: not for numbers with a leading 0, years (1900 to
// 2100 as 4 digits), and after "〒", "tel", "No.", "v", "#", "-", "." or a
// letter / digit (parts of codes, phone numbers, decimals).
bool NumberCommaAllowed(absl::string_view digits, absl::string_view preceding);

// "1000" -> "1,000"; "5" -> "５"; "12" -> "12". "" when `digits` is not
// a non-empty string of ASCII digits.
std::string FormatNumber(absl::string_view digits, const NumberStyle& style,
                         absl::string_view preceding);

bool IsAsciiDigits(absl::string_view text);

// Per-application overrides learned from the user's corrections, plus the
// built-in default of spreadsheets (no comma). Thread safe.
class NumberStylePrefs {
 public:
  static constexpr int kFlipScore = 3;
  static constexpr int kMaxScore = 5;
  static constexpr size_t kMaxApps = 200;

  // The style for `app`: `base` (the user's setting), spreadsheets without a
  // comma, then what was learned.
  NumberStyle Effective(absl::string_view app, const NumberStyle& base) const;
  // `proposed` is what was shown first, `chosen` what the user committed.
  // `comma_allowed` tells whether the proposal could have had a comma.
  // Returns a description of the new habit ("カンマなし" ...) the moment an
  // override is learned or changed, otherwise "".
  std::string Learn(absl::string_view app, absl::string_view digits,
                    absl::string_view proposed, absl::string_view chosen,
                    bool comma_allowed);
  // Human readable summary lines ("excel.exe\tカンマなし").
  std::string Describe() const;
  size_t Load(absl::string_view tsv);
  std::string Serialize() const;
  void Clear();

  static NumberStylePrefs& Global();
  static void MaybeLoadFile();
  static void FlushIfDue(int64_t now, bool force);
  static void SetPersistenceEnabled(bool enabled);

 private:
  struct Scores {
    int comma = 0;       // > 0: the user wants commas, < 0: no commas
    int fullwidth = 0;   // > 0: full-width single digits, < 0: half-width
  };
  mutable std::mutex mutex_;
  std::map<std::string, Scores> apps_;
  bool dirty_ = false;
};

// ---------------------------------------------------------------------------
// "もしかして": candidates for mistyped romaji. Never replaces anything; the
// caller only adds them after the first candidate.
struct TypoSuggestion {
  std::string value;
  int cost = 0;          // weighted edit cost (2 = one slip), 0 for learned
  bool learned = false;  // the user corrected this very slip before
};

// Weighted edit distance between the typed romaji and a typing of a word,
// both normalized (sh -> sy ...): insertion, deletion, transposition and a
// substitution by a neighbouring QWERTY key cost 2, any other substitution 4.
// Returns a value greater than `limit` when it exceeds it.
int TypoDistance(absl::string_view typed, absl::string_view word, int limit);

// Typings (normalized) of the lexicon entries whose surface is `value`.
std::vector<std::string> TypoRomajiOf(absl::string_view value);

// Pairs (typed romaji -> surface) learned from the user's own corrections.
class TypoLearned {
 public:
  static constexpr size_t kMaxPairs = 500;
  // True the first time a pair is seen (the moment to tell the user).
  // Only surfaces of the built-in lexicon are accepted.
  bool Record(absl::string_view typed, absl::string_view value);
  std::vector<std::string> Lookup(absl::string_view typed) const;
  size_t size() const;
  size_t Load(absl::string_view tsv);
  std::string Serialize() const;
  void Clear();

  static TypoLearned& Global();
  static void MaybeLoadFile();
  static void FlushIfDue(int64_t now, bool force);
  static void SetPersistenceEnabled(bool enabled);

 private:
  mutable std::mutex mutex_;
  std::map<std::string, std::map<std::string, int>> pairs_;
  bool dirty_ = false;
};

struct TypoRequest {
  std::string raw;            // typed romaji (any case)
  bool has_leftover = false;  // the reading still has Latin letters in it
  std::string preceding;      // text before the cursor
  std::vector<std::string> topic_words;
  size_t max_results = 2;
};

// At most `max_results` words that `raw` could have been meant as. Without a
// leftover Latin letter or a learned pair a word is only offered when the
// context (the text before, the topic) already contains it.
std::vector<TypoSuggestion> SuggestTypos(const TypoRequest& request,
                                         const TypoLearned& learned);

// Normalizes lower-case romaji so that sha/sya, chi/ti, tsu/tu... compare equal.
std::string NormalizeRomaji(absl::string_view romaji);

// Hiragana / katakana reading -> a romaji typing of it (si, tu, hu style; a
// reading with anything else gives ""). Used to compare a mistyped romaji with
// the reading of the word that was committed after it.
std::string KanaToRomaji(absl::string_view reading);

// Replaces the characters that would break a tsv line ("\t", "\n", "\\").
std::string EscapeField(absl::string_view text);
std::string UnescapeField(absl::string_view text);

// True for a copied text that looks like a password, a key or a token
// (ASCII without spaces, 8 characters or more, digits or symbols mixed with
// letters). Such a text is never offered by itself after a commit; it is still
// listed when the user asks for the copy history ("こぴー"). Web addresses
// and e-mail addresses are not treated as secrets.
bool LooksLikeSecret(absl::string_view text);

// sakiyomi: conservative automatic typo correction. Only a typed hiragana
// reading that is exactly one slip (substitution incl. dakuten, drop, insert,
// transposition) away from one of ~70 very common long phrases, that is not a
// phrase itself and that still ends like the phrase (so a phrase that is only
// half typed is never touched).
struct TypoFixResult {
  std::string from;  // what was typed
  std::string to;    // the phrase
};

class TypoFix {
 public:
  // True and `*out` set when `reading` should be corrected.
  static bool Find(absl::string_view reading, TypoFixResult* out);
  // Pairs the user took back: never corrected again.
  static bool IsRejected(const TypoFixResult& fix);
  static void Reject(const TypoFixResult& fix);
  static size_t Load(absl::string_view tsv);
  static std::string Serialize();
  static void Clear();
  static void MaybeLoadFile();
  static void FlushIfDue(int64_t now, bool force);
  static void SetPersistenceEnabled(bool enabled);
};

// sakiyomi: the one-line "覚えました" notice, waiting for the session to put
// it into the output (Output.notice). Only the latest one is kept.
void SetLearnedNotice(absl::string_view text);
std::string TakeLearnedNotice();

}  // namespace mozc::prediction

#endif  // MOZC_PREDICTION_PERSONAL_MEMORY_H_
