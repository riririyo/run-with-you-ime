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
#include <map>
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
#include "prediction/continuation_user.h"
#include "prediction/personal_memory.h"
#include "prediction/small_lm.h"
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

// Chain of taken candidates: words that were taken from the offered list, one
// after the other. A commit of anything else (typed text) ends the chain.
// RAM only, ends after kChainSeconds without a commit.
constexpr int64_t kChainSeconds = 120;
struct ChainState {
  std::vector<std::string> words;
  int64_t last = 0;
};
ChainState& Chain() {
  static ChainState state;
  return state;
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
  out.offset = context.run_with_you_zero_query_offset();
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

// static
bool ContinuationDecoder::InChain() {
  const ChainState& c = Chain();
  return !c.words.empty() && NowSeconds() - c.last <= kChainSeconds;
}

// static
bool ContinuationDecoder::InChain(absl::string_view word) {
  if (!InChain()) return false;
  const ChainState& c = Chain();
  return std::find(c.words.begin(), c.words.end(), word) != c.words.end();
}

// static
void ContinuationDecoder::TakeChain(absl::string_view committed) {
  if (committed.empty()) return;
  const int64_t now = NowSeconds();
  ChainState& c = Chain();
  if (!c.words.empty() && now - c.last > kChainSeconds) c.words.clear();
  c.words.emplace_back(committed);
  if (c.words.size() > 32) c.words.erase(c.words.begin());
  c.last = now;
}

// static
void ContinuationDecoder::ClearChain() { Chain().words.clear(); }

// static
bool ContinuationDecoder::IsEnabled(const ConversionRequest& request) {
  return request.config().run_with_you_continuation();
}

// static
bool ContinuationDecoder::IsTooShort(absl::string_view word) {
  const size_t len = Util::CharsLen(word);
  if (len <= 1) return true;
  if (len == 2 && !Util::ContainsScriptType(word, Util::KANJI)) return true;
  static constexpr absl::string_view kParticles[] = {
      "について", "に関して", "によって", "において", "として", "による",
      "から",     "まで",     "より",     "ので",     "のに",   "けど",
      "でも",     "には",     "では",     "とは",     "への",   "での"};
  for (absl::string_view p : kParticles) {
    if (word == p) return true;
  }
  return false;
}

std::vector<std::pair<std::string, double>> ContinuationDecoder::Suggest(
    absl::string_view history, int64_t now_seconds,
    const ContinuationContext& context, std::string* anchor_out) const {
  std::vector<std::pair<std::string, double>> out;
  if (anchor_out != nullptr) anchor_out->clear();
  if (AppTone::IsOff(context.app)) return out;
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
  if (anchor_out != nullptr) *anchor_out = anchor;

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
      // Words taken from the list in a row (a chain) are never offered again,
      // however long ago in the chain they were taken.
      if (InChain(word)) continue;
      tone_scores[word] = score / kToneUnit;
      scores[word] += score / kToneUnit;
    }
  }

  const double min_score = std::max(
      context.min_score, anchor.empty() ? kTopicOnlyThreshold : kMinScore);
  for (const auto& [word, base_score] : scores) {
    if (word == anchor) continue;
    const bool is_tone = tone_scores.count(word) > 0;
    // Do not offer what has just been typed again (no loops). Tone words are
    // short and common, so only the very last characters count for them.
    if (!is_tone && recent.find(word) != std::string::npos) continue;
    if (is_tone && following_head.compare(0, word.size(), word) == 0) continue;
    if (!anchor.empty() && anchor.find(word) != std::string::npos) continue;
    // Removed by the user ("never show again").
    if (ContinuationUser::IsSuppressed(word)) continue;
    if (ContinuationUser::IsVulgar(word)) continue;
    // Too short to be worth a place on the list (tone endings are curated).
    if (!is_tone && IsTooShort(word)) continue;
    // Ignored again and again in this context.
    const int weight = ContinuationUser::LearnedWeight(anchor, word);
    if (weight <= ContinuationUser::kHideWeight) continue;

    double score = base_score;
    // The user's own words come before the common ones.
    if (IsPersonalWord(word)) score *= kPersonalFactor;
    if (ContinuationUser::IsChosenWord(word)) score += kChosenWordBonus;
    score += weight * ContinuationUser::kScorePerWeight;
    // Only when confident.
    if (score < min_score) continue;
    out.emplace_back(word, score);
  }
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
    if (a.second != b.second) return a.second > b.second;
    return a.first < b.first;
  });
  // At most kMaxToneResults tone words, then the overall limit.
  // The list length follows the "suggestions_size" setting (3 by default in
  // the tests, 5 on Windows); topic-only lists are one shorter.
  size_t limit = anchor.empty() ? kMaxTopicOnlyResults : kMaxResults;
  if (context.max_results > 0) {
    limit = anchor.empty() ? std::max<size_t>(kMaxTopicOnlyResults,
                                              context.max_results - 1)
                           : context.max_results;
  }
  limit += context.offset;
  std::vector<std::pair<std::string, double>> limited;
  size_t tone_count = 0;
  for (auto& entry : out) {
    if (limited.size() >= limit) break;
    if (tone_scores.count(entry.first) > 0) {
      if (tone_count >= kMaxToneResults + context.offset / 2) continue;
      ++tone_count;
    }
    limited.push_back(std::move(entry));
  }
  if (context.offset > 0) {
    limited.erase(limited.begin(),
                  limited.begin() +
                      std::min(context.offset, limited.size()));
  }
  return limited;
}

std::vector<Result> ContinuationDecoder::Decode(
    const ConversionRequest& request) const {
  if (!IsEnabled(request)) return {};
  if (IsSuppressedField(request)) return {};
  const std::string history = PrecedingTextOf(request);
  if (history.empty()) return {};
  MaybeLoadPersonalData();
  AppTone::MaybeLoadUserData();
  ContinuationUser::MaybeLoad();

  // Small AI (opt-in): ask for the continuation of this text now, so that it
  // is ready at the first typed kana. Never waits for the answer.
  {
    SmallLm& lm = SmallLm::Global();
    lm.Configure(request.config().run_with_you_small_lm());
    if (request.config().run_with_you_small_lm() && !request.incognito_mode() &&
        !request.context().is_private_input() && lm.IsActive()) {
      lm.RequestAsync(SmallLm::NormalizeContext(history));
    }
  }
  std::vector<Result> results;
  int wcost = kBaseWcost;
  ContinuationContext context = ContextOf(request.context());
  context.max_results =
      static_cast<size_t>(std::clamp<int>(request.config().suggestions_size(), 1, 9));
  const int64_t now = NowSeconds();
  std::string anchor;
  const auto words = Suggest(history, now, context, &anchor);
  // Remember what was offered: a later commit tells whether it was chosen or
  // ignored (and the delete-candidate operation can find it).
  std::vector<std::string> shown;
  for (const auto& entry : words) shown.push_back(entry.first);
  ContinuationUser::NoteShown(anchor, shown, now);
  for (const auto& [word, score] : words) {
    Result result;
    result.SetTypesAndTokenAttributes(SUFFIX, Token::NONE);
    result.attributes |= converter::Attribute::DISABLE_RESCORING;
    // Lets the user remove the candidate with the usual "delete from history"
    // operation (it is added to continuation_suppress.tsv).
    result.attributes |= converter::Attribute::USER_SEGMENT_HISTORY_REWRITER;
    result.key = word;
    result.value = word;
    result.wcost = wcost;
    result.lid = 0;
    result.rid = 0;
    results.push_back(std::move(result));
    wcost += kWcostStep;
  }
  // Copy history: what was copied a moment ago.
  if (request.config().run_with_you_copy_history_size() > 0 &&
      context.offset == 0) {
    CopyHistory::Global().SetCapacity(
        request.config().run_with_you_copy_history_size());
    CopyHistory::MaybeLoadFile();
    std::vector<std::string> topic_words;
    // Only look at the topic when something was copied a moment ago.
    if (!CopyHistory::Global().RecentItem(now, 600).empty()) {
      for (const auto& [word, weight] :
           memory_->Topics(now, 12, context.app)) {
        topic_words.push_back(word);
      }
    }
    const std::string copied = CopiedTextSuggestion(history, now, topic_words);
    if (!copied.empty()) {
      Result result;
      result.SetTypesAndTokenAttributes(SUFFIX, Token::NONE);
      result.attributes |= converter::Attribute::DISABLE_RESCORING;
      result.key = copied;
      result.value = copied;
      result.wcost = wcost;
      result.lid = 0;
      result.rid = 0;
      results.push_back(std::move(result));
    }
  }
  return results;
}

namespace {
std::mutex& CopiedCounterMutex() {
  static std::mutex* m = new std::mutex();
  return *m;
}
std::map<std::string, int>& CopiedCounter() {
  static std::map<std::string, int>* c = new std::map<std::string, int>();
  return *c;
}
}  // namespace

// static
void ContinuationDecoder::ResetCopiedTextCounter() {
  std::lock_guard<std::mutex> lock(CopiedCounterMutex());
  CopiedCounter().clear();
}

// static
std::string ContinuationDecoder::CopiedTextSuggestion(
    absl::string_view history, int64_t now_seconds,
    const std::vector<std::string>& topic_words) {
  constexpr int64_t kFreshSeconds = 60;
  constexpr int64_t kTopicSeconds = 10 * 60;
  constexpr int kMaxShown = 3;
  constexpr size_t kMaxChars = 60;
  const std::string copied =
      CopyHistory::Global().RecentItem(now_seconds, kTopicSeconds);
  if (copied.empty() || Util::CharsLen(copied) > kMaxChars) return "";
  if (copied.find('\n') != std::string::npos) return "";
  // Never show something that looks like a password by itself.
  if (LooksLikeSecret(copied)) return "";
  if (!history.empty() && history.find(copied) != absl::string_view::npos) {
    return "";
  }
  const bool fresh =
      CopyHistory::Global().RecentItem(now_seconds, kFreshSeconds) == copied;
  bool on_topic = false;
  for (const std::string& word : topic_words) {
    if (!word.empty() && copied.find(word) != std::string::npos) {
      on_topic = true;
      break;
    }
  }
  if (!fresh && !on_topic) return "";
  std::lock_guard<std::mutex> lock(CopiedCounterMutex());
  int& shown = CopiedCounter()[copied];
  if (shown >= kMaxShown) return "";
  ++shown;
  if (CopiedCounter().size() > 100) CopiedCounter().clear();
  return copied;
}

namespace {
// The last text that was recorded, to skip a second record of one commit.
std::mutex& LastRecordedMutex() {
  static std::mutex* m = new std::mutex();
  return *m;
}
std::string& LastRecordedText() {
  static std::string* t = new std::string();
  return *t;
}
absl::Time& LastRecordedTime() {
  static absl::Time* t = new absl::Time(absl::InfinitePast());
  return *t;
}
void NoteRecorded(absl::string_view text) {
  std::lock_guard<std::mutex> lock(LastRecordedMutex());
  LastRecordedText().assign(text.data(), text.size());
  LastRecordedTime() = Clock::GetAbslTime();
}
bool RecordedJustNow(absl::string_view text) {
  std::lock_guard<std::mutex> lock(LastRecordedMutex());
  return LastRecordedText() == text &&
         Clock::GetAbslTime() - LastRecordedTime() < absl::Seconds(3);
}
}  // namespace

void ContinuationDecoder::RecordDirectCommit(const ConversionRequest& request,
                                             absl::string_view text) const {
  if (text.empty() || !IsEnabled(request)) return;
  if (RecordedJustNow(text)) return;
  Result result;
  result.key = std::string(text);
  result.value = std::string(text);
  RecordCommit(request, absl::MakeConstSpan(&result, 1));
}

void ContinuationDecoder::RecordCommit(
    const ConversionRequest& request, absl::Span<const Result> committed) const {
  if (!IsEnabled(request)) return;
  if (committed.empty()) return;
  {
    std::string all;
    for (const Result& r : committed) absl::StrAppend(&all, r.value);
    NoteRecorded(all);
  }
  const int64_t now = NowSeconds();
  const std::string app =
      AppTone::NormalizeExeName(request.context().application_exe_name());
  // Nothing is learned or remembered here. What was offered is forgotten, so
  // a later commit elsewhere does not count against it.
  const auto skip = [&now]() {
    ContinuationUser::NoteShown("", {}, now);
  };
  if (request.incognito_mode() || IsSuppressedField(request) ||
      // Text from a private field must not be kept, not even in RAM.
      request.context().is_private_input() ||
      request.config().history_learning_level() ==
          config::Config::NO_HISTORY ||
      AppTone::IsOff(app)) {
    skip();
    return;
  }
  std::string text;
  std::vector<std::string> values;
  for (const Result& r : committed) {
    if (r.attributes & (converter::Attribute::NO_LEARNING |
                        converter::Attribute::NO_SUGGEST_LEARNING)) {
      skip();
      return;
    }
    absl::StrAppend(&text, r.value);
    values.push_back(r.value);
  }
  values.push_back(text);
  // Choosing a continuation candidate is a positive example; offered but
  // ignored candidates a small negative one.
  ContinuationUser::MaybeLoad();
  ContinuationUser::NoteCommit(values, now);
  ContinuationUser::FlushIfDue(now);
  // Only the application name is kept (never the window title).
  memory_->Record(text, now, app);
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
  if (!IsEnabled(request)) return {};
  if (IsSuppressedField(request)) return {};
  const std::string app =
      AppTone::NormalizeExeName(request.context().application_exe_name());
  if (AppTone::IsOff(app)) return {};
  return TopicBoostWeights(now_seconds, app,
                           request.context().preceding_text());
}

}  // namespace mozc::prediction
