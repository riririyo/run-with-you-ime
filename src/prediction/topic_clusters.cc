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


#include "prediction/topic_clusters.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "absl/strings/string_view.h"
#include "prediction/topic_memory.h"

namespace mozc::prediction {
namespace {

struct Entry {
  const char* word;
  uint16_t fine;
  uint16_t coarse;
};

// Sorted by UTF-8 bytes.
const Entry kEntries[] = {
#include "data/continuation/topic_clusters.inc"
};

}  // namespace

TopicClusters::Ids TopicClusters::Lookup(absl::string_view word) {
  Ids ids;
  const Entry* begin = std::begin(kEntries);
  const Entry* end = std::end(kEntries);
  const Entry* it = std::lower_bound(
      begin, end, word, [](const Entry& e, absl::string_view w) {
        return absl::string_view(e.word) < w;
      });
  if (it != end && absl::string_view(it->word) == word) {
    ids.fine = it->fine;
    ids.coarse = it->coarse;
  }
  return ids;
}

size_t TopicClusters::Size() { return std::size(kEntries); }

TopicEvidence TopicClusters::BuildEvidence(
    const std::vector<std::pair<std::string, double>>& topics) {
  TopicEvidence evidence;
  evidence.kanji = TopicMemory::KanjiEvidence(topics);
  for (const auto& [word, weight] : topics) {
    const Ids ids = Lookup(word);
    if (ids.fine < 0) continue;
    evidence.fine[ids.fine] += weight;
    evidence.coarse[ids.coarse] += weight;
  }
  return evidence;
}

int TopicClusters::Bonus(absl::string_view value, const TopicEvidence& evidence) {
  if (evidence.empty()) return 0;
  const int kanji = TopicMemory::KanjiBonus(value, evidence.kanji);
  const Ids ids = Lookup(value);
  double best = 0.0;
  if (ids.fine >= 0) {
    const auto f = evidence.fine.find(ids.fine);
    if (f != evidence.fine.end()) best = f->second;
    const auto c = evidence.coarse.find(ids.coarse);
    if (c != evidence.coarse.end()) {
      best = std::max(best, kCoarseFactor * c->second);
    }
  }
  int cluster = 0;
  if (best >= TopicMemory::kMinKanjiEvidence) {
    cluster = std::min(TopicMemory::kMaxKanjiBonus,
                       static_cast<int>(best *
                                        TopicMemory::kKanjiBonusPerEvidence));
  }
  return std::max(kanji, cluster);
}

}  // namespace mozc::prediction
