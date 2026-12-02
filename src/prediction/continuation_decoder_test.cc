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

}  // namespace
}  // namespace mozc::prediction
