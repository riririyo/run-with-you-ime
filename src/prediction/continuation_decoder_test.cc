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
#include "base/file_util.h"
#include "base/system_util.h"
#include "composer/composer.h"
#include "converter/attribute.h"
#include "data_manager/testing/mock_data_manager.h"
#include "engine/modules.h"
#include "prediction/app_tone.h"
#include "prediction/continuation_data.h"
#include "prediction/continuation_test_rows.h"
#include "prediction/continuation_user.h"
#include "prediction/personal_memory.h"
#include "prediction/result.h"
#include "prediction/topic_memory.h"
#include "prediction/zero_query_decoder.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "testing/gmock.h"
#include "testing/mozctest.h"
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

class ContinuationDecoderTest : public ::mozc::testing::TestWithTempUserProfile {
 protected:
  void SetUp() override {
    SetBuiltInRowsForTest(kContinuationTestRows);
    clock_ = std::make_unique<ClockMock>(
        absl::FromUnixSeconds(1'800'000'000));
    Clock::SetClockForUnitTest(clock_.get());
    TopicMemory::Global().Clear();
    ContinuationUser::ClearAll();
    ContinuationUser::SetPersistenceEnabled(true);
  }
  void TearDown() override {
    SetBuiltInRowsForTest("");
    Clock::SetClockForUnitTest(nullptr);
    ClearPersonalData();
    AppTone::ClearUserData();
    TopicMemory::Global().Clear();
    ContinuationUser::ClearAll();
  }
  std::unique_ptr<ClockMock> clock_;
};

TEST_F(ContinuationDecoderTest, DataIsLoaded) {
  EXPECT_GT(AssocSize(), 3000);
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

TEST_F(ContinuationDecoderTest, OffsetSkipsTheBestWordsForScrolling) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  const int64_t now = 1'800'000'000;
  ContinuationContext all;
  all.max_results = 6;
  const auto six = decoder.Suggest("小沢健二", now, all);
  ASSERT_GE(six.size(), 4u);
  ContinuationContext first;
  first.max_results = 3;
  const auto page1 = decoder.Suggest("小沢健二", now, first);
  ContinuationContext second = first;
  second.offset = 3;
  const auto page2 = decoder.Suggest("小沢健二", now, second);
  ASSERT_EQ(page1.size(), 3u);
  for (size_t i = 0; i < page1.size(); ++i) {
    EXPECT_EQ(page1[i].first, six[i].first);
  }
  ASSERT_FALSE(page2.empty());
  for (size_t i = 0; i < page2.size(); ++i) {
    EXPECT_EQ(page2[i].first, six[3 + i].first);
  }
  for (const auto& entry : page2) {
    EXPECT_FALSE(Has(page1, entry.first));
  }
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

// A live-conversion commit does not reach Finish(); the session records it.
TEST_F(ContinuationDecoderTest, RecordDirectCommitRemembersAndSkipsPassword) {
  {
    TopicMemory memory;
    const ContinuationDecoder decoder(&memory);
    composer::Composer composer;
    const ConversionRequest request =
        ConversionRequestBuilder().SetComposer(composer).Build();
    decoder.RecordDirectCommit(request, "大谷翔平の");
    EXPECT_GT(memory.Weight("大谷翔平", ContinuationDecoder::NowSeconds()),
              0.0);
  }
  {
    TopicMemory memory;
    const ContinuationDecoder decoder(&memory);
    composer::Composer composer;
    composer.SetInputFieldType(commands::Context::PASSWORD);
    const ConversionRequest request =
        ConversionRequestBuilder().SetComposer(composer).Build();
    decoder.RecordDirectCommit(request, "秘密の合言葉");
    EXPECT_EQ(memory.size(), 0);
  }
}

// When RecordCommit already saw the text (a path that commits through the
// converter and then directly), the second record is skipped.
TEST_F(ContinuationDecoderTest, RecordDirectCommitSkipsJustRecordedText) {
  TopicMemory first;
  composer::Composer composer;
  const ConversionRequest request =
      ConversionRequestBuilder().SetComposer(composer).Build();
  ContinuationDecoder(&first).RecordCommit(request, {Committed("札幌ドーム")});
  TopicMemory second;
  ContinuationDecoder(&second).RecordDirectCommit(request, "札幌ドーム");
  EXPECT_EQ(second.size(), 0);
  ContinuationDecoder(&second).RecordDirectCommit(request, "函館山");
  EXPECT_GT(second.size(), 0);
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

TEST_F(ContinuationDecoderTest, BrowserTitleKeywordsOfSocialAndWorkSites) {
  const auto tone = [](const char* title) {
    return AppTone::Resolve("chrome.exe", title);
  };
  // Social / video sites: casual. "/ X" and "- YouTube" style endings.
  EXPECT_EQ(tone("ホーム / X - Google Chrome"), Tone::kCasual);
  EXPECT_EQ(tone("Home / X"), Tone::kCasual);
  EXPECT_EQ(tone("猫の動画 - YouTube - Google Chrome"), Tone::kCasual);
  EXPECT_EQ(tone("Instagram"), Tone::kCasual);
  EXPECT_EQ(tone("スレッズ"), Tone::kCasual);
  EXPECT_EQ(tone("Threads • ホーム"), Tone::kCasual);
  EXPECT_EQ(tone("TikTok - Make Your Day"), Tone::kCasual);
  EXPECT_EQ(tone("Discord | #general"), Tone::kCasual);
  EXPECT_EQ(tone("Facebook"), Tone::kCasual);
  // Work tools: polite.
  EXPECT_EQ(tone("議事録 - Google ドキュメント"), Tone::kPolite);
  EXPECT_EQ(tone("Untitled document - Google Docs"), Tone::kPolite);
  EXPECT_EQ(tone("週報 | Notion"), Tone::kPolite);
  EXPECT_EQ(tone("Backlog - Project"), Tone::kPolite);
  EXPECT_EQ(tone("Chatwork"), Tone::kPolite);
  EXPECT_EQ(tone("Slack | general | Acme"), Tone::kPolite);
  // Chat with an AI: instruction.
  EXPECT_EQ(tone("Claude"), Tone::kInstruction);
  EXPECT_EQ(tone("ChatGPT"), Tone::kInstruction);
  EXPECT_EQ(tone("Gemini"), Tone::kInstruction);
  EXPECT_EQ(tone("Microsoft Copilot"), Tone::kInstruction);
  // A lone "x" in a title (not "/ X") and look-alike words stay default.
  EXPECT_EQ(tone("Matrix x86 manual"), Tone::kDefault);
  EXPECT_EQ(tone("Online shop"), Tone::kDefault);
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


// ---- confidence, suppression, learning (second round) ----

std::vector<std::pair<std::string, double>> All(
    const ContinuationDecoder& decoder, const std::string& history,
    ContinuationContext context = ContinuationContext()) {
  context.max_results = 50;
  return decoder.Suggest(history, 1'800'000'000, context);
}

size_t IndexOf(const std::vector<std::pair<std::string, double>>& v,
               const std::string& word) {
  for (size_t i = 0; i < v.size(); ++i) {
    if (v[i].first == word) return i;
  }
  return v.size();
}

ConversionRequest RequestWith(const std::string& exe,
                              const std::string& history_value,
                              const config::Config& config,
                              const composer::Composer& composer) {
  commands::Context context;
  if (!exe.empty()) context.set_application_exe_name(exe);
  Result history;
  history.key = history_value;
  history.value = history_value;
  return ConversionRequestBuilder()
      .SetComposer(composer)
      .SetContext(context)
      .SetConfig(config)
      .SetHistoryResult(history)
      .Build();
}

TEST_F(ContinuationDecoderTest, LowConfidenceCandidatesAreNotShown) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  const auto words = decoder.Suggest("小沢健二の", 1'800'000'000);
  ASSERT_FALSE(words.empty());
  for (const auto& [w, score] : words) {
    EXPECT_GE(score, ContinuationDecoder::kMinScore) << w;
  }
  // Nothing is shown when the bar is above every score.
  ContinuationContext strict;
  strict.min_score = 5.0;
  EXPECT_TRUE(decoder.Suggest("小沢健二の", 1'800'000'000, strict).empty());
  // Weak words of the table (below the bar) are not in the long list either.
  for (const auto& [w, score] : All(decoder, "小沢健二の")) {
    EXPECT_GE(score, ContinuationDecoder::kMinScore) << w;
  }
}

TEST_F(ContinuationDecoderTest, ShortWordsAreNotOfferedAlone) {
  EXPECT_TRUE(ContinuationDecoder::IsTooShort("の"));
  EXPECT_TRUE(ContinuationDecoder::IsTooShort("が"));
  EXPECT_TRUE(ContinuationDecoder::IsTooShort("あ"));
  EXPECT_TRUE(ContinuationDecoder::IsTooShort("バス"));
  EXPECT_TRUE(ContinuationDecoder::IsTooShort("から"));
  EXPECT_TRUE(ContinuationDecoder::IsTooShort("について"));
  EXPECT_FALSE(ContinuationDecoder::IsTooShort("の音楽"));
  EXPECT_FALSE(ContinuationDecoder::IsTooShort("出演"));
  EXPECT_FALSE(ContinuationDecoder::IsTooShort("アルバム"));

  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  SetPersonalData(
      "assoc\t小沢健二\tの\t99\n"
      "assoc\t小沢健二\tあ\t99\n"
      "assoc\t小沢健二\tバス\t99\n"
      "assoc\t小沢健二\tについて\t99\n"
      "assoc\t小沢健二\tの音楽\t99\n");
  const auto words = All(decoder, "小沢健二の");
  EXPECT_FALSE(Has(words, "の"));
  EXPECT_FALSE(Has(words, "あ"));
  EXPECT_FALSE(Has(words, "バス"));
  EXPECT_FALSE(Has(words, "について"));
  EXPECT_TRUE(Has(words, "の音楽"));
}

TEST_F(ContinuationDecoderTest, AtMostThreeCandidatesAndOneToneWord) {
  EXPECT_EQ(ContinuationDecoder::kMaxResults, 3);
  EXPECT_EQ(ContinuationDecoder::kMaxToneResults, 1);
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  EXPECT_LE(decoder.Suggest("小沢健二の", 1'800'000'000).size(), 3);
  ContinuationContext polite;
  polite.tone = Tone::kPolite;
  const auto words = decoder.Suggest("小沢健二の", 1'800'000'000, polite);
  EXPECT_LE(words.size(), 3);
  size_t tone_words = 0;
  for (const auto& [w, s] : words) {
    for (const auto& [t, ts] : AppTone::Words(Tone::kPolite, false)) {
      if (w == t) ++tone_words;
    }
  }
  EXPECT_LE(tone_words, 1);
  // Most confident first.
  for (size_t i = 1; i < words.size(); ++i) {
    EXPECT_GE(words[i - 1].second, words[i].second);
  }
}

TEST_F(ContinuationDecoderTest, SuppressedWordsAreNeverOffered) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  const auto before = decoder.Suggest("小沢健二の", 1'800'000'000);
  ASSERT_FALSE(before.empty());
  const std::string top = before.front().first;
  EXPECT_EQ(ContinuationUser::SetSuppressData("# my list\n" + top + "\n"), 1);
  EXPECT_TRUE(ContinuationUser::IsSuppressed(top));
  const auto after = All(decoder, "小沢健二の");
  EXPECT_FALSE(Has(after, top));
  EXPECT_FALSE(after.empty());  // the others are still there
  // Also in other contexts, and as a topic word.
  memory.Record("小沢健二", 1'800'000'000);
  EXPECT_FALSE(Has(All(decoder, "きのうは"), top));
}

TEST_F(ContinuationDecoderTest, DeleteOperationSuppressesAShownCandidate) {
  composer::Composer composer;
  const ContinuationDecoder decoder;
  const config::Config config;
  const ConversionRequest request =
      RequestWith("", "小沢健二の", config, composer);
  std::vector<Result> shown = decoder.Decode(request);
  ASSERT_FALSE(shown.empty());
  const std::string top = shown.front().value;
  // The candidate can be deleted like a history candidate.
  EXPECT_TRUE(shown.front().attributes &
              converter::Attribute::USER_SEGMENT_HISTORY_REWRITER);
  // A word that was never offered is not touched.
  EXPECT_FALSE(ContinuationUser::SuppressIfShown("一度も出していない語"));
  EXPECT_EQ(ContinuationUser::SuppressSize(), 0);
  EXPECT_TRUE(ContinuationUser::SuppressIfShown(top));
  EXPECT_TRUE(ContinuationUser::IsSuppressed(top));
  EXPECT_FALSE(HasValue(decoder.Decode(request), top));
  // It was saved in the user profile, in a form a person can read.
  const std::string path = FileUtil::JoinPath(
      SystemUtil::GetUserProfileDirectory(), "continuation_suppress.tsv");
  const auto saved = FileUtil::GetContents(path);
  ASSERT_TRUE(saved.ok());
  EXPECT_NE(saved->find(top), std::string::npos);
  // After a restart (memory gone) it is read back.
  ContinuationUser::ClearAll();
  EXPECT_FALSE(ContinuationUser::IsSuppressed(top));
  ContinuationUser::MaybeLoad();
  EXPECT_TRUE(ContinuationUser::IsSuppressed(top));
}

TEST_F(ContinuationDecoderTest, ApplicationCanBeTurnedOff) {
  EXPECT_EQ(AppTone::SetUserData("# off\noff\tNotepad.exe\napp\tslack.exe\tcasual\n"),
            2);
  EXPECT_TRUE(AppTone::IsOff("notepad.exe"));
  EXPECT_TRUE(AppTone::IsOff("C:\\Windows\\System32\\NOTEPAD.EXE"));
  EXPECT_FALSE(AppTone::IsOff("slack.exe"));
  EXPECT_FALSE(AppTone::IsOff(""));
  composer::Composer composer;
  const ContinuationDecoder decoder;
  const config::Config config;
  EXPECT_TRUE(decoder
                  .Decode(RequestWith("notepad.exe", "小沢健二の", config,
                                      composer))
                  .empty());
  EXPECT_FALSE(decoder
                   .Decode(RequestWith("wordpad.exe", "小沢健二の", config,
                                       composer))
                   .empty());
  // Nothing is remembered there either, and no topic boost.
  decoder.RecordCommit(RequestWith("notepad.exe", "", config, composer),
                       {Committed("サッカー")});
  EXPECT_EQ(TopicMemory::Global().size(), 0);
  EXPECT_TRUE(decoder
                  .TopicBoostWeights(
                      RequestWith("notepad.exe", "", config, composer),
                      1'800'000'000)
                  .empty());
  ContinuationContext in_notepad;
  in_notepad.app = "notepad.exe";
  EXPECT_TRUE(decoder.Suggest("小沢健二の", 1'800'000'000, in_notepad).empty());
  // Removing the row turns it back on.
  AppTone::ClearUserData();
  EXPECT_FALSE(decoder
                   .Decode(RequestWith("notepad.exe", "小沢健二の", config,
                                       composer))
                   .empty());
}

TEST_F(ContinuationDecoderTest, ChoosingACandidateRaisesItsWeight) {
  composer::Composer composer;
  const ContinuationDecoder decoder;
  const config::Config config;
  const ConversionRequest request =
      RequestWith("", "小沢健二の", config, composer);
  const std::vector<Result> shown = decoder.Decode(request);
  ASSERT_GE(shown.size(), 2);
  const std::string chosen = shown[1].value;
  const std::string other = shown[0].value;
  const double before = [&] {
    for (const auto& [w, s] : All(decoder, "小沢健二の")) {
      if (w == chosen) return s;
    }
    return 0.0;
  }();
  EXPECT_EQ(ContinuationUser::LearnedWeight("小沢健二", chosen), 0);
  decoder.RecordCommit(request, {Committed(chosen)});
  EXPECT_EQ(ContinuationUser::LearnedWeight("小沢健二", chosen),
            ContinuationUser::kChosenGain);
  EXPECT_TRUE(ContinuationUser::IsChosenWord(chosen));
  // The other candidate was shown and not chosen: only counted once.
  EXPECT_EQ(ContinuationUser::LearnedWeight("小沢健二", other), 0);
  double after = 0.0;
  for (const auto& [w, s] : All(decoder, "小沢健二の")) {
    if (w == chosen) after = s;
  }
  EXPECT_GT(after, before);
  // A later commit that does not follow a display changes nothing.
  decoder.RecordCommit(request, {Committed("別の文")});
  EXPECT_EQ(ContinuationUser::LearnedWeight("小沢健二", chosen),
            ContinuationUser::kChosenGain);
}

TEST_F(ContinuationDecoderTest, CandidatesIgnoredAgainAndAgainGoAway) {
  composer::Composer composer;
  const ContinuationDecoder decoder;
  const config::Config config;
  const ConversionRequest request =
      RequestWith("", "小沢健二の", config, composer);
  const std::vector<Result> first = decoder.Decode(request);
  ASSERT_EQ(first.size(), 3);
  const std::string top = first[0].value;
  for (int i = 1; i <= 2; ++i) {
    ASSERT_TRUE(HasValue(decoder.Decode(request), top));
    decoder.RecordCommit(request, {Committed("まったく別のこと")});
    // Two ignored displays are not yet a verdict.
    EXPECT_EQ(ContinuationUser::LearnedWeight("小沢健二", top), 0) << i;
  }
  // Third time in a row: the weight goes down, but it is still offered.
  ASSERT_TRUE(HasValue(decoder.Decode(request), top));
  decoder.RecordCommit(request, {Committed("まったく別のこと")});
  EXPECT_EQ(ContinuationUser::LearnedWeight("小沢健二", top), -1);
  // Fourth time: it is at the "hide" line and is not offered any more.
  const std::vector<Result> fourth = decoder.Decode(request);
  if (HasValue(fourth, top)) {
    decoder.RecordCommit(request, {Committed("まったく別のこと")});
  }
  EXPECT_LE(ContinuationUser::LearnedWeight("小沢健二", top),
            ContinuationUser::kHideWeight);
  EXPECT_FALSE(HasValue(decoder.Decode(request), top));
  // It is still offered after a different word (the context is separate).
  EXPECT_FALSE(All(decoder, "東京の").empty());
  EXPECT_EQ(ContinuationUser::LearnedWeight("東京", top), 0);
}

TEST_F(ContinuationDecoderTest, ChoosingInTheMiddleOfAStreakResetsIt) {
  composer::Composer composer;
  const ContinuationDecoder decoder;
  const config::Config config;
  const ConversionRequest request =
      RequestWith("", "小沢健二の", config, composer);
  const std::string top = decoder.Decode(request)[0].value;
  for (int i = 0; i < 2; ++i) {
    decoder.Decode(request);
    decoder.RecordCommit(request, {Committed("まったく別のこと")});
  }
  decoder.Decode(request);
  decoder.RecordCommit(request, {Committed(top)});
  for (int i = 0; i < 2; ++i) {
    decoder.Decode(request);
    decoder.RecordCommit(request, {Committed("まったく別のこと")});
  }
  // 2 + 2 ignored displays with a choice in between: still positive.
  EXPECT_EQ(ContinuationUser::LearnedWeight("小沢健二", top),
            ContinuationUser::kChosenGain);
}

TEST_F(ContinuationDecoderTest, OwnWordsComeBeforeCommonWords) {
  TopicMemory memory;
  const ContinuationDecoder decoder(&memory);
  const auto common = All(decoder, "小沢健二の");
  ASSERT_TRUE(Has(common, "ツアー"));
  EXPECT_FALSE(Has(common, "自作の語"));
  // Table score 20 is lower than ツアー (23) ...
  SetPersonalData("assoc\t小沢健二\t自作の語\t20\n");
  EXPECT_TRUE(IsPersonalWord("自作の語"));
  EXPECT_FALSE(IsPersonalWord("ツアー"));
  const auto mixed = All(decoder, "小沢健二の");
  ASSERT_TRUE(Has(mixed, "自作の語"));
  ASSERT_TRUE(Has(mixed, "ツアー"));
  // ... but it is the user's own word, so it ranks higher.
  EXPECT_LT(IndexOf(mixed, "自作の語"), IndexOf(mixed, "ツアー"));
}

TEST_F(ContinuationDecoderTest, JustCopiedTextIsOfferedAFewTimes) {
  CopyHistory::SetPersistenceEnabled(false);
  CopyHistory::Global().Clear();
  CopyHistory::Global().SetCapacity(20);
  ContinuationDecoder::ResetCopiedTextCounter();
  CopyHistory::Global().Add("https://example.com/doc", 1000);
  // Fresh (within a minute): offered, at most 3 times.
  EXPECT_EQ(ContinuationDecoder::CopiedTextSuggestion("会議の", 1010, {}),
            "https://example.com/doc");
  EXPECT_EQ(ContinuationDecoder::CopiedTextSuggestion("会議の", 1011, {}),
            "https://example.com/doc");
  EXPECT_EQ(ContinuationDecoder::CopiedTextSuggestion("会議の", 1012, {}),
            "https://example.com/doc");
  EXPECT_EQ(ContinuationDecoder::CopiedTextSuggestion("会議の", 1013, {}), "");
  // Not when the text is already before the cursor.
  ContinuationDecoder::ResetCopiedTextCounter();
  EXPECT_EQ(ContinuationDecoder::CopiedTextSuggestion(
                "see https://example.com/doc ", 1010, {}),
            "");
  // Older than a minute: only with a matching topic; after ten minutes never.
  EXPECT_EQ(ContinuationDecoder::CopiedTextSuggestion("会議の", 1300, {}), "");
  EXPECT_EQ(ContinuationDecoder::CopiedTextSuggestion("会議の", 1300,
                                                      {"example"}),
            "https://example.com/doc");
  EXPECT_EQ(ContinuationDecoder::CopiedTextSuggestion("会議の", 1700,
                                                      {"example"}),
            "");
  // Long or multi-line texts are not offered.
  CopyHistory::Global().Clear();
  ContinuationDecoder::ResetCopiedTextCounter();
  CopyHistory::Global().Add(std::string(80, 'a'), 2000);
  EXPECT_EQ(ContinuationDecoder::CopiedTextSuggestion("x", 2001, {}), "");
  CopyHistory::Global().Add("a\nb", 2002);
  EXPECT_EQ(ContinuationDecoder::CopiedTextSuggestion("x", 2003, {}), "");
  CopyHistory::Global().Clear();
}

TEST_F(ContinuationDecoderTest, SwitchedOffGivesPlainBehavior) {
  composer::Composer composer;
  const ContinuationDecoder decoder;
  const config::Config on;
  config::Config off;
  off.set_run_with_you_continuation(false);
  EXPECT_TRUE(on.run_with_you_continuation());  // the default is on
  EXPECT_FALSE(decoder.Decode(RequestWith("", "小沢健二の", on, composer))
                   .empty());
  const ConversionRequest off_request =
      RequestWith("slack.exe", "小沢健二の", off, composer);
  EXPECT_TRUE(decoder.Decode(off_request).empty());
  // Nothing is recorded or boosted either.
  decoder.RecordCommit(off_request, {Committed("サッカー")});
  EXPECT_EQ(TopicMemory::Global().size(), 0);
  TopicMemory::Global().Record("サッカー", ContinuationDecoder::NowSeconds());
  EXPECT_TRUE(decoder.TopicBoostWeights(off_request, 1'800'000'000).empty());
  EXPECT_FALSE(decoder
                   .TopicBoostWeights(RequestWith("", "", on, composer),
                                      ContinuationDecoder::NowSeconds())
                   .empty());
  EXPECT_EQ(ContinuationUser::CommitCount(), 0);
}

TEST_F(ContinuationDecoderTest, LearnedDataIsReadableAndSurvivesRestart) {
  const size_t n = ContinuationUser::SetLearnedData(
      "# comment\n"
      "meta\tcommits\t42\n"
      "learn\t小沢健二\tアルバム\t-3\t4\t0\n"
      "learn\t\t旅行\t5\t0\t3\n"
      "learn\tbroken\n");
  EXPECT_EQ(n, 2);
  EXPECT_EQ(ContinuationUser::CommitCount(), 42);
  EXPECT_EQ(ContinuationUser::LearnedWeight("小沢健二", "アルバム"), -3);
  EXPECT_TRUE(ContinuationUser::IsHidden("小沢健二", "アルバム"));
  EXPECT_EQ(ContinuationUser::LearnedWeight("", "旅行"), 5);
  EXPECT_TRUE(ContinuationUser::IsChosenWord("旅行"));
  EXPECT_FALSE(ContinuationUser::IsChosenWord("アルバム"));
  const std::string saved = ContinuationUser::LearnedData();
  EXPECT_NE(saved.find("learn\t小沢健二\tアルバム\t-3\t4\t0"),
            std::string::npos);
  EXPECT_NE(saved.find("meta\tcommits\t42"), std::string::npos);
  ContinuationUser::ClearAll();
  EXPECT_EQ(ContinuationUser::SetLearnedData(saved), 2);
  EXPECT_EQ(ContinuationUser::LearnedWeight("小沢健二", "アルバム"), -3);
}

TEST_F(ContinuationDecoderTest, LearningIsSavedAndDeletingTheFileResetsIt) {
  composer::Composer composer;
  const ContinuationDecoder decoder;
  const config::Config config;
  const ConversionRequest request =
      RequestWith("", "小沢健二の", config, composer);
  const std::string chosen = decoder.Decode(request)[0].value;
  decoder.RecordCommit(request, {Committed(chosen)});
  ContinuationUser::FlushIfDue(ContinuationDecoder::NowSeconds(), true);
  const std::string path = FileUtil::JoinPath(
      SystemUtil::GetUserProfileDirectory(), "continuation_learned.tsv");
  const auto saved = FileUtil::GetContents(path);
  ASSERT_TRUE(saved.ok());
  EXPECT_NE(saved->find("learn\t小沢健二\t" + chosen + "\t2\t0\t1"),
            std::string::npos);
  // A new process reads it back.
  ContinuationUser::ClearAll();
  ContinuationUser::MaybeLoad();
  EXPECT_EQ(ContinuationUser::LearnedWeight("小沢健二", chosen), 2);
  EXPECT_EQ(ContinuationUser::CommitCount(), 1);
  // Deleting the file is the reset.
  ASSERT_TRUE(FileUtil::Unlink(path).ok());
  clock_->Advance(absl::Minutes(2));
  ContinuationUser::MaybeLoad();
  EXPECT_EQ(ContinuationUser::LearnedWeight("小沢健二", chosen), 0);
  EXPECT_EQ(ContinuationUser::CommitCount(), 0);
  EXPECT_FALSE(ContinuationUser::IsChosenWord(chosen));
}

TEST_F(ContinuationDecoderTest, NothingIsLearnedInIncognitoOrPrivateFields) {
  composer::Composer composer;
  const ContinuationDecoder decoder;
  const config::Config config;
  const ConversionRequest request =
      RequestWith("", "小沢健二の", config, composer);
  const std::string top = decoder.Decode(request)[0].value;
  {
    ConversionRequest::Options options;
    options.incognito_mode = true;
    const ConversionRequest incognito =
        ConversionRequestBuilder().SetOptions(options).Build();
    decoder.RecordCommit(incognito, {Committed(top)});
  }
  EXPECT_EQ(ContinuationUser::LearnedWeight("小沢健二", top), 0);
  EXPECT_EQ(ContinuationUser::CommitCount(), 0);
  // The pending display was dropped: a later commit does not count either.
  decoder.RecordCommit(request, {Committed("別の文")});
  EXPECT_EQ(ContinuationUser::LearnedWeight("小沢健二", top), 0);
  EXPECT_EQ(ContinuationUser::CommitCount(), 1);
}

}  // namespace
}  // namespace mozc::prediction

namespace mozc {
namespace prediction {
namespace {

// Vulgar words are never offered unasked (next-word list, gray text).
TEST(ContinuationVulgarTest, DetectsVulgarWordsOnly) {
  EXPECT_TRUE(ContinuationUser::IsVulgar("まんこ"));
  EXPECT_TRUE(ContinuationUser::IsVulgar("マンコ"));
  EXPECT_TRUE(ContinuationUser::IsVulgar("ちんこ"));
  EXPECT_TRUE(ContinuationUser::IsVulgar("うんち"));
  EXPECT_FALSE(ContinuationUser::IsVulgar("万光寺"));
  EXPECT_FALSE(ContinuationUser::IsVulgar("今日はいい天気"));
}

}  // namespace
}  // namespace prediction
}  // namespace mozc
