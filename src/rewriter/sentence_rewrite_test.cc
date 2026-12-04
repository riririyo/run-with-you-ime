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

#include "rewriter/sentence_rewrite.h"

#include <memory>
#include <string>
#include <vector>

#include "testing/gunit.h"

namespace mozc::rewrite {
namespace {

using ::mozc::rewrite::Style;

TEST(SentenceRewriteTest, Polite) {
  EXPECT_EQ(RewriteAs(Style::kPolite, "明日は行くよ。"), "明日は行きますよ。");
  EXPECT_EQ(RewriteAs(Style::kPolite, "その件は私が確認する。"),
            "その件は私が確認します。");
  EXPECT_EQ(RewriteAs(Style::kPolite, "これは雨だ。"), "これは雨です。");
  EXPECT_EQ(RewriteAs(Style::kPolite, "この本は読んだ。"),
            "この本は読みました。");
  EXPECT_EQ(RewriteAs(Style::kPolite, "彼は学校に行かなかった"),
            "彼は学校に行きませんでした");
  EXPECT_EQ(RewriteAs(Style::kPolite, "明日は雨が降るかもしれない"),
            "明日は雨が降るかもしれません");
  EXPECT_EQ(RewriteAs(Style::kPolite, "明日行くの？"), "明日行きますか？");
  // Already polite: nothing to offer.
  EXPECT_EQ(RewriteAs(Style::kPolite, "明日は行きます。"), "");
  // Unknown ending: left alone.
  EXPECT_EQ(RewriteAs(Style::kPolite, "あの人の名前"), "");
}

TEST(SentenceRewriteTest, Casual) {
  EXPECT_EQ(RewriteAs(Style::kCasual, "私は毎日コーヒーを飲みます。昨日は映画を見ました。"),
            "私は毎日コーヒーを飲む。昨日は映画を見た。");
  EXPECT_EQ(RewriteAs(Style::kCasual, "明日行きますか？"), "明日行くの？");
  EXPECT_EQ(RewriteAs(Style::kCasual, "今日はとても楽しかったです"),
            "今日はとても楽しかった");
  EXPECT_EQ(RewriteAs(Style::kCasual, "もう少し待ってください"),
            "もう少し待って");
  EXPECT_EQ(RewriteAs(Style::kCasual, "これは本ではありません"),
            "これは本じゃない");
  // The honorific verb has no plain table entry: unchanged.
  EXPECT_EQ(RewriteAs(Style::kCasual, "お客様が明日いらっしゃいます。"), "");
}

TEST(SentenceRewriteTest, Short) {
  EXPECT_EQ(RewriteAs(Style::kShort, "ちょっと確認したいことがあります。"),
            "確認したいことがあります。");
  EXPECT_EQ(RewriteAs(Style::kShort,
                      "お忙しいところ恐れ入りますが、ご確認いただけますと幸いです。"),
            "恐れ入りますが、ご確認ください。");
  EXPECT_EQ(RewriteAs(Style::kShort, "えっと、明日は休みます。"),
            "明日は休みます。");
  // Never longer than the input.
  EXPECT_EQ(RewriteAs(Style::kShort, "明日は休みます。"), "");
}

TEST(SentenceRewriteTest, Boss) {
  EXPECT_EQ(RewriteAs(Style::kBoss, "資料を見ます。"), "資料を拝見します。");
  EXPECT_EQ(RewriteAs(Style::kBoss, "明日の会議の資料を確認してください。"),
            "明日の会議の資料をご確認ください。");
  EXPECT_EQ(RewriteAs(Style::kBoss, "資料を確認する。"), "資料を確認いたします。");
  EXPECT_EQ(RewriteAs(Style::kBoss, "分かりました。"), "承知いたしました。");
  EXPECT_EQ(RewriteAs(Style::kBoss, "もう少し待ってください"),
            "もう少し待っていただけますでしょうか");
  // Honorific subject: respectful verbs, not humble ones.
  EXPECT_EQ(RewriteAs(Style::kBoss, "部長が資料を見ました。"),
            "部長が資料をご覧になりました。");
  EXPECT_EQ(RewriteAs(Style::kBoss, "先生が来ました。"),
            "先生がいらっしゃいました。");
  // Common verbs inside other words are not touched (使います != います).
  EXPECT_EQ(RewriteAs(Style::kBoss, "道具を使います。"), "");
}

TEST(SentenceRewriteTest, PeerAndJunior) {
  EXPECT_EQ(RewriteAs(Style::kPeer, "資料を確認いたしました。承知いたしました。"),
            "資料を確認しました。了解です。");
  EXPECT_EQ(RewriteAs(Style::kPeer, "明日は行くよ。"), "明日は行きますよ。");
  EXPECT_EQ(RewriteAs(Style::kJunior, "確認してください。"), "確認してね。");
  EXPECT_EQ(RewriteAs(Style::kJunior, "お願いします"), "お願いね");
  EXPECT_EQ(RewriteAs(Style::kJunior, "資料を確認いたしました。"),
            "資料を確認したよ。");
}

TEST(SentenceRewriteTest, GuessAddressee) {
  Context context;
  std::string reason;
  EXPECT_EQ(GuessStyle("部長が資料を見ました。", context, &reason), Style::kBoss);
  EXPECT_EQ(reason, "文中の「部長」");
  EXPECT_EQ(GuessStyle("田中さんが来るそうです", context, &reason), Style::kPeer);
  EXPECT_EQ(GuessStyle("山田くんに頼む", context, &reason), Style::kJunior);
  // Application tone.
  context.app_tone = "polite";
  EXPECT_EQ(GuessStyle("明日は行くよ", context, &reason), Style::kPolite);
  context.app_tone = "casual";
  EXPECT_EQ(GuessStyle("明日は行きます", context, &reason), Style::kCasual);
  context.app_tone = "instruction";
  EXPECT_EQ(GuessStyle("明日の予定を教えてください", context, &reason),
            Style::kShort);
}

TEST(SentenceRewriteTest, SuggestOrderAndLabels) {
  Context context;
  const std::vector<Suggestion> s =
      Suggest("部長が資料を見ました。", context);
  ASSERT_GE(s.size(), 2u);
  // The guessed addressee is first and marked.
  EXPECT_EQ(s[0].style, Style::kBoss);
  EXPECT_TRUE(s[0].recommended);
  EXPECT_NE(s[0].description.find("おすすめ"), std::string::npos);
  EXPECT_NE(s[0].description.find("部長"), std::string::npos);
  // No duplicates and no suggestion equal to the input.
  for (size_t i = 0; i < s.size(); ++i) {
    EXPECT_NE(s[i].value, "部長が資料を見ました。");
    for (size_t j = i + 1; j < s.size(); ++j) EXPECT_NE(s[i].value, s[j].value);
  }
}

TEST(SentenceRewriteTest, NotASentence) {
  EXPECT_TRUE(Suggest("https://example.com/abc", Context()).empty());
  EXPECT_TRUE(Suggest("あ", Context()).empty());
  EXPECT_FALSE(LooksLikeSentence("user@example.com"));
  EXPECT_TRUE(LooksLikeSentence("明日は行くよ。"));
}

class FakeProvider : public ExternalProvider {
 public:
  bool Rewrite(const std::string& text, const Context&,
               std::vector<Suggestion>* out) override {
    Suggestion s;
    s.style = Style::kPolite;
    s.value = text + "（AI）";
    s.description = "書き換え：テスト";
    out->push_back(s);
    return true;
  }
};

TEST(SentenceRewriteTest, ExternalProviderComesFirst) {
  SetExternalProvider(std::make_shared<FakeProvider>());
  const std::vector<Suggestion> s = Suggest("明日は行くよ。", Context());
  SetExternalProvider(nullptr);
  ASSERT_GE(s.size(), 2u);
  EXPECT_EQ(s[0].value, "明日は行くよ。（AI）");
  const std::vector<Suggestion> after = Suggest("明日は行くよ。", Context());
  ASSERT_GE(after.size(), 1u);
  EXPECT_NE(after[0].value, "明日は行くよ。（AI）");
}

}  // namespace
}  // namespace mozc::rewrite
