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

#include "prediction/personal_text_import.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <vector>

#include "absl/strings/numbers.h"
#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "prediction/topic_memory.h"

namespace mozc::prediction::personal_text_import {
namespace {

// Decodes one UTF-8 code point at text[*pos] and advances *pos. Invalid bytes
// are returned as U+FFFD one byte at a time (same as topic_memory.cc).
char32_t NextCodePoint(absl::string_view text, size_t* pos) {
  const unsigned char c0 = static_cast<unsigned char>(text[*pos]);
  size_t len = 1;
  char32_t cp = c0;
  if (c0 >= 0xF0 && c0 < 0xF8) {
    len = 4;
    cp = c0 & 0x07;
  } else if (c0 >= 0xE0) {
    len = 3;
    cp = c0 & 0x0F;
  } else if (c0 >= 0xC0) {
    len = 2;
    cp = c0 & 0x1F;
  } else if (c0 >= 0x80) {
    ++*pos;
    return 0xFFFD;
  }
  if (c0 >= 0xF8 || *pos + len > text.size()) {
    ++*pos;
    return 0xFFFD;
  }
  for (size_t i = 1; i < len; ++i) {
    const unsigned char c = static_cast<unsigned char>(text[*pos + i]);
    if ((c & 0xC0) != 0x80) {
      ++*pos;
      return 0xFFFD;
    }
    cp = (cp << 6) | (c & 0x3F);
  }
  *pos += len;
  return cp;
}

size_t CharsLen(absl::string_view text) {
  size_t n = 0;
  for (size_t pos = 0; pos < text.size(); ++n) NextCodePoint(text, &pos);
  return n;
}

bool IsKanji(char32_t cp) {
  return (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0x3400 && cp <= 0x4DBF) ||
         cp == 0x3005 || cp == 0x3007 || (cp >= 0x20000 && cp <= 0x2A6DF);
}

bool IsHiragana(char32_t cp) { return cp >= 0x3041 && cp <= 0x3096; }

// Katakana letters (not the prolonged sound mark or the middle dot).
bool IsKatakanaLetter(char32_t cp) {
  return (cp >= 0x30A1 && cp <= 0x30FA) || (cp >= 0xFF66 && cp <= 0xFF9D);
}

bool IsAsciiLetter(char32_t cp) {
  return (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z');
}

bool IsAsciiDigit(char32_t cp) { return cp >= '0' && cp <= '9'; }

bool IsFullwidthLetter(char32_t cp) {
  return (cp >= 0xFF21 && cp <= 0xFF3A) || (cp >= 0xFF41 && cp <= 0xFF5A);
}

bool IsSpace(char32_t cp) {
  return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == '\v' ||
         cp == '\f' || cp == 0x00A0 || cp == 0x3000;
}

// 。．！？!?、，, and white space.
bool IsPhraseDelimiter(char32_t cp) {
  switch (cp) {
    case 0x3002:  // 。
    case 0xFF0E:  // ．
    case 0xFF01:  // ！
    case 0xFF1F:  // ？
    case '!':
    case '?':
    case 0x3001:  // 、
    case 0xFF0C:  // ，
    case ',':
      return true;
    default:
      return IsSpace(cp);
  }
}

// A phrase must start with one of these (the user history refuses values
// that do not start with kana, kanji or a latin letter).
bool IsPhraseStart(char32_t cp) {
  return IsHiragana(cp) || IsKatakanaLetter(cp) || IsKanji(cp) ||
         IsAsciiLetter(cp) || IsFullwidthLetter(cp);
}

// Removes ASCII white space and U+3000 at both ends.
absl::string_view TrimSpaces(absl::string_view s) {
  static constexpr absl::string_view kIdeographicSpace = "\xE3\x80\x80";
  while (true) {
    if (!s.empty() && (s.front() == ' ' || s.front() == '\t' ||
                       s.front() == '\r' || s.front() == '\n' ||
                       s.front() == '\v' || s.front() == '\f')) {
      s.remove_prefix(1);
    } else if (s.substr(0, kIdeographicSpace.size()) == kIdeographicSpace) {
      s.remove_prefix(kIdeographicSpace.size());
    } else {
      break;
    }
  }
  while (true) {
    if (!s.empty() && (s.back() == ' ' || s.back() == '\t' ||
                       s.back() == '\r' || s.back() == '\n' ||
                       s.back() == '\v' || s.back() == '\f')) {
      s.remove_suffix(1);
    } else if (s.size() >= kIdeographicSpace.size() &&
               s.substr(s.size() - kIdeographicSpace.size()) ==
                   kIdeographicSpace) {
      s.remove_suffix(kIdeographicSpace.size());
    } else {
      break;
    }
  }
  return s;
}

bool HasKanaOrKanji(absl::string_view text) {
  for (size_t pos = 0; pos < text.size();) {
    const char32_t cp = NextCodePoint(text, &pos);
    if (IsHiragana(cp) || IsKatakanaLetter(cp) || IsKanji(cp)) return true;
  }
  return false;
}

bool HasKatakanaOrKanji(absl::string_view text) {
  for (size_t pos = 0; pos < text.size();) {
    const char32_t cp = NextCodePoint(text, &pos);
    if (IsKatakanaLetter(cp) || IsKanji(cp)) return true;
  }
  return false;
}

bool LooksLikeAddressOrCode(absl::string_view piece) {
  for (const absl::string_view mark :
       {"://", "@", "\xEF\xBC\xA0" /* ＠ */, "{", "}", ";", "<", ">"}) {
    if (piece.find(mark) != absl::string_view::npos) return true;
  }
  return false;
}

// Keeps `piece` (already trimmed) when it is a usable phrase.
bool IsUsablePhrase(absl::string_view piece) {
  if (piece.empty() || piece.size() > kMaxPhraseBytes) return false;
  const size_t chars = CharsLen(piece);
  if (chars < kMinPhraseChars || chars > kMaxPhraseChars) return false;
  size_t pos = 0;
  if (!IsPhraseStart(NextCodePoint(piece, &pos))) return false;
  if (LooksLikeAddressOrCode(piece)) return false;
  if (piece.find("\xEF\xBF\xBD") != absl::string_view::npos) return false;
  return HasKanaOrKanji(piece);
}

// ---- words with their position (for the "flow" rows) ----------------------
// Mirrors TopicMemory::ExtractWords exactly, but also tells whether a word
// follows the previous word with only a short kana / punctuation gap. The
// test checks that the words are the same as ExtractWords'.

enum class Script { kOther, kKanji, kKatakana, kLatin };

Script ClassifyCodePoint(char32_t cp) {
  if (IsKanji(cp)) return Script::kKanji;
  if ((cp >= 0x30A1 && cp <= 0x30FA) || cp == 0x30FC ||
      (cp >= 0xFF66 && cp <= 0xFF9D)) {
    return Script::kKatakana;
  }
  if (IsAsciiLetter(cp) || IsAsciiDigit(cp) || IsFullwidthLetter(cp)) {
    return Script::kLatin;
  }
  return Script::kOther;
}

struct WordSpan {
  std::string word;
  size_t begin = 0;
  size_t end = 0;
  bool latin = false;
};

std::vector<WordSpan> WordSpans(absl::string_view text) {
  constexpr size_t kMinKanjiChars = 2;
  constexpr size_t kMinKatakanaChars = 2;
  constexpr size_t kMinLatinChars = 3;
  constexpr size_t kMaxWordChars = 16;
  std::vector<WordSpan> words;
  Script current = Script::kOther;
  size_t run_start = 0;
  size_t run_chars = 0;
  size_t run_end = 0;

  auto flush = [&]() {
    if (current != Script::kOther && run_chars > 0) {
      size_t min_chars = kMinLatinChars;
      if (current == Script::kKanji) min_chars = kMinKanjiChars;
      if (current == Script::kKatakana) min_chars = kMinKatakanaChars;
      if (run_chars >= min_chars && run_chars <= kMaxWordChars) {
        WordSpan span;
        span.word = std::string(text.substr(run_start, run_end - run_start));
        span.begin = run_start;
        span.end = run_end;
        span.latin = current == Script::kLatin;
        if (span.latin) {
          for (char& c : span.word) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
          }
        }
        words.push_back(std::move(span));
      }
    }
    current = Script::kOther;
    run_chars = 0;
  };

  size_t pos = 0;
  while (pos < text.size()) {
    const size_t start = pos;
    const char32_t cp = NextCodePoint(text, &pos);
    const Script script = ClassifyCodePoint(cp);
    if (script == Script::kOther && current == Script::kKatakana &&
        cp == 0x30FB) {
      run_end = pos;
      continue;
    }
    if (script != current) {
      flush();
      current = script;
      run_start = start;
    }
    if (script != Script::kOther) {
      ++run_chars;
      run_end = pos;
    }
  }
  flush();
  return words;
}

// levelup.py GAP: ^[ぁ-ん、。 　]{0,4}$
bool IsFlowGap(absl::string_view gap) {
  size_t chars = 0;
  for (size_t pos = 0; pos < gap.size();) {
    const char32_t cp = NextCodePoint(gap, &pos);
    const bool ok = (cp >= 0x3041 && cp <= 0x3093) || cp == 0x3001 ||
                    cp == 0x3002 || cp == ' ' || cp == 0x3000;
    if (!ok || ++chars > 4) return false;
  }
  return true;
}

// Latin words that are numbers ("2026") or long letter+digit mixes (ids,
// passwords) are not used for rows.
bool IsUsableRowWord(const WordSpan& span) {
  if (!span.latin) return true;
  const char first = span.word.front();
  if (first >= '0' && first <= '9') return false;
  const bool has_digit =
      std::any_of(span.word.begin(), span.word.end(),
                  [](char c) { return c >= '0' && c <= '9'; });
  return !(has_digit && span.word.size() >= 6);
}

// Replaces URLs and e-mail addresses with a space.
std::string RemoveUrlsAndAddresses(absl::string_view text) {
  std::string out(text);
  auto is_url_char = [](char c) {
    return static_cast<unsigned char>(c) > 0x20 &&
           static_cast<unsigned char>(c) < 0x7F;
  };
  auto is_mail_char = [](char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '%' ||
           c == '+' || c == '-';
  };
  for (const absl::string_view scheme : {"https://", "http://"}) {
    size_t pos = 0;
    while ((pos = out.find(scheme.data(), pos, scheme.size())) !=
           std::string::npos) {
      size_t end = pos;
      while (end < out.size() && is_url_char(out[end])) ++end;
      out.replace(pos, end - pos, " ");
      pos += 1;
    }
  }
  size_t at = 0;
  while ((at = out.find('@', at)) != std::string::npos) {
    size_t begin = at;
    while (begin > 0 && is_mail_char(out[begin - 1])) --begin;
    size_t end = at + 1;
    while (end < out.size() && is_mail_char(out[end])) ++end;
    out.replace(begin, end - begin, " ");
    at = begin + 1;
  }
  return out;
}

int ScoreOf(int count) {
  const long score = std::lround(25.0 * std::log(1.0 + count));
  return static_cast<int>(std::min<long>(99, score));
}

bool IsValidField(absl::string_view s) {
  return !s.empty() && s.find_first_of("\t\r\n") == absl::string_view::npos;
}

bool IsValidKind(absl::string_view kind) {
  return kind == "assoc" || kind == "flow";
}

// Parses one line of the personal table (no line break). Same rules as
// SetPersonalData() in continuation_data.cc, but strict about the score.
bool ParseRow(absl::string_view line, PersonalRow* row) {
  if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
  if (line.empty() || line.front() == '#') return false;
  std::vector<absl::string_view> f;
  while (true) {
    const size_t tab = line.find('\t');
    f.push_back(line.substr(0, tab));
    if (tab == absl::string_view::npos) break;
    line.remove_prefix(tab + 1);
  }
  if (f.size() != 4 || !IsValidKind(f[0]) || f[1].empty() || f[2].empty()) {
    return false;
  }
  int score = 0;
  if (!absl::SimpleAtoi(f[3], &score) || score <= 0) return false;
  row->kind = std::string(f[0]);
  row->key = std::string(f[1]);
  row->word = std::string(f[2]);
  row->score = std::min(score, 99);
  return true;
}

}  // namespace

std::vector<std::string> SplitIntoTexts(absl::string_view pasted) {
  std::vector<std::string> texts;
  while (!pasted.empty()) {
    const size_t eol = pasted.find('\n');
    const absl::string_view line = TrimSpaces(pasted.substr(0, eol));
    pasted.remove_prefix(eol == absl::string_view::npos ? pasted.size()
                                                        : eol + 1);
    if (!line.empty()) texts.emplace_back(line);
  }
  return texts;
}

std::vector<std::string> SplitIntoPhrases(absl::string_view text) {
  std::vector<std::string> phrases;
  std::unordered_set<std::string> seen;
  auto emit = [&](absl::string_view piece) {
    piece = TrimSpaces(piece);
    // "了解." : the user history refuses values that end with a period.
    while (!piece.empty() && piece.back() == '.') {
      piece.remove_suffix(1);
      piece = TrimSpaces(piece);
    }
    if (!IsUsablePhrase(piece)) return;
    std::string s(piece);
    if (seen.insert(s).second) phrases.push_back(std::move(s));
  };
  size_t piece_start = 0;
  size_t pos = 0;
  while (pos < text.size()) {
    const size_t start = pos;
    const char32_t cp = NextCodePoint(text, &pos);
    if (IsPhraseDelimiter(cp)) {
      emit(text.substr(piece_start, start - piece_start));
      piece_start = pos;
    }
  }
  emit(text.substr(piece_start));
  return phrases;
}

std::vector<std::string> ContentWords(absl::string_view text) {
  return TopicMemory::ExtractWords(text);
}

std::vector<std::string> HistoryEntries(absl::Span<const std::string> texts,
                                        size_t max_entries, bool* truncated) {
  std::vector<std::string> entries;
  std::unordered_set<std::string> seen;
  if (truncated != nullptr) *truncated = false;
  // Returns false when the limit is reached.
  auto add = [&](const std::string& entry) {
    if (seen.count(entry) > 0) return true;
    if (entries.size() >= max_entries) {
      if (truncated != nullptr) *truncated = true;
      return false;
    }
    seen.insert(entry);
    entries.push_back(entry);
    return true;
  };
  for (const std::string& text : texts) {
    for (const std::string& phrase : SplitIntoPhrases(text)) {
      if (!add(phrase)) return entries;
    }
    for (const std::string& word : ContentWords(text)) {
      if (!HasKatakanaOrKanji(word) || word.size() > kMaxPhraseBytes) continue;
      if (!add(word)) return entries;
    }
  }
  return entries;
}

std::vector<PersonalRow> BuildRows(absl::Span<const std::string> texts,
                                   int min_count) {
  // levelup.py: for b in uniq[i + 1:i + 8]
  constexpr size_t kAssocWindow = 8;
  using Pair = std::pair<std::string, std::string>;
  std::map<Pair, int> assoc;
  std::map<Pair, int> flow;
  for (const std::string& raw : texts) {
    const std::string text = RemoveUrlsAndAddresses(raw);
    if (!HasKanaOrKanji(text)) continue;
    const std::vector<WordSpan> spans = WordSpans(text);
    std::vector<std::string> uniq;
    std::set<std::string> in_uniq;
    for (const WordSpan& span : spans) {
      if (IsUsableRowWord(span) && in_uniq.insert(span.word).second) {
        uniq.push_back(span.word);
      }
    }
    for (size_t i = 0; i < uniq.size(); ++i) {
      for (size_t j = i + 1; j < uniq.size() && j < i + kAssocWindow; ++j) {
        ++assoc[Pair(uniq[i], uniq[j])];
        ++assoc[Pair(uniq[j], uniq[i])];
      }
    }
    for (size_t k = 1; k < spans.size(); ++k) {
      const WordSpan& prev = spans[k - 1];
      const WordSpan& cur = spans[k];
      if (prev.word == cur.word || !IsUsableRowWord(prev) ||
          !IsUsableRowWord(cur)) {
        continue;
      }
      if (IsFlowGap(absl::string_view(text).substr(
              prev.end, cur.begin - prev.end))) {
        ++flow[Pair(prev.word, cur.word)];
      }
    }
  }

  std::vector<PersonalRow> rows;
  for (const auto& [kind, table] :
       {std::pair<const char*, const std::map<Pair, int>*>("assoc", &assoc),
        std::pair<const char*, const std::map<Pair, int>*>("flow", &flow)}) {
    std::map<std::string, std::vector<std::pair<std::string, int>>> per_key;
    for (const auto& [pair, count] : *table) {
      if (count >= min_count) {
        per_key[pair.first].emplace_back(pair.second, count);
      }
    }
    for (auto& [key, list] : per_key) {
      std::stable_sort(list.begin(), list.end(),
                       [](const auto& a, const auto& b) {
                         return a.second > b.second;
                       });
      if (list.size() > kMaxWordsPerKey) list.resize(kMaxWordsPerKey);
      for (const auto& [word, count] : list) {
        rows.push_back(PersonalRow{kind, key, word, ScoreOf(count)});
      }
    }
  }
  std::sort(rows.begin(), rows.end(),
            [](const PersonalRow& a, const PersonalRow& b) {
              return std::tie(a.kind, a.key, a.word, a.score) <
                     std::tie(b.kind, b.key, b.word, b.score);
            });
  return rows;
}

std::string MergePersonalTable(absl::string_view existing_file_contents,
                               absl::Span<const PersonalRow> new_rows,
                               MergeStats* stats) {
  using Triple = std::tuple<std::string, std::string, std::string>;
  struct Value {
    int score = 0;
    int old_score = 0;  // 0: not in the file before
  };
  std::map<Triple, Value> rows;

  absl::string_view rest = existing_file_contents;
  while (!rest.empty()) {
    const size_t eol = rest.find('\n');
    const absl::string_view line = rest.substr(0, eol);
    rest.remove_prefix(eol == absl::string_view::npos ? rest.size() : eol + 1);
    PersonalRow row;
    if (!ParseRow(line, &row)) continue;
    Value& v = rows[Triple(row.kind, row.key, row.word)];
    v.score = std::max(v.score, row.score);
    v.old_score = v.score;
  }
  for (const PersonalRow& row : new_rows) {
    if (!IsValidKind(row.kind) || !IsValidField(row.key) ||
        !IsValidField(row.word) || row.score <= 0) {
      continue;
    }
    Value& v = rows[Triple(row.kind, row.key, row.word)];
    v.score = std::max(v.score, std::min(row.score, 99));
  }

  // At most kMaxWordsPerKey words per (kind, key): the map is sorted by
  // (kind, key, word), so each group is contiguous.
  std::vector<std::pair<Triple, Value>> kept;
  for (auto it = rows.begin(); it != rows.end();) {
    auto group_end = it;
    std::vector<std::pair<Triple, Value>> group;
    while (group_end != rows.end() &&
           std::get<0>(group_end->first) == std::get<0>(it->first) &&
           std::get<1>(group_end->first) == std::get<1>(it->first)) {
      group.push_back(*group_end);
      ++group_end;
    }
    std::stable_sort(group.begin(), group.end(),
                     [](const auto& a, const auto& b) {
                       return a.second.score > b.second.score;
                     });
    if (group.size() > kMaxWordsPerKey) group.resize(kMaxWordsPerKey);
    kept.insert(kept.end(), group.begin(), group.end());
    it = group_end;
  }
  if (kept.size() > kMaxTableRows) {
    std::stable_sort(kept.begin(), kept.end(),
                     [](const auto& a, const auto& b) {
                       return a.second.score > b.second.score;
                     });
    kept.resize(kMaxTableRows);
  }
  std::sort(kept.begin(), kept.end(), [](const auto& a, const auto& b) {
    return a.first < b.first;
  });

  MergeStats local;
  std::string out(kPersonalTableHeader);
  out.push_back('\n');
  for (const auto& [triple, value] : kept) {
    if (value.old_score == 0) {
      ++local.added;
    } else if (value.score > value.old_score) {
      ++local.raised;
    }
    out.append(std::get<0>(triple));
    out.push_back('\t');
    out.append(std::get<1>(triple));
    out.push_back('\t');
    out.append(std::get<2>(triple));
    out.push_back('\t');
    out.append(std::to_string(value.score));
    out.push_back('\n');
  }
  local.total = kept.size();
  if (stats != nullptr) *stats = local;
  return out;
}

}  // namespace mozc::prediction::personal_text_import
