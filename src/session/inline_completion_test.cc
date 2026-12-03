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
