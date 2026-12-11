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

#include "prediction/personal_text_import.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "prediction/topic_memory.h"
#include "testing/gmock.h"
#include "testing/gunit.h"

namespace mozc::prediction::personal_text_import {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

std::string Repeat(const std::string& s, int n) {
  std::string out;
  for (int i = 0; i < n; ++i) out += s;
  return out;
}

bool HasRow(const std::vector<PersonalRow>& rows, const std::string& kind,
            const std::string& key, const std::string& word) {
  return std::any_of(rows.begin(), rows.end(), [&](const PersonalRow& r) {
    return r.kind == kind && r.key == key && r.word == word;
  });
}

TEST(PersonalTextImportTest, SplitIntoTexts) {
  EXPECT_THAT(SplitIntoTexts("  一行目です\n\n\xE3\x80\x80二行目\r\n   \n三行目"),
              ElementsAre("一行目です", "二行目", "三行目"));
  EXPECT_THAT(SplitIntoTexts(""), IsEmpty());
  EXPECT_THAT(SplitIntoTexts("\n \n"), IsEmpty());
}

TEST(PersonalTextImportTest, SplitIntoPhrases) {
  EXPECT_THAT(
      SplitIntoPhrases("明日の会議は十時からです。資料は共有フォルダに"
                       "あります！よろしく"),
      ElementsAre("明日の会議は十時からです", "資料は共有フォルダにあります",
                  "よろしく"));
  // Commas, spaces and the ideographic space split too.
  EXPECT_THAT(SplitIntoPhrases("はい、わかりました 今から行きます"),
              ElementsAre("はい", "わかりました", "今から行きます"));
  // Duplicates are removed, the first order is kept.
  EXPECT_THAT(SplitIntoPhrases("了解です、了解です。また明日、了解です"),
              ElementsAre("了解です", "また明日"));
  // A period at the end is dropped (the user history refuses it).
  EXPECT_THAT(SplitIntoPhrases("了解."), ElementsAre("了解"));
}

TEST(PersonalTextImportTest, PhraseLength) {
  // One character is too short.
  EXPECT_THAT(SplitIntoPhrases("あ、ね"), IsEmpty());
  EXPECT_THAT(SplitIntoPhrases(Repeat("あ", 40)), ElementsAre(Repeat("あ", 40)));
  EXPECT_THAT(SplitIntoPhrases(Repeat("あ", 41)), IsEmpty());
}

TEST(PersonalTextImportTest, PhrasesDropUrlsAddressesAndCode) {
  EXPECT_THAT(SplitIntoPhrases("見てhttps://example.com/aです"), IsEmpty());
  EXPECT_THAT(SplitIntoPhrases("連絡はtest@example.comまで"), IsEmpty());
  EXPECT_THAT(SplitIntoPhrases("設定{値}を変更"), IsEmpty());
  EXPECT_THAT(SplitIntoPhrases("値<10の場合"), IsEmpty());
  EXPECT_THAT(SplitIntoPhrases("x=1;次へ"), IsEmpty());
  // Only the piece with the address goes; the rest of the line stays.
  EXPECT_THAT(SplitIntoPhrases("詳しくは https://example.com/page を見て"),
              ElementsAre("詳しくは", "を見て"));
  // No kana or kanji.
  EXPECT_THAT(SplitIntoPhrases("hello world"), IsEmpty());
}

TEST(PersonalTextImportTest, PhrasesDropPiecesStartingWithPunctuation) {
  EXPECT_THAT(SplitIntoPhrases("「資料」を送る"), IsEmpty());
  EXPECT_THAT(SplitIntoPhrases("…そうですね"), IsEmpty());
  EXPECT_THAT(SplitIntoPhrases("（笑）"), IsEmpty());
  EXPECT_THAT(SplitIntoPhrases("・買い物リスト"), IsEmpty());
  EXPECT_THAT(SplitIntoPhrases("Slackで送ります"),
              ElementsAre("Slackで送ります"));
}

TEST(PersonalTextImportTest, ContentWordsAreTopicMemoryWords) {
  for (const char* text :
       {"明日の会議でスティービー・ワンダーの話をした", "Slackで連絡します",
        "旅行の写真を共有フォルダに置きました"}) {
    EXPECT_EQ(ContentWords(text), TopicMemory::ExtractWords(text)) << text;
  }
}

TEST(PersonalTextImportTest, HistoryEntries) {
  const std::vector<std::string> texts = {
      "明日の会議の資料を送ります。", "会議室はスリーです", "Slackで連絡します"};
  bool truncated = true;
  EXPECT_THAT(HistoryEntries(texts, kMaxHistoryEntries, &truncated),
              ElementsAre("明日の会議の資料を送ります", "明日", "会議", "資料",
                          "会議室はスリーです", "会議室", "スリー",
                          "Slackで連絡します", "連絡"));
  EXPECT_FALSE(truncated);

  EXPECT_THAT(HistoryEntries(texts, 3, &truncated),
              ElementsAre("明日の会議の資料を送ります", "明日", "会議"));
  EXPECT_TRUE(truncated);
  // Exactly at the limit is not truncated.
  EXPECT_EQ(HistoryEntries(texts, 9, &truncated).size(), 9u);
  EXPECT_FALSE(truncated);
  EXPECT_EQ(HistoryEntries(texts, 3, nullptr).size(), 3u);
}

TEST(PersonalTextImportTest, BuildRowsNeedsMinCount) {
  const std::vector<std::string> texts = {"会議の資料を確認", "会議の資料を印刷",
                                          "旅行の写真"};
  const std::vector<PersonalRow> rows = BuildRows(texts, 2);
  ASSERT_EQ(rows.size(), 3u);
  EXPECT_EQ(rows[0].kind, "assoc");
  EXPECT_EQ(rows[0].key, "会議");
  EXPECT_EQ(rows[0].word, "資料");
  EXPECT_EQ(rows[0].score, 27);  // round(25 * ln 3)
  EXPECT_EQ(rows[1].kind, "assoc");
  EXPECT_EQ(rows[1].key, "資料");
  EXPECT_EQ(rows[1].word, "会議");
  EXPECT_EQ(rows[2].kind, "flow");
  EXPECT_EQ(rows[2].key, "会議");
  EXPECT_EQ(rows[2].word, "資料");
  EXPECT_EQ(rows[2].score, 27);

  const std::vector<PersonalRow> all = BuildRows(texts, 1);
  EXPECT_TRUE(HasRow(all, "flow", "資料", "確認"));
  EXPECT_TRUE(HasRow(all, "assoc", "旅行", "写真"));
  for (const PersonalRow& row : all) {
    if (row.kind == "flow" && row.key == "資料") {
      EXPECT_EQ(row.score, 17);  // round(25 * ln 2)
    }
  }
  EXPECT_THAT(BuildRows({}, 2), IsEmpty());
}

TEST(PersonalTextImportTest, BuildRowsFlowGap) {
  // Four hiragana between the words: still a flow.
  EXPECT_TRUE(HasRow(BuildRows({"会議のための資料", "会議のための資料"}, 2),
                     "flow", "会議", "資料"));
  // Five: only assoc.
  const std::vector<PersonalRow> rows =
      BuildRows({"会議についての資料", "会議についての資料"}, 2);
  EXPECT_TRUE(HasRow(rows, "assoc", "会議", "資料"));
  EXPECT_FALSE(HasRow(rows, "flow", "会議", "資料"));
}

TEST(PersonalTextImportTest, BuildRowsIgnoresUrlsAddressesAndIds) {
  const std::vector<std::string> texts = {
      "資料はhttps://Example.com/abcにあります、会議で",
      "資料はhttps://Example.com/abcにあります、会議で",
      "会議の連絡はtaro@example.jpへ", "会議の連絡はtaro@example.jpへ",
      "会議のパスワードはabc12345です", "会議のパスワードはabc12345です"};
  const std::vector<PersonalRow> rows = BuildRows(texts, 2);
  EXPECT_TRUE(HasRow(rows, "assoc", "資料", "会議"));
  EXPECT_TRUE(HasRow(rows, "assoc", "会議", "連絡"));
  for (const PersonalRow& row : rows) {
    for (const std::string& w : {row.key, row.word}) {
      EXPECT_EQ(w.find("example"), std::string::npos) << w;
      EXPECT_EQ(w.find("https"), std::string::npos) << w;
      EXPECT_EQ(w.find("taro"), std::string::npos) << w;
      EXPECT_EQ(w.find("abc12345"), std::string::npos) << w;
    }
  }
}

TEST(PersonalTextImportTest, BuildRowsScoreAndPerKeyLimit) {
  std::vector<std::string> texts(60, "会議の資料");
  const std::vector<PersonalRow> capped = BuildRows(texts, 2);
  ASSERT_FALSE(capped.empty());
  for (const PersonalRow& row : capped) EXPECT_EQ(row.score, 99);

  texts.clear();
  for (const char* word : {"資料", "写真", "旅行", "印刷", "確認", "予定",
                           "連絡", "報告", "準備", "出張"}) {
    texts.push_back(std::string("会議と") + word);
    texts.push_back(std::string("会議と") + word);
  }
  // 会議 gets one more count with 資料, which must stay.
  texts.push_back("会議と資料");
  size_t assoc_of_meeting = 0;
  const std::vector<PersonalRow> rows = BuildRows(texts, 2);
  for (const PersonalRow& row : rows) {
    if (row.kind == "assoc" && row.key == "会議") ++assoc_of_meeting;
  }
  EXPECT_EQ(assoc_of_meeting, kMaxWordsPerKey);
  EXPECT_TRUE(HasRow(rows, "assoc", "会議", "資料"));
}

TEST(PersonalTextImportTest, MergeKeepsHigherScoreAndDropsJunk) {
  const std::string existing =
      "# sakiyomi personal table. Do not share or commit this file.\n"
      "# an old comment\n"
      "assoc\t会議\t資料\t30\n"
      "flow\t会議\t資料\t10\r\n"
      "broken line\n"
      "assoc\t会議\t\t5\n"
      "assoc\t会議\t写真\tabc\n"
      "other\t会議\t写真\t5\n"
      "assoc\t会議\t写真\t0\n";
  const std::vector<PersonalRow> new_rows = {
      {"assoc", "会議", "資料", 20},
      {"flow", "会議", "資料", 27},
      {"assoc", "旅行", "写真", 17},
      {"assoc", "旅行", "", 17},
      {"assoc", "旅行", "a\tb", 17},
  };
  MergeStats stats;
  EXPECT_EQ(MergePersonalTable(existing, new_rows, &stats),
            "# sakiyomi personal table. Do not share or commit this file.\n"
            "assoc\t会議\t資料\t30\n"
            "assoc\t旅行\t写真\t17\n"
            "flow\t会議\t資料\t27\n");
  EXPECT_EQ(stats.added, 1u);
  EXPECT_EQ(stats.raised, 1u);
  EXPECT_EQ(stats.total, 3u);
}

TEST(PersonalTextImportTest, MergeHeaderOnlyWhenEmpty) {
  EXPECT_EQ(MergePersonalTable("", {}),
            std::string(kPersonalTableHeader) + "\n");
  EXPECT_EQ(MergePersonalTable("garbage\n# comment\n", {}),
            std::string(kPersonalTableHeader) + "\n");
}

TEST(PersonalTextImportTest, MergePerKeyLimitKeepsBestScores) {
  std::string existing;
  const char* words[] = {"一案", "二案", "三案", "四案",
                         "五案", "六案", "七案", "八案"};
  for (int i = 0; i < 8; ++i) {
    existing += std::string("assoc\t会議\t") + words[i] + "\t" +
                std::to_string(10 + i) + "\n";
  }
  MergeStats stats;
  const std::string merged =
      MergePersonalTable(existing, {{"assoc", "会議", "新案", 50}}, &stats);
  EXPECT_EQ(stats.total, 8u);
  EXPECT_EQ(stats.added, 1u);
  EXPECT_NE(merged.find("\t新案\t50\n"), std::string::npos);
  EXPECT_EQ(merged.find("\t一案\t"), std::string::npos);  // score 10 went
  EXPECT_NE(merged.find("\t二案\t11\n"), std::string::npos);
}

TEST(PersonalTextImportTest, MergeCapsTheWholeFile) {
  std::vector<PersonalRow> rows;
  for (size_t i = 0; i < kMaxTableRows; ++i) {
    rows.push_back({"assoc", "k" + std::to_string(i), "w", 50});
  }
  rows.push_back({"assoc", "low", "w", 1});
  MergeStats stats;
  const std::string merged = MergePersonalTable("", rows, &stats);
  EXPECT_EQ(stats.total, kMaxTableRows);
  EXPECT_EQ(merged.find("assoc\tlow\t"), std::string::npos);
  EXPECT_EQ(std::count(merged.begin(), merged.end(), '\n'),
            static_cast<std::ptrdiff_t>(kMaxTableRows + 1));
}

}  // namespace
}  // namespace mozc::prediction::personal_text_import
