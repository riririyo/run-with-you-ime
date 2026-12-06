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

#include <cstdint>
#include <string>
#include <vector>

#include "testing/gunit.h"

namespace mozc::prediction {
namespace {

constexpr int64_t kT0 = 1'800'000'000;

TEST(TopicMemoryTest, ExtractWords) {
  EXPECT_EQ(TopicMemory::ExtractWords("小沢健二の"),
            std::vector<std::string>({"小沢健二"}));
  // Hiragana only, single kanji and symbols are ignored.
  EXPECT_TRUE(TopicMemory::ExtractWords("きょうは、あめ。").empty());
  EXPECT_TRUE(TopicMemory::ExtractWords("私は").empty());
  EXPECT_EQ(TopicMemory::ExtractWords("今日はサッカーの試合"),
            std::vector<std::string>({"今日", "サッカー", "試合"}));
  EXPECT_EQ(TopicMemory::ExtractWords("Python3 と ABC"),
            std::vector<std::string>({"python3", "abc"}));
  EXPECT_EQ(TopicMemory::ExtractWords("スティービー・ワンダー"),
            std::vector<std::string>({"スティービー・ワンダー"}));
}

TEST(TopicMemoryTest, ExtractWordsToleratesBrokenUtf8) {
  std::string broken = "小沢\xE3\x81";  // truncated sequence at the end
  broken += "健二";
  const std::vector<std::string> words = TopicMemory::ExtractWords(broken);
  EXPECT_FALSE(words.empty());
}

TEST(TopicMemoryTest, HalvesAfterTenMinutesAndVanishesAfterThirty) {
  TopicMemory memory;
  memory.Record("小沢健二の", kT0);
  EXPECT_DOUBLE_EQ(memory.Weight("小沢健二", kT0), 1.0);
  EXPECT_NEAR(memory.Weight("小沢健二", kT0 + 10 * 60), 0.5, 1e-9);
  EXPECT_NEAR(memory.Weight("小沢健二", kT0 + 20 * 60), 0.25, 1e-9);
  EXPECT_GT(memory.Weight("小沢健二", kT0 + 30 * 60 - 1), 0.0);
  EXPECT_EQ(memory.Weight("小沢健二", kT0 + 30 * 60), 0.0);
  EXPECT_EQ(memory.Weight("小沢健二", kT0 + 31 * 60), 0.0);
  EXPECT_TRUE(memory.Topics(kT0 + 31 * 60, 10).empty());
}

TEST(TopicMemoryTest, RepeatedMentionsRefreshButAreCapped) {
  TopicMemory memory;
  memory.Record("音楽", kT0);
  memory.Record("音楽", kT0 + 60);
  memory.Record("音楽", kT0 + 120);
  EXPECT_LE(memory.Weight("音楽", kT0 + 120), 1.0);
  // Mentioning again just before expiry keeps it alive.
  memory.Record("音楽", kT0 + 29 * 60);
  EXPECT_GT(memory.Weight("音楽", kT0 + 40 * 60), 0.0);
  EXPECT_EQ(memory.size(), 1);
}

TEST(TopicMemoryTest, TopicsAreSortedStrongestFirst) {
  TopicMemory memory;
  memory.Record("映画", kT0);
  memory.Record("音楽", kT0 + 15 * 60);
  const auto topics = memory.Topics(kT0 + 15 * 60, 10);
  ASSERT_EQ(topics.size(), 2);
  EXPECT_EQ(topics[0].first, "音楽");
  EXPECT_EQ(topics[1].first, "映画");
  EXPECT_EQ(memory.Topics(kT0 + 15 * 60, 1).size(), 1);
}

TEST(TopicMemoryTest, SameApplicationCountsFullyOtherApplicationsLess) {
  TopicMemory memory;
  memory.Record("小沢健二の", kT0, "slack.exe");
  EXPECT_DOUBLE_EQ(memory.Weight("小沢健二", kT0, "slack.exe"), 1.0);
  EXPECT_NEAR(memory.Weight("小沢健二", kT0, "line.exe"), 0.6, 1e-9);
  // Unknown application on either side: no difference.
  EXPECT_DOUBLE_EQ(memory.Weight("小沢健二", kT0), 1.0);
  TopicMemory untagged;
  untagged.Record("小沢健二の", kT0);
  EXPECT_DOUBLE_EQ(untagged.Weight("小沢健二", kT0, "line.exe"), 1.0);
  // Topics() applies the same factors, and still halves after 10 minutes.
  const auto topics = memory.Topics(kT0 + 10 * 60, 10, "line.exe");
  ASSERT_EQ(topics.size(), 1);
  EXPECT_NEAR(topics[0].second, 0.3, 1e-9);
}

TEST(TopicMemoryTest, TheSameWordInTwoApplicationsKeepsTheBetterWeight) {
  TopicMemory memory;
  memory.Record("音楽", kT0, "slack.exe");
  memory.Record("音楽", kT0, "line.exe");
  EXPECT_DOUBLE_EQ(memory.Weight("音楽", kT0, "slack.exe"), 1.0);
  EXPECT_DOUBLE_EQ(memory.Weight("音楽", kT0, "line.exe"), 1.0);
  EXPECT_NEAR(memory.Weight("音楽", kT0, "discord.exe"), 0.6, 1e-9);
  const auto topics = memory.Topics(kT0, 10, "slack.exe");
  ASSERT_EQ(topics.size(), 1);
  EXPECT_DOUBLE_EQ(topics[0].second, 1.0);
  // Still gone after 30 minutes in every application.
  EXPECT_EQ(memory.Weight("音楽", kT0 + 30 * 60, "slack.exe"), 0.0);
  EXPECT_TRUE(memory.Topics(kT0 + 30 * 60, 10, "line.exe").empty());
}

TEST(TopicMemoryTest, ClearAndSizeLimit) {
  TopicMemory memory;
  for (int i = 0; i < 400; ++i) {
    memory.Record("word" + std::to_string(i), kT0 + i);
  }
  EXPECT_LE(memory.size(), TopicMemory::kMaxWords);
  memory.Clear();
  EXPECT_EQ(memory.size(), 0);
}

}  // namespace
TEST(TopicMemoryTest, KanjiEvidenceAndBonus) {
  const auto evidence = TopicMemory::KanjiEvidence(
      {{"文章", 1.0}, {"文字", 0.5}, {"的", 1.0}, {"会議", 0.2}});
  EXPECT_EQ(TopicMemory::KanjiBonus("文量", evidence),
            TopicMemory::kMaxKanjiBonus);
  EXPECT_EQ(TopicMemory::KanjiBonus("分量", evidence), 0);
  EXPECT_EQ(TopicMemory::KanjiBonus("的", evidence), 0);   // too common
  EXPECT_EQ(TopicMemory::KanjiBonus("会", evidence), 0);   // too weak
  const auto single = TopicMemory::KanjiEvidence({{"文章", 1.0}});
  EXPECT_GT(TopicMemory::KanjiBonus("文量", single), 2316);  // beats 分量
  const auto old = TopicMemory::KanjiEvidence({{"文章", 0.4}});
  EXPECT_EQ(TopicMemory::KanjiBonus("文量", old), 0);
}

}  // namespace mozc::prediction
