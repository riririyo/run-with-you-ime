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


// sakiyomi: topic clusters of common words (word -> fine and coarse cluster
// id, built offline from chiVe, Apache-2.0; see data/continuation/README.md).
// Used to prefer, among homophones, the one that belongs to the topic of the
// last 30 minutes (汽車 after 新幹線, 文量 after 文章).

#ifndef MOZC_PREDICTION_TOPIC_CLUSTERS_H_
#define MOZC_PREDICTION_TOPIC_CLUSTERS_H_

#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "absl/strings/string_view.h"

namespace mozc::prediction {

struct TopicEvidence {
  std::unordered_map<std::string, double> kanji;
  std::unordered_map<int, double> fine;
  std::unordered_map<int, double> coarse;
  bool empty() const { return kanji.empty() && fine.empty() && coarse.empty(); }
};

class TopicClusters {
 public:
  struct Ids {
    int fine = -1;
    int coarse = -1;
  };
  // Cluster ids of `word`; fine == -1 when the word is not in the table.
  static Ids Lookup(absl::string_view word);
  static size_t Size();

  // From the live topic words (word, weight in [0,1]): kanji-sharing evidence
  // plus the summed weight of each cluster the words belong to.
  static TopicEvidence BuildEvidence(
      const std::vector<std::pair<std::string, double>>& topics);

  // A word of the same coarse topic counts this much of a same-fine-cluster
  // word.
  static constexpr double kCoarseFactor = 0.9;
  // Cost bonus (>= 0, 0 = none) of a homophone candidate: the best of the
  // kanji it shares with the topic and its cluster evidence.
  static int Bonus(absl::string_view value, const TopicEvidence& evidence);
};

}  // namespace mozc::prediction

#endif  // MOZC_PREDICTION_TOPIC_CLUSTERS_H_
