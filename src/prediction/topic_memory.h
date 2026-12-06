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


// Run with you: short-term topic memory.
//
// Remembers the content words of what the user committed in the last 30
// minutes. The memory lives only in RAM: it is never written to disk, and it
// is dropped when the process exits. A word counts fully when it has just
// been typed, half after 10 minutes and nothing after 30 minutes.
//
// This file intentionally depends only on the C++ standard library and
// absl::string_view so that the logic is easy to test.

#ifndef MOZC_PREDICTION_TOPIC_MEMORY_H_
#define MOZC_PREDICTION_TOPIC_MEMORY_H_

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "absl/strings/string_view.h"

namespace mozc::prediction {

class TopicMemory {
 public:
  // The weight of a word halves every kHalfLifeSeconds.
  static constexpr int64_t kHalfLifeSeconds = 10 * 60;
  // A word older than this is forgotten.
  static constexpr int64_t kExpireSeconds = 30 * 60;
  // Upper bound of remembered words (the weakest are dropped first).
  static constexpr size_t kMaxWords = 256;

  TopicMemory() = default;
  TopicMemory(const TopicMemory&) = delete;
  TopicMemory& operator=(const TopicMemory&) = delete;

  // The process-wide instance used by the converter.
  static TopicMemory& Global();

  // Extracts content words (kanji runs, katakana runs, latin words) from
  // `text`. Hiragana-only text, symbols and spaces are ignored.
  static std::vector<std::string> ExtractWords(absl::string_view text);

  // A topic typed in the same application counts fully, one typed in another
  // application counts this much. Without an application name (empty) on
  // either side every topic counts fully.
  static constexpr double kSameAppFactor = 1.0;
  static constexpr double kOtherAppFactor = 0.6;

  // Remembers the words of `text` as of `now_seconds` (unix time), typed in
  // the application `app` (e.g. "slack.exe"; empty when unknown). Only the
  // application name is kept, never a window title.
  void Record(absl::string_view text, int64_t now_seconds,
              absl::string_view app = "");

  // Returns the weight in [0, 1] of `word`, 0 when unknown or expired.
  // `app` is the application being typed in now (see kOtherAppFactor).
  double Weight(absl::string_view word, int64_t now_seconds,
                absl::string_view app = "") const;

  // Returns the live words, strongest first, at most `limit` of them.
  std::vector<std::pair<std::string, double>> Topics(
      int64_t now_seconds, size_t limit, absl::string_view app = "") const;

  // Kanji-sharing evidence for homophone choice. For each ordinary kanji of
  // the live topic words the weights of the (distinct) words containing it
  // are summed: 文 from 文章 and 文字 gives about 2. Very common kanji that
  // say nothing about a topic (的, 者, 人, 中...) are left out.
  static std::unordered_map<std::string, double> KanjiEvidence(
      const std::vector<std::pair<std::string, double>>& topics);

  // Cost bonus (0 = none) for a homophone candidate `value`: the best kanji
  // it shares with the topic. Needs evidence of at least kMinKanjiEvidence
  // (one fresh word, or older / several words adding up).
  static constexpr double kMinKanjiEvidence = 0.9;
  static constexpr int kKanjiBonusPerEvidence = 2400;
  static constexpr int kMaxKanjiBonus = 3500;
  static int KanjiBonus(
      absl::string_view value,
      const std::unordered_map<std::string, double>& evidence);

  void Clear();
  size_t size() const;

  // Weight of a mention that happened `age_seconds` ago (0 after expiry).
  static double DecayFactor(int64_t age_seconds);

 private:
  struct Entry {
    double strength = 0;  // strength as of `time`
    int64_t time = 0;
  };

  double CurrentWeightLocked(const Entry& entry, int64_t now_seconds) const;

  // Key: application name, '\n', word. The application part is empty when it
  // is unknown.
  mutable std::mutex mutex_;
  std::unordered_map<std::string, Entry> words_;
};

}  // namespace mozc::prediction

#endif  // MOZC_PREDICTION_TOPIC_MEMORY_H_
