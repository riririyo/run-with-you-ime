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


#include "prediction/continuation_decoder.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <mutex>  // NOLINT
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "absl/time/time.h"
#include "absl/types/span.h"
#include "base/clock.h"
#include "base/file_util.h"
#include "base/system_util.h"
#include "base/util.h"
#include "converter/attribute.h"
#include "dictionary/dictionary_token.h"
#include "prediction/continuation_data.h"
#include "prediction/result.h"
#include "prediction/topic_memory.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"

namespace mozc::prediction {
namespace {

using ::mozc::dictionary::Token;

// Scores in the data are 1..99. 40 is a typical strong association.
constexpr double kAssocUnit = 40.0;
constexpr double kFlowUnit = 80.0;
constexpr double kFlowWeight = 0.6;
// Topics other than the word just typed count less.
constexpr double kTopicWeight = 0.3;
// A topic-only suggestion (no word typed just before) needs this much.
constexpr double kTopicOnlyThreshold = 0.35;
constexpr size_t kTopicLimit = 6;
constexpr size_t kBoostTopicLimit = 8;
// How much of the text before the cursor is looked at.
constexpr size_t kHistoryChars = 40;
// How far back a word counts as "already typed" (never offered again).
constexpr size_t kRepeatWindowChars = 300;
constexpr int kBaseWcost = 700;
constexpr int kWcostStep = 100;

bool EndsWith(absl::string_view s, absl::string_view suffix) {
  return s.size() >= suffix.size() &&
         s.substr(s.size() - suffix.size()) == suffix;
}

std::string LastChars(absl::string_view text, size_t n) {
  const size_t len = Util::CharsLen(text);
  if (len <= n) return std::string(text);
  return std::string(Util::Utf8SubString(text, len - n, n));
}

// Finds the longest word at the end of `text` that exists in the data.
std::string FindAnchor(absl::string_view text) {
  std::vector<std::string> words = TopicMemory::ExtractWords(text);
  if (words.empty()) return "";
  std::vector<std::string> candidates;
  const std::string& last = words.back();
  if (EndsWith(text, last)) {
    if (words.size() >= 2) {
      const std::string joined = absl::StrCat(words[words.size() - 2], last);
      if (EndsWith(text, joined)) candidates.push_back(joined);
    }
    candidates.push_back(last);
  }
  for (const std::string& c : candidates) {
    if (!LookupAssoc(c).empty() || !LookupFlow(c).empty()) return c;
  }
  return "";
}

}  // namespace

ContinuationDecoder::ContinuationDecoder(TopicMemory* memory)
    : memory_(memory) {}

// static
void ContinuationDecoder::MaybeLoadPersonalData() {
  static std::mutex* mutex = new std::mutex();
  static int64_t last_check = 0;
  static uint64_t last_stamp = 0;
  static bool loaded = false;

  const int64_t now = NowSeconds();
  std::lock_guard<std::mutex> lock(*mutex);
  if (last_check != 0 && now - last_check < 60) return;
  last_check = now;

  const std::string path = FileUtil::JoinPath(
      SystemUtil::GetUserProfileDirectory(), "continuation_personal.tsv");
  const auto stamp = FileUtil::GetModificationTime(path);
  if (!stamp.ok()) {
    if (loaded) {
      ClearPersonalData();
      loaded = false;
    }
    return;
  }
  if (loaded && *stamp == last_stamp) return;
  const auto contents = FileUtil::GetContents(path);
  if (!contents.ok()) return;
  SetPersonalData(*contents);
  last_stamp = *stamp;
  loaded = true;
}

// static
int64_t ContinuationDecoder::NowSeconds() {
  return absl::ToUnixSeconds(Clock::GetAbslTime());
}

// static
std::string ContinuationDecoder::StripTrailingParticles(
    absl::string_view text) {
  static constexpr absl::string_view kParticles[] = {
      "について", "に関して", "によって", "として", "から", "まで", "より",
      "での",     "への",     "との",     "には",   "では", "とは", "でも",
      "にも",     "の",       "は",       "が",     "を",   "に",   "で",
      "と",       "も",       "へ",       "や",     "、",   "。",   "，",
      "．",       "！",       "？",       "!",      "?",    ",",    ".",
      " ",        "　",       "\t",       "\n",     "\r",
  };
  absl::string_view s = text;
  bool stripped = true;
  while (stripped && !s.empty()) {
    stripped = false;
    for (absl::string_view p : kParticles) {
      if (s.size() > p.size() && EndsWith(s, p)) {
        s.remove_suffix(p.size());
        stripped = true;
        break;
      }
    }
  }
  return std::string(s);
}

std::vector<std::pair<std::string, double>> ContinuationDecoder::Suggest(
    absl::string_view history, int64_t now_seconds) const {
  std::vector<std::pair<std::string, double>> out;
  const std::string tail = LastChars(history, kHistoryChars);
  if (tail.empty()) return out;
  const std::string recent = LastChars(history, kRepeatWindowChars);

  const std::string anchor = FindAnchor(StripTrailingParticles(tail));

  std::unordered_map<std::string, double> scores;
  if (!anchor.empty()) {
    for (const auto& [word, score] : LookupAssoc(anchor)) {
      scores[word] += score / kAssocUnit;
    }
    for (const auto& [word, score] : LookupFlow(anchor)) {
      scores[word] += kFlowWeight * score / kFlowUnit;
    }
  }
  for (const auto& [topic, weight] : memory_->Topics(now_seconds, kTopicLimit)) {
    if (topic == anchor) continue;
    for (const auto& [word, score] : LookupAssoc(topic)) {
      scores[word] += kTopicWeight * weight * score / kAssocUnit;
    }
  }

  for (const auto& [word, score] : scores) {
    if (word == anchor) continue;
    // Do not offer what has just been typed again (no loops).
    if (recent.find(word) != std::string::npos) continue;
    if (!anchor.empty() && anchor.find(word) != std::string::npos) continue;
    if (anchor.empty() && score < kTopicOnlyThreshold) continue;
    out.emplace_back(word, score);
  }
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
    if (a.second != b.second) return a.second > b.second;
    return a.first < b.first;
  });
  const size_t limit = anchor.empty() ? kMaxTopicOnlyResults : kMaxResults;
  if (out.size() > limit) out.resize(limit);
  return out;
}

std::vector<Result> ContinuationDecoder::Decode(
    const ConversionRequest& request) const {
  if (request.composer().GetInputFieldType() == commands::Context::PASSWORD) {
    return {};
  }
  absl::string_view history = request.converter_history_value(-1);
  if (history.empty()) history = request.context().preceding_text();
  if (history.empty()) return {};
  MaybeLoadPersonalData();

  std::vector<Result> results;
  int wcost = kBaseWcost;
  for (const auto& [word, score] : Suggest(history, NowSeconds())) {
    Result result;
    result.SetTypesAndTokenAttributes(SUFFIX, Token::NONE);
    result.attributes |= converter::Attribute::DISABLE_RESCORING;
    result.key = word;
    result.value = word;
    result.wcost = wcost;
    result.lid = 0;
    result.rid = 0;
    results.push_back(std::move(result));
    wcost += kWcostStep;
  }
  return results;
}

void ContinuationDecoder::RecordCommit(
    const ConversionRequest& request, absl::Span<const Result> committed) const {
  if (committed.empty()) return;
  if (request.incognito_mode()) return;
  if (request.composer().GetInputFieldType() == commands::Context::PASSWORD) {
    return;
  }
  if (request.config().history_learning_level() ==
      config::Config::NO_HISTORY) {
    return;
  }
  std::string text;
  for (const Result& r : committed) {
    if (r.attributes & (converter::Attribute::NO_LEARNING |
                        converter::Attribute::NO_SUGGEST_LEARNING)) {
      return;
    }
    absl::StrAppend(&text, r.value);
  }
  memory_->Record(text, NowSeconds());
}

std::unordered_map<std::string, double> ContinuationDecoder::TopicBoostWeights(
    int64_t now_seconds) const {
  std::unordered_map<std::string, double> boost;
  if (memory_->size() == 0) return boost;
  MaybeLoadPersonalData();
  for (const auto& [topic, weight] :
       memory_->Topics(now_seconds, kBoostTopicLimit)) {
    double& self = boost[topic];
    self = std::max(self, weight);
    for (const auto& [word, score] : LookupAssoc(topic)) {
      double& b = boost[word];
      b = std::max(b, 0.6 * weight * std::min(1.0, score / kAssocUnit));
    }
  }
  return boost;
}

}  // namespace mozc::prediction
