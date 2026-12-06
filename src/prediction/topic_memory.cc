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


#include "prediction/topic_memory.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <mutex>  // NOLINT
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/string_view.h"

namespace mozc::prediction {
namespace {

enum class Script { kOther, kKanji, kKatakana, kLatin };

constexpr size_t kMinKanjiChars = 2;
constexpr size_t kMinKatakanaChars = 2;
constexpr size_t kMinLatinChars = 3;
constexpr size_t kMaxWordChars = 16;
// One mention can add up to this much; repeated mentions saturate here.
constexpr double kMaxStrength = 2.0;

// Decodes one UTF-8 code point at text[*pos] and advances *pos. Invalid bytes
// are returned as U+FFFD one byte at a time.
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

Script ClassifyCodePoint(char32_t cp) {
  if ((cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0x3400 && cp <= 0x4DBF) ||
      cp == 0x3005 || cp == 0x3007 || (cp >= 0x20000 && cp <= 0x2A6DF)) {
    return Script::kKanji;
  }
  // Katakana block, katakana prolonged sound mark U+30FC, half-width katakana.
  if ((cp >= 0x30A1 && cp <= 0x30FA) || cp == 0x30FC ||
      (cp >= 0xFF66 && cp <= 0xFF9D)) {
    return Script::kKatakana;
  }
  if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') ||
      (cp >= '0' && cp <= '9') || (cp >= 0xFF21 && cp <= 0xFF3A) ||
      (cp >= 0xFF41 && cp <= 0xFF5A)) {
    return Script::kLatin;
  }
  return Script::kOther;
}

bool IsKatakanaMiddleDot(char32_t cp) { return cp == 0x30FB; }

std::string LowerAscii(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return s;
}

}  // namespace

TopicMemory& TopicMemory::Global() {
  static TopicMemory* instance = new TopicMemory();
  return *instance;
}

double TopicMemory::DecayFactor(int64_t age_seconds) {
  if (age_seconds < 0) age_seconds = 0;
  if (age_seconds >= kExpireSeconds) return 0.0;
  return std::pow(0.5, static_cast<double>(age_seconds) /
                           static_cast<double>(kHalfLifeSeconds));
}

std::vector<std::string> TopicMemory::ExtractWords(absl::string_view text) {
  std::vector<std::string> words;
  Script current = Script::kOther;
  size_t run_start = 0;
  size_t run_chars = 0;
  size_t run_end = 0;  // byte offset just after the last char of the run

  auto flush = [&]() {
    if (current != Script::kOther && run_chars > 0) {
      std::string word(text.substr(run_start, run_end - run_start));
      const size_t min_chars = current == Script::kKanji      ? kMinKanjiChars
                               : current == Script::kKatakana ? kMinKatakanaChars
                                                              : kMinLatinChars;
      if (run_chars >= min_chars && run_chars <= kMaxWordChars) {
        if (current == Script::kLatin) word = LowerAscii(std::move(word));
        words.push_back(std::move(word));
      }
    }
    current = Script::kOther;
    run_chars = 0;
  };

  size_t pos = 0;
  while (pos < text.size()) {
    const size_t start = pos;
    const char32_t cp = NextCodePoint(text, &pos);
    Script script = ClassifyCodePoint(cp);
    if (script == Script::kOther && current == Script::kKatakana &&
        IsKatakanaMiddleDot(cp)) {
      // Keep "スティービー・ワンダー" together; the dot itself is not counted.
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

namespace {

std::string MakeKey(absl::string_view app, absl::string_view word) {
  std::string key;
  key.reserve(app.size() + 1 + word.size());
  key.append(app.data(), app.size());
  key.push_back('\n');
  key.append(word.data(), word.size());
  return key;
}

absl::string_view AppOfKey(const std::string& key) {
  return absl::string_view(key).substr(0, key.find('\n'));
}

absl::string_view WordOfKey(const std::string& key) {
  return absl::string_view(key).substr(key.find('\n') + 1);
}

double AppFactor(absl::string_view entry_app, absl::string_view app) {
  if (entry_app.empty() || app.empty() || entry_app == app) {
    return TopicMemory::kSameAppFactor;
  }
  return TopicMemory::kOtherAppFactor;
}

}  // namespace

double TopicMemory::CurrentWeightLocked(const Entry& entry,
                                        int64_t now_seconds) const {
  const double value =
      entry.strength * DecayFactor(now_seconds - entry.time);
  return std::min(1.0, value);
}

void TopicMemory::Record(absl::string_view text, int64_t now_seconds,
                         absl::string_view app) {
  std::vector<std::string> words = ExtractWords(text);
  if (words.empty()) return;
  std::lock_guard<std::mutex> lock(mutex_);

  // Forget expired words first.
  for (auto it = words_.begin(); it != words_.end();) {
    if (now_seconds - it->second.time >= kExpireSeconds) {
      it = words_.erase(it);
    } else {
      ++it;
    }
  }

  for (std::string& word : words) {
    Entry& entry = words_[MakeKey(app, word)];
    const double decayed =
        entry.strength * DecayFactor(now_seconds - entry.time);
    entry.strength = std::min(kMaxStrength, decayed + 1.0);
    entry.time = now_seconds;
  }

  while (words_.size() > kMaxWords) {
    auto weakest = words_.begin();
    double weakest_weight = 1e18;
    for (auto it = words_.begin(); it != words_.end(); ++it) {
      const double w = it->second.strength *
                       DecayFactor(now_seconds - it->second.time);
      if (w < weakest_weight) {
        weakest_weight = w;
        weakest = it;
      }
    }
    words_.erase(weakest);
  }
}

double TopicMemory::Weight(absl::string_view word, int64_t now_seconds,
                           absl::string_view app) const {
  std::lock_guard<std::mutex> lock(mutex_);
  double best = 0.0;
  for (const auto& [key, entry] : words_) {
    if (WordOfKey(key) != word) continue;
    const double w = std::min(
        1.0, CurrentWeightLocked(entry, now_seconds) *
                 AppFactor(AppOfKey(key), app));
    best = std::max(best, w);
  }
  return best;
}

std::vector<std::pair<std::string, double>> TopicMemory::Topics(
    int64_t now_seconds, size_t limit, absl::string_view app) const {
  std::unordered_map<std::string, double> best;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& [key, entry] : words_) {
      const double w = CurrentWeightLocked(entry, now_seconds) *
                       AppFactor(AppOfKey(key), app);
      if (w <= 0.0) continue;
      double& slot = best[std::string(WordOfKey(key))];
      slot = std::max(slot, std::min(1.0, w));
    }
  }
  std::vector<std::pair<std::string, double>> result(best.begin(), best.end());
  std::sort(result.begin(), result.end(),
            [](const auto& a, const auto& b) {
              if (a.second != b.second) return a.second > b.second;
              return a.first < b.first;
            });
  if (result.size() > limit) result.resize(limit);
  return result;
}

std::unordered_map<std::string, double> TopicMemory::KanjiEvidence(
    const std::vector<std::pair<std::string, double>>& topics) {
  // Kanji that appear in very many words and so carry no topic.
  static const char* const kCommon[] = {
      "的", "者", "性", "化", "人", "中", "大", "小", "時", "日", "本", "今",
      "事", "物", "年", "月", "数", "分", "出", "入", "上", "下", "合", "会",
      "社", "用", "方", "地", "実", "自", "気", "目", "手", "前", "後", "間",
      "同", "新", "高", "長", "不", "無", "一", "二", "三", "何", "場", "所"};
  std::unordered_map<std::string, double> evidence;
  for (const auto& [word, weight] : topics) {
    // Distinct kanji of this word (one word counts once per kanji).
    std::vector<std::string> seen;
    for (size_t i = 0; i + 2 < word.size();) {
      const unsigned char c = static_cast<unsigned char>(word[i]);
      const size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
      if (len == 3 && i + 3 <= word.size() && c >= 0xE4 && c <= 0xE9) {
        const std::string ch = word.substr(i, 3);
        bool common = false;
        for (const char* k : kCommon) {
          if (ch == k) common = true;
        }
        if (!common &&
            std::find(seen.begin(), seen.end(), ch) == seen.end()) {
          seen.push_back(ch);
          evidence[ch] += weight;
        }
      }
      i += len;
    }
  }
  return evidence;
}

int TopicMemory::KanjiBonus(
    absl::string_view value,
    const std::unordered_map<std::string, double>& evidence) {
  if (evidence.empty()) return 0;
  double best = 0.0;
  for (size_t i = 0; i + 2 < value.size();) {
    const unsigned char c = static_cast<unsigned char>(value[i]);
    const size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    if (len == 3 && i + 3 <= value.size() && c >= 0xE4 && c <= 0xE9) {
      const auto it = evidence.find(std::string(value.substr(i, 3)));
      if (it != evidence.end()) best = std::max(best, it->second);
    }
    i += len;
  }
  if (best < kMinKanjiEvidence) return 0;
  return std::min(kMaxKanjiBonus,
                  static_cast<int>(best * kKanjiBonusPerEvidence));
}

void TopicMemory::Clear() {
  std::lock_guard<std::mutex> lock(mutex_);
  words_.clear();
}

size_t TopicMemory::size() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return words_.size();
}

}  // namespace mozc::prediction
