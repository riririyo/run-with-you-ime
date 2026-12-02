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
#include "prediction/app_tone.h"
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
// Words of the sentence being written count as a topic of this weight.
constexpr double kContextTopicWeight = 1.0;
// Words after the cursor count less.
constexpr double kFollowingTopicWeight = 0.5;
constexpr size_t kContextChars = 120;
constexpr size_t kFollowingChars = 100;
constexpr size_t kContextWords = 6;
// Tone words are scored on this scale (their table score is 1..99).
constexpr double kToneUnit = 60.0;
// A tone word typed within this many characters is not offered again.
constexpr size_t kToneRepeatWindowChars = 20;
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

// The last few distinct content words of `text`, newest first.
std::vector<std::string> RecentWords(absl::string_view text, size_t limit) {
  const std::vector<std::string> words = TopicMemory::ExtractWords(text);
  std::vector<std::string> out;
  for (auto it = words.rbegin(); it != words.rend() && out.size() < limit;
       ++it) {
    if (std::find(out.begin(), out.end(), *it) == out.end()) {
      out.push_back(*it);
    }
  }
  return out;
}

// True when the text ends a sentence (so a closing phrase fits).
bool EndsSentence(absl::string_view text) {
  while (!text.empty() && (text.back() == ' ' || text.back() == '\n' ||
                           text.back() == '\t' || text.back() == '\r')) {
    text.remove_suffix(1);
  }
  static constexpr absl::string_view kMarks[] = {"。", "！", "？", "!", "?",
                                                 "．", "."};
  for (absl::string_view mark : kMarks) {
    if (EndsWith(text, mark)) return true;
  }
  return false;
}

void MergeMax(std::vector<std::pair<std::string, double>>* topics,
              const std::string& word, double weight) {
  for (auto& entry : *topics) {
    if (entry.first == word) {
      entry.second = std::max(entry.second, weight);
      return;
    }
  }
  topics->emplace_back(word, weight);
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

// static
ContinuationContext ContinuationDecoder::ContextOf(
    const commands::Context& context) {
  ContinuationContext out;
  out.app = AppTone::NormalizeExeName(context.application_exe_name());
  out.tone = AppTone::Resolve(out.app, context.foreground_window_title());
  out.following_text = context.following_text();
  return out;
}

// static
bool ContinuationDecoder::IsSuppressedField(const ConversionRequest& request) {
  switch (request.composer().GetInputFieldType()) {
    case commands::Context::PASSWORD:
    case commands::Context::NUMBER:
    case commands::Context::TEL:
      return true;
    default:
      break;
  }
  return request.context().non_prose_input_field();
}

// static
std::string ContinuationDecoder::PrecedingTextOf(
    const ConversionRequest& request) {
  const absl::string_view preceding = request.context().preceding_text();
  if (!preceding.empty()) return std::string(preceding);
  return std::string(request.converter_history_value(-1));
}

std::vector<std::pair<std::string, double>> ContinuationDecoder::Suggest(
    absl::string_view history, int64_t now_seconds,
    const ContinuationContext& context) const {
  std::vector<std::pair<std::string, double>> out;
  const std::string tail = LastChars(history, kHistoryChars);
  if (tail.empty()) return out;
  std::string recent = LastChars(history, kRepeatWindowChars);
  // What follows the cursor is not offered again either.
  std::string following_head;
  if (!context.following_text.empty()) {
    const size_t len = Util::CharsLen(context.following_text);
    following_head = std::string(Util::Utf8SubString(
        context.following_text, 0, std::min(len, kFollowingChars)));
    absl::StrAppend(&recent, "\n", following_head);
  }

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

  // Topics: the last 30 minutes (same application first), plus the words of
  // the sentence being written and the words after the cursor.
  std::vector<std::pair<std::string, double>> topics =
      memory_->Topics(now_seconds, kTopicLimit, context.app);
  for (const std::string& word :
       RecentWords(LastChars(history, kContextChars), kContextWords)) {
    MergeMax(&topics, word, kContextTopicWeight);
  }
  for (const std::string& word :
       RecentWords(following_head, kContextWords)) {
    MergeMax(&topics, word, kFollowingTopicWeight);
  }
  for (const auto& [topic, weight] : topics) {
    if (topic == anchor) continue;
    for (const auto& [word, score] : LookupAssoc(topic)) {
      scores[word] += kTopicWeight * weight * score / kAssocUnit;
    }
  }

  // Tone words (endings / closing phrases) of the application.
  std::unordered_map<std::string, double> tone_scores;
  if (context.tone != Tone::kDefault) {
    const std::string tone_recent = LastChars(history, kToneRepeatWindowChars);
    for (const auto& [word, score] :
         AppTone::Words(context.tone, EndsSentence(history))) {
      if (tone_recent.find(word) != std::string::npos) continue;
      tone_scores[word] = score / kToneUnit;
      scores[word] += score / kToneUnit;
    }
  }

  for (const auto& [word, score] : scores) {
    if (word == anchor) continue;
    const bool is_tone = tone_scores.count(word) > 0;
    // Do not offer what has just been typed again (no loops). Tone words are
    // short and common, so only the very last characters count for them.
    if (!is_tone && recent.find(word) != std::string::npos) continue;
    if (is_tone && following_head.compare(0, word.size(), word) == 0) continue;
    if (!anchor.empty() && anchor.find(word) != std::string::npos) continue;
    if (anchor.empty() && score < kTopicOnlyThreshold) continue;
    out.emplace_back(word, score);
  }
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
    if (a.second != b.second) return a.second > b.second;
    return a.first < b.first;
  });
  // At most kMaxToneResults tone words, then the overall limit.
  const size_t limit = anchor.empty() ? kMaxTopicOnlyResults : kMaxResults;
  std::vector<std::pair<std::string, double>> limited;
  size_t tone_count = 0;
  for (auto& entry : out) {
    if (limited.size() >= limit) break;
    if (tone_scores.count(entry.first) > 0) {
      if (tone_count >= kMaxToneResults) continue;
      ++tone_count;
    }
    limited.push_back(std::move(entry));
  }
  return limited;
}

std::vector<Result> ContinuationDecoder::Decode(
    const ConversionRequest& request) const {
  if (IsSuppressedField(request)) return {};
  const std::string history = PrecedingTextOf(request);
  if (history.empty()) return {};
  MaybeLoadPersonalData();
  AppTone::MaybeLoadUserData();

  std::vector<Result> results;
  int wcost = kBaseWcost;
  const ContinuationContext context = ContextOf(request.context());
  for (const auto& [word, score] :
       Suggest(history, NowSeconds(), context)) {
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
  if (IsSuppressedField(request)) return;
  // Text from a private field must not be kept, not even in RAM.
  if (request.context().is_private_input()) return;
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
  // Only the application name is kept (never the window title).
  memory_->Record(text, NowSeconds(),
                  AppTone::NormalizeExeName(
                      request.context().application_exe_name()));
}

std::unordered_map<std::string, double> ContinuationDecoder::TopicBoostWeights(
    int64_t now_seconds, absl::string_view app,
    absl::string_view context_text) const {
  std::unordered_map<std::string, double> boost;
  if (memory_->size() == 0 && context_text.empty()) return boost;
  MaybeLoadPersonalData();
  std::vector<std::pair<std::string, double>> topics =
      memory_->Topics(now_seconds, kBoostTopicLimit, app);
  for (const std::string& word :
       RecentWords(LastChars(context_text, kContextChars), kContextWords)) {
    MergeMax(&topics, word, kContextTopicWeight);
  }
  for (const auto& [topic, weight] : topics) {
    double& self = boost[topic];
    self = std::max(self, weight);
    for (const auto& [word, score] : LookupAssoc(topic)) {
      double& b = boost[word];
      b = std::max(b, 0.6 * weight * std::min(1.0, score / kAssocUnit));
    }
  }
  return boost;
}

std::unordered_map<std::string, double> ContinuationDecoder::TopicBoostWeights(
    const ConversionRequest& request, int64_t now_seconds) const {
  if (IsSuppressedField(request)) return {};
  return TopicBoostWeights(
      now_seconds,
      AppTone::NormalizeExeName(request.context().application_exe_name()),
      request.context().preceding_text());
}

}  // namespace mozc::prediction
