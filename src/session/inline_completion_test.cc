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

#include "session/inline_completion.h"

#include <string>
#include <vector>

#include "protocol/candidate_window.pb.h"
#include "protocol/commands.pb.h"
#include "base/util.h"
#include "protocol/config.pb.h"
#include "testing/gunit.h"

namespace mozc {
namespace session {
namespace {

InlineCompletionCandidate C(const std::string& key, bool history = false) {
  InlineCompletionCandidate c;
  c.key = key;
  c.value = key;
  c.user_history = history;
  return c;
}

TEST(InlineCompletionTest, PicksTheConfidentCompletion) {
  EXPECT_EQ(PickInlineCompletion("よろしくおね",
                                 {C("よろしくおね"), C("よろしくおねがいします")}),
            "がいします");
  // Two completions that agree on the next characters.
  EXPECT_EQ(PickInlineCompletion(
                "よろしくおね",
                {C("よろしくおねがいします"), C("よろしくおねがいいたします")}),
            "がいします");
}

TEST(InlineCompletionTest, NothingWhenNotConfident) {
  // Too short typed text.
  EXPECT_EQ(PickInlineCompletion("よろ", {C("よろしく")}), "");
  // The suggestions disagree.
  EXPECT_EQ(PickInlineCompletion("かいぎ", {C("かいぎしつ"), C("かいぎろく")}),
            "");
  // Only one more character.
  EXPECT_EQ(PickInlineCompletion("きょう", {C("きょうは")}), "");
  // Too long.
  EXPECT_EQ(PickInlineCompletion(
                "あい", {C("あいうえおかきくけこさしすせそ", true)}),
            "");
  // Unfinished romaji or no completion.
  EXPECT_EQ(PickInlineCompletion("よろしくおねg", {C("よろしくおねがい")}), "");
  EXPECT_EQ(PickInlineCompletion("よろしく", {C("よろしく"), C("よろ")}), "");
  EXPECT_EQ(PickInlineCompletion("よろしく", {}), "");
}

TEST(InlineCompletionTest, UserHistoryIsTrustedEarlier) {
  EXPECT_EQ(PickInlineCompletion("きょ", {C("きょうはいいてんき", true)}),
            "うはいいてんき");
  EXPECT_EQ(PickInlineCompletion("かいぎ", {C("かいぎしつ", true),
                                            C("かいぎろく")}),
            "しつ");
}

TEST(InlineCompletionTest, OnlyTheFirstThreeSuggestionsAreLookedAt) {
  EXPECT_EQ(PickInlineCompletion("よろしく", {C("よろしく"), C("よろしく"),
                                              C("よろしく"),
                                              C("よろしくおねがいします")}),
            "");
}

TEST(InlineCompletionTest, DictionaryCompletionMustBeNearTheTop) {
  // Third place, or second after something else than the typed reading.
  EXPECT_EQ(PickInlineCompletion("きょうは", {C("きょうは"), C("きょうわ"),
                                              C("きょうはいいてんき")}),
            "");
  EXPECT_EQ(PickInlineCompletion("きょうは",
                                 {C("きょうわ"), C("きょうはいいてんき")}),
            "");
  // The user's own phrase is found anywhere in the first three.
  EXPECT_EQ(PickInlineCompletion("きょうは",
                                 {C("きょうは"), C("きょうはいぼうれい"),
                                  C("きょうはいいてんき", true)}),
            "いいてんき");
}

TEST(InlineCompletionTest, PickIndex) {
  EXPECT_EQ(PickInlineCompletionIndex(
                "よろしくおね", {C("よろしくおね"), C("よろしくおねがいします")}),
            1);
  EXPECT_EQ(PickInlineCompletionIndex("かいぎ",
                                      {C("かいぎしつ"), C("かいぎろく")}),
            -1);
}

TEST(InlineCompletionTest, WordStartsFromTheValue) {
  EXPECT_EQ(InlineWordStarts("きょうはいいてんきです", "今日はいい天気です"),
            std::vector<size_t>({6}));
  EXPECT_EQ(InlineWordStarts("よろしくおねがいします", "よろしくお願いします"),
            std::vector<size_t>({5}));
  // "ー" stays with its katakana word.
  EXPECT_EQ(InlineWordStarts("こーひーをのむ", "コーヒーを飲む"),
            std::vector<size_t>({5}));
  EXPECT_EQ(InlineWordStarts("かいぎしつをよやく", "会議室を予約"),
            std::vector<size_t>({6}));
  // No boundary known: all hiragana, or the value does not line up.
  EXPECT_TRUE(InlineWordStarts("ありがとう", "ありがとう").empty());
  EXPECT_TRUE(InlineWordStarts("きょうは", "今日が").empty());
  EXPECT_TRUE(InlineWordStarts("きょうは", "今日はね").empty());
}

TEST(InlineCompletionTest, ShorterGrayTextEndsAtAWordBoundary) {
  const std::string key = "きょうはいいてんきです";
  const std::vector<size_t> starts = InlineWordStarts(key, "今日はいい天気です");
  // Only the next word, not the whole rest ("いいてんきです").
  EXPECT_EQ(NextInlineWord(key, starts, 4), "いい");
  EXPECT_EQ(NextInlineWord(key, starts, 6), "てんきです");
  // A boundary that would leave one character is skipped (at least 2).
  EXPECT_EQ(NextInlineWord(key, starts, 5), "いてんきです");
  // ... but one character is fine where asked for (Tab).
  EXPECT_EQ(NextInlineWord(key, starts, 5, 1), "い");
  EXPECT_EQ(NextInlineWord(key, starts, 11), "");
  // A word longer than the cap is not cut: nothing is shown.
  const std::string long_key = "よろしくおねがいします";
  const std::vector<size_t> long_starts =
      InlineWordStarts(long_key, "よろしくお願いします");
  EXPECT_EQ(NextInlineWord(long_key, long_starts, 4), "");
  EXPECT_EQ(NextInlineWord(long_key, long_starts, 6), "がいします");
  // No boundary known: at most 6 characters, not before a small kana.
  EXPECT_EQ(NextInlineWord("ありがとうございます", {}, 2), "がとうござい");
  EXPECT_EQ(NextInlineWord("かきくけこしゃしん", {}, 0), "かきくけこ");
  EXPECT_EQ(NextInlineWord("きょうはいいてんき", {}, 4), "いいてんき");
  EXPECT_EQ(Util::CharsLen(NextInlineWord("あいうえおかきくけこ", {}, 0)),
            kInlineMaxShownChars);
}

TEST(InlineCompletionTest, PendingRomaji) {
  std::string kana, tail;
  EXPECT_TRUE(SplitPendingRomaji("きょうはt", &kana, &tail));
  EXPECT_EQ(kana, "きょうは");
  EXPECT_EQ(tail, "t");
  EXPECT_TRUE(SplitPendingRomaji("きょうは", &kana, &tail));
  EXPECT_EQ(kana, "きょうは");
  EXPECT_EQ(tail, "");
  EXPECT_FALSE(SplitPendingRomaji("きょう1", &kana, &tail));
  EXPECT_FALSE(SplitPendingRomaji("きょうabcd", &kana, &tail));

  EXPECT_TRUE(RomajiCouldStart("t", "てんき"));
  EXPECT_TRUE(RomajiCouldStart("ch", "ちず"));
  EXPECT_TRUE(RomajiCouldStart("t", "ちず"));
  EXPECT_TRUE(RomajiCouldStart("f", "ふね"));
  EXPECT_TRUE(RomajiCouldStart("j", "じかん"));
  EXPECT_TRUE(RomajiCouldStart("n", "ん"));
  EXPECT_TRUE(RomajiCouldStart("t", "って"));  // "tte"
  EXPECT_TRUE(RomajiCouldStart("x", "って"));
  EXPECT_TRUE(RomajiCouldStart("k", "コーヒー"));
  EXPECT_TRUE(RomajiCouldStart("b", "ばす"));
  EXPECT_TRUE(RomajiCouldStart("p", "ぽん"));
  EXPECT_FALSE(RomajiCouldStart("k", "いい"));
  EXPECT_FALSE(RomajiCouldStart("s", "てんき"));
  EXPECT_FALSE(RomajiCouldStart("h", "ばす"));
  EXPECT_FALSE(RomajiCouldStart("t", ""));
}

TEST(InlineCompletionTest, RemainingSuffixFollowsTyping) {
  EXPECT_EQ(RemainingInlineSuffix("よろしくおね", "がいします", "よろしくおね"),
            "がいします");
  EXPECT_EQ(RemainingInlineSuffix("よろしくおね", "がいします",
                                  "よろしくおねがい"),
            "します");
  EXPECT_EQ(RemainingInlineSuffix("よろしくおね", "がいします",
                                  "よろしくおねがいします"),
            "");
  EXPECT_EQ(RemainingInlineSuffix("よろしくおね", "がいします", "よろしくおと"),
            "");
  EXPECT_EQ(RemainingInlineSuffix("", "がいします", "よろしく"), "");
}

TEST(InlineCompletionTest, CandidatesFromSuggestionOutputOnly) {
  commands::Output output;
  commands::CandidateList* list = output.mutable_all_candidate_words();
  list->set_category(commands::SUGGESTION);
  commands::CandidateWord* w = list->add_candidates();
  w->set_key("よろしくおねがいします");
  w->set_value("よろしくお願いします");
  w->add_attributes(commands::USER_HISTORY);
  std::vector<InlineCompletionCandidate> c = InlineCandidatesFromOutput(output);
  ASSERT_EQ(c.size(), 1);
  EXPECT_EQ(c[0].key, "よろしくおねがいします");
  EXPECT_TRUE(c[0].user_history);
  list->set_category(commands::CONVERSION);
  EXPECT_TRUE(InlineCandidatesFromOutput(output).empty());
}

TEST(InlineCompletionTest, Keys) {
  commands::KeyEvent enter;
  enter.set_special_key(commands::KeyEvent::ENTER);
  commands::KeyEvent tab;
  tab.set_special_key(commands::KeyEvent::TAB);
  commands::KeyEvent right;
  right.set_special_key(commands::KeyEvent::RIGHT);
  commands::KeyEvent shift_enter = enter;
  shift_enter.add_modifier_keys(commands::KeyEvent::SHIFT);
  commands::KeyEvent bs;
  bs.set_special_key(commands::KeyEvent::BACKSPACE);
  commands::KeyEvent ctrl_bs = bs;
  ctrl_bs.add_modifier_keys(commands::KeyEvent::CTRL);

  EXPECT_TRUE(IsInlineAcceptKey(enter, config::Config::INLINE_ACCEPT_ENTER));
  EXPECT_FALSE(IsInlineAcceptKey(tab, config::Config::INLINE_ACCEPT_ENTER));
  EXPECT_FALSE(
      IsInlineAcceptKey(shift_enter, config::Config::INLINE_ACCEPT_ENTER));
  EXPECT_TRUE(IsInlineAcceptKey(tab, config::Config::INLINE_ACCEPT_TAB));
  EXPECT_FALSE(IsInlineAcceptKey(enter, config::Config::INLINE_ACCEPT_TAB));
  EXPECT_TRUE(IsInlineAcceptKey(right, config::Config::INLINE_ACCEPT_RIGHT));
  EXPECT_TRUE(IsPlainBackspace(bs));
  EXPECT_FALSE(IsPlainBackspace(ctrl_bs));

  // Tab takes one word whatever the accept key is.
  commands::KeyEvent shift_tab = tab;
  shift_tab.add_modifier_keys(commands::KeyEvent::SHIFT);
  EXPECT_TRUE(IsInlineWordKey(tab));
  EXPECT_FALSE(IsInlineWordKey(shift_tab));
  EXPECT_FALSE(IsInlineWordKey(enter));
}

TEST(InlineCompletionTest, ReplayDropsOneShotParts) {
  commands::Output output;
  output.mutable_preedit()->add_segment()->set_value("きょうは");
  output.mutable_result()->set_value("x");
  output.mutable_callback()->set_delay_millisec(228);
  output.mutable_inline_completion_callback()->set_delay_millisec(350);
  output.mutable_deletion_range()->set_offset(-1);
  output.set_notice("n");
  PrepareInlineReplay(&output);
  EXPECT_TRUE(output.has_preedit());
  EXPECT_FALSE(output.has_result());
  EXPECT_FALSE(output.has_callback());
  EXPECT_FALSE(output.has_inline_completion_callback());
  EXPECT_FALSE(output.has_deletion_range());
  EXPECT_FALSE(output.has_notice());
  EXPECT_TRUE(output.consumed());
}

TEST(InlineCompletionTest, AppendAndStrip) {
  commands::Output output;
  commands::Preedit* preedit = output.mutable_preedit();
  preedit->set_cursor(6);
  commands::Preedit::Segment* s = preedit->add_segment();
  s->set_annotation(commands::Preedit::Segment::UNDERLINE);
  s->set_value("よろしくおね");
  s->set_value_length(6);
  AppendInlineCompletion("がいします", &output);
  ASSERT_EQ(output.preedit().segment_size(), 2);
  EXPECT_TRUE(output.preedit().segment(1).is_inline_completion());
  EXPECT_EQ(output.preedit().segment(1).value(), "がいします");
  EXPECT_EQ(output.preedit().cursor(), 6);  // before the gray text
  EXPECT_EQ(output.inline_completion(), "がいします");
  EXPECT_TRUE(StripInlineCompletion(&output));
  EXPECT_EQ(output.preedit().segment_size(), 1);
  EXPECT_FALSE(output.has_inline_completion());
  EXPECT_FALSE(StripInlineCompletion(&output));
}

TEST(InlineCompletionTest, KanaOnly) {
  EXPECT_TRUE(IsKanaOnly("よろしくおねがいします"));
  EXPECT_TRUE(IsKanaOnly("カタカナー"));
  EXPECT_FALSE(IsKanaOnly("よろしくg"));
  EXPECT_FALSE(IsKanaOnly("今日"));
  EXPECT_FALSE(IsKanaOnly(""));
}

}  // namespace
}  // namespace session
}  // namespace mozc
