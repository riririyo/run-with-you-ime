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

#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "base/clock.h"
#include "base/clock_mock.h"
#include "composer/composer.h"
#include "converter/attribute.h"
#include "data_manager/testing/mock_data_manager.h"
#include "engine/modules.h"
#include "prediction/app_tone.h"
#include "prediction/continuation_data.h"
#include "prediction/result.h"
#include "prediction/topic_memory.h"
#include "prediction/zero_query_decoder.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "testing/gmock.h"
#include "testing/gunit.h"

namespace mozc::prediction {
namespace {

using ::testing::Contains;

bool Has(const std::vector<std::pair<std::string, double>>& v,
         const std::string& word) {
  for (const auto& [w, s] : v) {
    if (w == word) return true;
  }
  return false;
}

bool HasValue(const std::vector<Result>& v, const std::string& word) {
  for (const Result& r : v) {
    if (r.value == word) return true;
  }
  return false;
}

Result HistoryResult(const std::string& key, const std::string& value) {
  Result result;
  result.key = key;
  result.value = value;
  return result;
}

Result Committed(const std::string& value) {
  Result result;
  result.key = value;
  result.value = value;
  return result;
}

class ContinuationDecoderTest : public ::testing::Test {
 protected:
  void SetUp() override {
    clock_ = std::make_unique<ClockMock>(
        absl::FromUnixSeconds(1'800'000'000));
    Clock::SetClockForUnitTest(clock_.get());
    TopicMemory::Global().Clear();
  }
  void TearDown() override {
    Clock::SetClockForUnitTest(nullptr);
    ClearPersonalData();
    AppTone::ClearUserData();
    TopicMemory::Global().Clear();
  }
  std::unique_ptr<ClockMock> clock_;
};

TEST_F(ContinuationDecoderTest, DataIsLoaded) {
  EXPECT_GT(AssocSize(), 10000);
  EXPECT_GT(FlowSize(), 500);
  const ContinuationRow row = LookupAssoc("小沢健二");
  ASSERT_FALSE(row.empty());
  EXPECT_EQ(row[0].first, "アルバム");
  EXPECT_TRUE(LookupAssoc("存在しない語の例ですよ").empty());
  EXPECT_TRUE(LookupAssoc("").empty());
}

TEST_F(ContinuationDecoderTest, PersonalRowsAreAddedToTheBuiltInOnes) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  EXPECT_EQ(PersonalSize(), 0);
  const size_t n = SetPersonalData(
      "# comment\n"
      "assoc\t小沢健二\t弾き語り\t99\n"
      "flow\tツアーグッズ\t先行販売\t60\n"
      "bogus\tx\ty\t1\n"
      "assoc\tonly three\tfields\n");
  EXPECT_EQ(n, 2);
  EXPECT_EQ(PersonalSize(), 2);
  const ContinuationRow row = LookupAssoc("小沢健二");
  ASSERT_FALSE(row.empty());
  EXPECT_EQ(row[0].first, "弾き語り");
  EXPECT_EQ(row[1].first, "アルバム");  // the built-in rows stay
  const auto words = decoder.Suggest("ツアーグッズの", 1'800'000'000);
  EXPECT_TRUE(Has(words, "先行販売"));
  ClearPersonalData();
  EXPECT_EQ(PersonalSize(), 0);
  EXPECT_EQ(LookupAssoc("小沢健二")[0].first, "アルバム");
}

TEST_F(ContinuationDecoderTest, StripTrailingParticles) {
  EXPECT_EQ(ContinuationDecoder::StripTrailingParticles("小沢健二の"),
            "小沢健二");
  EXPECT_EQ(ContinuationDecoder::StripTrailingParticles("小沢健二について、"),
            "小沢健二");
  EXPECT_EQ(ContinuationDecoder::StripTrailingParticles("小沢健二"),
            "小沢健二");
  // Never strips everything.
  EXPECT_EQ(ContinuationDecoder::StripTrailingParticles("の"), "の");
}

TEST_F(ContinuationDecoderTest, MusicWordsAfterCommittingOzawaKenji) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  const auto words = decoder.Suggest("小沢健二の", 1'800'000'000);
  ASSERT_FALSE(words.empty());
  EXPECT_LE(words.size(), ContinuationDecoder::kMaxResults);
  EXPECT_TRUE(Has(words, "アルバム") || Has(words, "音楽活動") ||
              Has(words, "シングル"));
}

TEST_F(ContinuationDecoderTest, ZeroQueryDecoderAddsMusicWords) {
  auto modules = engine::Modules::Create(
      std::make_unique<testing::MockDataManager>());
  ASSERT_TRUE(modules.ok());
  const ZeroQueryDecoder decoder(**modules);

  commands::Request request_proto;
  request_proto.set_zero_query_suggestion(true);
  const Result history = HistoryResult("おざわけんじの", "小沢健二の");
  const ConversionRequest request = ConversionRequestBuilder()
                                        .SetHistoryResult(history)
                                        .SetRequest(request_proto)
                                        .Build();
  const std::vector<Result> results = decoder.Decode(request);
  EXPECT_TRUE(HasValue(results, "アルバム") || HasValue(results, "音楽活動") ||
              HasValue(results, "シングル"));
  // Modest: the continuation part adds only a few candidates.
  int n = 0;
  for (const Result& r : results) {
    if (r.value == "アルバム" || r.value == "音楽活動" ||
        r.value == "シングル" || r.value == "出演" || r.value == "活動") {
      ++n;
    }
  }
  EXPECT_LE(n, static_cast<int>(ContinuationDecoder::kMaxResults));
}

TEST_F(ContinuationDecoderTest, NothingForUnknownWordsWithoutTopic) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  EXPECT_TRUE(decoder.Suggest("ありがとうございます", 1'800'000'000).empty());
  EXPECT_TRUE(decoder.Suggest("", 1'800'000'000).empty());
}

TEST_F(ContinuationDecoderTest, TopicOfRecentCommitsBringsRelatedWords) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  const int64_t now = 1'800'000'000;
  memory.Record("サッカー", now);
  // No known word right before the cursor, but the topic is soccer.
  const auto fresh = decoder.Suggest("きのうは", now);
  EXPECT_FALSE(fresh.empty());
  EXPECT_LE(fresh.size(), ContinuationDecoder::kMaxTopicOnlyResults);
  // 10 minutes later the topic is too weak to suggest on its own.
  EXPECT_TRUE(decoder.Suggest("きのうは", now + 10 * 60).empty());
  // 30 minutes later it is gone completely.
  EXPECT_TRUE(decoder.Suggest("きのうは", now + 30 * 60).empty());
}

TEST_F(ContinuationDecoderTest, TopicBoostHalvesAndExpires) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  const int64_t now = 1'800'000'000;
  memory.Record("サッカー", now);
  auto boost = decoder.TopicBoostWeights(now);
  EXPECT_DOUBLE_EQ(boost["サッカー"], 1.0);
  EXPECT_GT(boost["ボール"], 0.0);
  boost = decoder.TopicBoostWeights(now + 10 * 60);
  EXPECT_NEAR(boost["サッカー"], 0.5, 1e-9);
  EXPECT_TRUE(decoder.TopicBoostWeights(now + 30 * 60).empty());
}

TEST_F(ContinuationDecoderTest, RecordCommitRemembersNormalInput) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  composer::Composer composer;
  const ConversionRequest request =
      ConversionRequestBuilder().SetComposer(composer).Build();
  const std::vector<Result> committed = {Committed("小沢健二"), Committed("の")};
  decoder.RecordCommit(request, committed);
  EXPECT_GT(memory.Weight("小沢健二", ContinuationDecoder::NowSeconds()), 0.0);
}

TEST_F(ContinuationDecoderTest, RecordCommitSkipsPasswordFields) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  composer::Composer composer;
  composer.SetInputFieldType(commands::Context::PASSWORD);
  const ConversionRequest request =
      ConversionRequestBuilder().SetComposer(composer).Build();
  decoder.RecordCommit(request, {Committed("秘密の合言葉")});
  EXPECT_EQ(memory.size(), 0);
}

TEST_F(ContinuationDecoderTest, RecordCommitSkipsIncognitoAndNoHistory) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  {
    ConversionRequest::Options options;
    options.incognito_mode = true;
    const ConversionRequest request =
        ConversionRequestBuilder().SetOptions(options).Build();
    decoder.RecordCommit(request, {Committed("小沢健二")});
    EXPECT_EQ(memory.size(), 0);
  }
  {
    config::Config config;
    config.set_history_learning_level(config::Config::NO_HISTORY);
    const ConversionRequest request =
        ConversionRequestBuilder().SetConfig(config).Build();
    decoder.RecordCommit(request, {Committed("小沢健二")});
    EXPECT_EQ(memory.size(), 0);
  }
  {
    Result no_learning = Committed("小沢健二");
    no_learning.attributes |= converter::Attribute::NO_LEARNING;
    const ConversionRequest request = ConversionRequestBuilder().Build();
    decoder.RecordCommit(request, {no_learning});
    EXPECT_EQ(memory.size(), 0);
  }
}

TEST_F(ContinuationDecoderTest, DecodeReturnsNothingInPasswordFields) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  composer::Composer composer;
  composer.SetInputFieldType(commands::Context::PASSWORD);
  const Result history = HistoryResult("おざわけんじの", "小沢健二の");
  const ConversionRequest request = ConversionRequestBuilder()
                                        .SetComposer(composer)
                                        .SetHistoryResult(history)
                                        .Build();
  EXPECT_TRUE(decoder.Decode(request).empty());
}

TEST_F(ContinuationDecoderTest, TopicMemoryFollowsTheClock) {
  composer::Composer composer;
  const ConversionRequest request =
      ConversionRequestBuilder().SetComposer(composer).Build();
  ContinuationDecoder().RecordCommit(request, {Committed("サッカー")});
  const int64_t t0 = ContinuationDecoder::NowSeconds();
  EXPECT_DOUBLE_EQ(TopicMemory::Global().Weight("サッカー", t0), 1.0);
  clock_->Advance(absl::Minutes(10));
  EXPECT_NEAR(TopicMemory::Global().Weight(
                  "サッカー", ContinuationDecoder::NowSeconds()),
              0.5, 1e-9);
  clock_->Advance(absl::Minutes(20));
  EXPECT_EQ(TopicMemory::Global().Weight(
                "サッカー", ContinuationDecoder::NowSeconds()),
            0.0);
}

// Tapping the top candidate again and again must not loop or repeat itself.
TEST_F(ContinuationDecoderTest, RepeatedTappingDoesNotLoop) {
  for (const std::string start : {"小沢健二の", "東京の", "サッカーの", "この"}) {
    TopicMemory memory;
    const ContinuationDecoder decoder(&memory);
    std::string text = start;
    std::set<std::string> used;
    for (int i = 0; i < 15; ++i) {
      const auto words = decoder.Suggest(text, 1'800'000'000);
      if (words.empty()) break;
      const std::string& top = words.front().first;
      EXPECT_TRUE(used.insert(top).second)
          << "repeated " << top << " in " << text;
      absl::StrAppend(&text, top, "の");
      memory.Record(top, 1'800'000'000);
    }
  }
}

// ---- application tone ----

ConversionRequest RequestIn(const std::string& exe, const std::string& title,
                            const std::string& history_value,
                            const std::string& preceding_text,
                            const composer::Composer& composer) {
  commands::Context context;
  if (!exe.empty()) context.set_application_exe_name(exe);
  if (!title.empty()) context.set_foreground_window_title(title);
  if (!preceding_text.empty()) context.set_preceding_text(preceding_text);
  Result history;
  history.key = history_value;
  history.value = history_value;
  ConversionRequestBuilder builder;
  builder.SetComposer(composer).SetContext(context);
  if (!history_value.empty()) builder.SetHistoryResult(history);
  return builder.Build();
}

TEST_F(ContinuationDecoderTest, ToneIsChosenFromTheApplicationName) {
  EXPECT_GE(AppTone::BuiltInAppCount(), 12);
  EXPECT_EQ(AppTone::Resolve("slack.exe", ""), Tone::kPolite);
  EXPECT_EQ(AppTone::Resolve("SLACK.EXE", ""), Tone::kPolite);
  EXPECT_EQ(AppTone::Resolve("ms-teams.exe", ""), Tone::kPolite);
  EXPECT_EQ(AppTone::Resolve("Teams.exe", ""), Tone::kPolite);
  EXPECT_EQ(AppTone::Resolve("OUTLOOK.EXE", ""), Tone::kPolite);
  EXPECT_EQ(AppTone::Resolve("olk.exe", ""), Tone::kPolite);
  EXPECT_EQ(AppTone::Resolve("WINWORD.EXE", ""), Tone::kPolite);
  EXPECT_EQ(AppTone::Resolve("POWERPNT.EXE", ""), Tone::kPolite);
  EXPECT_EQ(AppTone::Resolve("EXCEL.EXE", ""), Tone::kPolite);
  EXPECT_EQ(AppTone::Resolve("LINE.exe", ""), Tone::kCasual);
  EXPECT_EQ(AppTone::Resolve("Discord.exe", ""), Tone::kCasual);
  EXPECT_EQ(AppTone::Resolve("claude.exe", ""), Tone::kInstruction);
  EXPECT_EQ(AppTone::Resolve("ChatGPT.exe", ""), Tone::kInstruction);
  // A full path is fine; unknown applications and browsers are the default.
  EXPECT_EQ(AppTone::Resolve("C:\\Program Files\\Slack\\slack.exe", ""),
            Tone::kPolite);
  EXPECT_EQ(AppTone::Resolve("notepad.exe", ""), Tone::kDefault);
  EXPECT_EQ(AppTone::Resolve("chrome.exe", ""), Tone::kDefault);
  EXPECT_EQ(AppTone::Resolve("", ""), Tone::kDefault);
}

TEST_F(ContinuationDecoderTest, BrowserTitleIsOnlyUsedForTheTone) {
  EXPECT_EQ(AppTone::Resolve("chrome.exe", "受信トレイ - Gmail - Google Chrome"),
            Tone::kPolite);
  EXPECT_EQ(AppTone::Resolve("msedge.exe", "ChatGPT - Microsoft Edge"),
            Tone::kInstruction);
  // ASCII keywords match whole words only.
  EXPECT_EQ(AppTone::Resolve("chrome.exe", "Online shop - Google Chrome"),
            Tone::kDefault);
  EXPECT_EQ(AppTone::Resolve("chrome.exe", "LINE - Google Chrome"),
            Tone::kCasual);
  // A row for the executable wins over the title.
  EXPECT_EQ(AppTone::Resolve("line.exe", "Gmail"), Tone::kCasual);
  // The decoder context keeps no title.
  commands::Context context;
  context.set_application_exe_name("chrome.exe");
  context.set_foreground_window_title("Gmail");
  const ContinuationContext cc = ContinuationDecoder::ContextOf(context);
  EXPECT_EQ(cc.tone, Tone::kPolite);
  EXPECT_EQ(cc.app, "chrome.exe");
}

TEST_F(ContinuationDecoderTest, PoliteApplicationRaisesPoliteClosings) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  ContinuationContext polite;
  polite.app = "slack.exe";
  polite.tone = Tone::kPolite;
  const auto words = decoder.Suggest("明日の会議の件", 1'800'000'000, polite);
  EXPECT_TRUE(Has(words, "よろしくお願いいたします"));
  EXPECT_LE(words.size(), ContinuationDecoder::kMaxResults);
  size_t tone_words = 0;
  for (const auto& [w, s] : words) {
    for (const auto& [t, ts] : AppTone::Words(Tone::kPolite, false)) {
      if (w == t) ++tone_words;
    }
  }
  EXPECT_LE(tone_words, ContinuationDecoder::kMaxToneResults);
  // After a full stop the closing phrase is even more natural.
  const auto closed =
      decoder.Suggest("資料を送付しました。", 1'800'000'000, polite);
  EXPECT_TRUE(Has(closed, "よろしくお願いいたします"));
}

TEST_F(ContinuationDecoderTest, CasualAndDefaultApplicationsDoNotGetThem) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  ContinuationContext casual;
  casual.app = "line.exe";
  casual.tone = Tone::kCasual;
  const auto words = decoder.Suggest("明日の会議の件", 1'800'000'000, casual);
  EXPECT_FALSE(Has(words, "よろしくお願いいたします"));
  EXPECT_FALSE(Has(words, "いただけますか"));
  EXPECT_TRUE(Has(words, "だよ") || Has(words, "じゃん") || Has(words, "w"));
  const auto plain = decoder.Suggest("明日の会議の件", 1'800'000'000);
  EXPECT_FALSE(Has(plain, "よろしくお願いいたします"));
  EXPECT_FALSE(Has(plain, "だよ"));
  ContinuationContext instruction;
  instruction.tone = Tone::kInstruction;
  const auto asks =
      decoder.Suggest("明日の会議の件", 1'800'000'000, instruction);
  EXPECT_TRUE(Has(asks, "教えて") || Has(asks, "してください") ||
              Has(asks, "まとめて"));
  EXPECT_FALSE(Has(asks, "よろしくお願いいたします"));
}

TEST_F(ContinuationDecoderTest, ToneWordsAreNotOfferedTwiceInARow) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  ContinuationContext polite;
  polite.tone = Tone::kPolite;
  const auto words = decoder.Suggest(
      "明日の会議の件、よろしくお願いいたします", 1'800'000'000, polite);
  EXPECT_FALSE(Has(words, "よろしくお願いいたします"));
}

TEST_F(ContinuationDecoderTest, DecodeUsesTheApplicationOfTheRequest) {
  composer::Composer composer;
  const ContinuationDecoder decoder;
  const std::vector<Result> in_slack =
      decoder.Decode(RequestIn("slack.exe", "", "明日の会議の件", "", composer));
  EXPECT_TRUE(HasValue(in_slack, "よろしくお願いいたします"));
  const std::vector<Result> in_line =
      decoder.Decode(RequestIn("LINE.exe", "", "明日の会議の件", "", composer));
  EXPECT_FALSE(HasValue(in_line, "よろしくお願いいたします"));
  const std::vector<Result> nowhere =
      decoder.Decode(RequestIn("", "", "明日の会議の件", "", composer));
  EXPECT_FALSE(HasValue(nowhere, "よろしくお願いいたします"));
}

TEST_F(ContinuationDecoderTest, UserFileOverridesTheBuiltInTone) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  EXPECT_EQ(AppTone::UserSize(), 0);
  const size_t n = AppTone::SetUserData(
      "# my settings\n"
      "app\tslack.exe\tcasual\n"
      "app\tnotepad.exe\tていねい\n"
      "title\tcybozu\tpolite\n"
      "word\tcasual\tそれな\t99\n"
      "app\tbroken.exe\tnot-a-tone\n"
      "word\tpolite\tonly\n");
  EXPECT_EQ(n, 4);
  EXPECT_EQ(AppTone::UserSize(), 4);
  EXPECT_EQ(AppTone::Resolve("slack.exe", ""), Tone::kCasual);
  EXPECT_EQ(AppTone::Resolve("Notepad.exe", ""), Tone::kPolite);
  EXPECT_EQ(AppTone::Resolve("chrome.exe", "Cybozu Office"), Tone::kPolite);
  EXPECT_EQ(AppTone::Resolve("broken.exe", ""), Tone::kDefault);
  // Other rows are untouched.
  EXPECT_EQ(AppTone::Resolve("winword.exe", ""), Tone::kPolite);
  // Slack now behaves like a casual application, and the added word shows up.
  composer::Composer composer;
  const std::vector<Result> in_slack =
      decoder.Decode(RequestIn("slack.exe", "", "明日の会議の件", "", composer));
  EXPECT_FALSE(HasValue(in_slack, "よろしくお願いいたします"));
  EXPECT_TRUE(HasValue(in_slack, "それな"));
  AppTone::ClearUserData();
  EXPECT_EQ(AppTone::Resolve("slack.exe", ""), Tone::kPolite);
}

TEST_F(ContinuationDecoderTest, SameApplicationTopicIsStrongerThanAnother) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  const int64_t now = 1'800'000'000;
  memory.Record("サッカー", now, "slack.exe");
  ContinuationContext same;
  same.app = "slack.exe";
  ContinuationContext other;
  other.app = "line.exe";
  const auto in_same = decoder.Suggest("きのうは", now, same);
  const auto in_other = decoder.Suggest("きのうは", now, other);
  ASSERT_FALSE(in_same.empty());
  // 0.6 of the weight: weaker, so it needs more evidence to be shown.
  double best_same = in_same.front().second;
  double best_other = in_other.empty() ? 0.0 : in_other.front().second;
  EXPECT_GT(best_same, best_other);
  const auto boost_same = decoder.TopicBoostWeights(now, "slack.exe");
  const auto boost_other = decoder.TopicBoostWeights(now, "line.exe");
  EXPECT_DOUBLE_EQ(boost_same.at("サッカー"), 1.0);
  EXPECT_NEAR(boost_other.at("サッカー"), 0.6, 1e-9);
}

TEST_F(ContinuationDecoderTest, RecordCommitRemembersTheApplication) {
  composer::Composer composer;
  const ContinuationDecoder decoder;
  const ConversionRequest request =
      RequestIn("Slack.EXE", "secret title", "", "", composer);
  decoder.RecordCommit(request, {Committed("サッカー")});
  const int64_t now = ContinuationDecoder::NowSeconds();
  EXPECT_DOUBLE_EQ(TopicMemory::Global().Weight("サッカー", now, "slack.exe"),
                   1.0);
  EXPECT_NEAR(TopicMemory::Global().Weight("サッカー", now, "line.exe"), 0.6,
              1e-9);
}

TEST_F(ContinuationDecoderTest, SurroundingTextIsUsedAsContext) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  const int64_t now = 1'800'000'000;
  // No known word right before the cursor, but the sentence so far is about
  // soccer: related words are offered even though nothing was committed.
  const auto with_context =
      decoder.Suggest("サッカーの試合でゴールを決めた、そのあと", now);
  EXPECT_FALSE(with_context.empty());
  EXPECT_TRUE(decoder.Suggest("そのあと", now).empty());
  // A word that follows the cursor is not offered again.
  ContinuationContext context;
  context.following_text = "アルバムを聴いた";
  const auto before = decoder.Suggest("小沢健二の", now);
  ASSERT_TRUE(Has(before, "アルバム"));
  const auto after = decoder.Suggest("小沢健二の", now, context);
  EXPECT_FALSE(Has(after, "アルバム"));
}

TEST_F(ContinuationDecoderTest, PrecedingTextWinsOverTheLastCommit) {
  composer::Composer composer;
  // The cursor was moved into another sentence: the application's text wins.
  const ConversionRequest moved =
      RequestIn("", "", "東京の", "小沢健二の", composer);
  EXPECT_EQ(ContinuationDecoder::PrecedingTextOf(moved), "小沢健二の");
  const std::vector<Result> results = ContinuationDecoder().Decode(moved);
  EXPECT_TRUE(HasValue(results, "アルバム") || HasValue(results, "音楽活動") ||
              HasValue(results, "シングル"));
  // Applications without surrounding text keep the old behavior.
  const ConversionRequest plain =
      RequestIn("", "", "小沢健二の", "", composer);
  EXPECT_EQ(ContinuationDecoder::PrecedingTextOf(plain), "小沢健二の");
}

TEST_F(ContinuationDecoderTest, SurroundingTextRaisesTypingBoost) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  const int64_t now = 1'800'000'000;
  EXPECT_TRUE(decoder.TopicBoostWeights(now, "", "").empty());
  const auto boost = decoder.TopicBoostWeights(now, "", "サッカーの試合で");
  EXPECT_NEAR(boost.at("サッカー"), 1.0, 1e-9);
  EXPECT_GT(boost.count("ボール") + boost.count("ゴール"), 0);
}

TEST_F(ContinuationDecoderTest, NoCandidatesInEmailUrlNumberFields) {
  composer::Composer composer;
  const ContinuationDecoder decoder;
  commands::Context context;
  context.set_non_prose_input_field(true);
  context.set_application_exe_name("slack.exe");
  Result history;
  history.key = history.value = "小沢健二の";
  const ConversionRequest email = ConversionRequestBuilder()
                                      .SetComposer(composer)
                                      .SetContext(context)
                                      .SetHistoryResult(history)
                                      .Build();
  EXPECT_TRUE(ContinuationDecoder::IsSuppressedField(email));
  EXPECT_TRUE(decoder.Decode(email).empty());
  EXPECT_TRUE(decoder.TopicBoostWeights(email, 1'800'000'000).empty());
  decoder.RecordCommit(email, {Committed("サッカー")});
  EXPECT_EQ(TopicMemory::Global().size(), 0);

  composer::Composer number_composer;
  number_composer.SetInputFieldType(commands::Context::NUMBER);
  const ConversionRequest number = ConversionRequestBuilder()
                                       .SetComposer(number_composer)
                                       .SetHistoryResult(history)
                                       .Build();
  EXPECT_TRUE(decoder.Decode(number).empty());
  composer::Composer tel_composer;
  tel_composer.SetInputFieldType(commands::Context::TEL);
  const ConversionRequest tel = ConversionRequestBuilder()
                                    .SetComposer(tel_composer)
                                    .SetHistoryResult(history)
                                    .Build();
  EXPECT_TRUE(decoder.Decode(tel).empty());
}

TEST_F(ContinuationDecoderTest, PrivateInputIsNotRecorded) {
  composer::Composer composer;
  commands::Context context;
  context.set_is_private_input(true);
  const ConversionRequest request = ConversionRequestBuilder()
                                        .SetComposer(composer)
                                        .SetContext(context)
                                        .Build();
  ContinuationDecoder().RecordCommit(request, {Committed("サッカー")});
  EXPECT_EQ(TopicMemory::Global().size(), 0);
}

}  // namespace
}  // namespace mozc::prediction
