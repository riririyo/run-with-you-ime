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

#include "prediction/personal_memory.h"

#include <string>
#include <vector>

#include "testing/gunit.h"

namespace mozc::prediction {
namespace {

TEST(LooksLikeSecretTest, PasswordsAndTokensButNotProse) {
  EXPECT_TRUE(LooksLikeSecret("hunter2hunter2"));
  EXPECT_TRUE(LooksLikeSecret("Xk9#mQ2!vL"));
  EXPECT_TRUE(LooksLikeSecret("sk-abcdefghijklmnop"));
  EXPECT_FALSE(LooksLikeSecret("短い日本語のメモ"));
  EXPECT_FALSE(LooksLikeSecret("hello world 123"));
  EXPECT_FALSE(LooksLikeSecret("abc123"));  // short
  EXPECT_FALSE(LooksLikeSecret("https://example.com/a?b=1"));
  EXPECT_FALSE(LooksLikeSecret("name@example.com"));
  EXPECT_FALSE(LooksLikeSecret("meetingroom"));  // letters only
}

TEST(AppConversionMemoryTest, AppliesAfterTwoChoicesPerApplication) {
  AppConversionMemory memory;
  // Slack: ito -> 伊藤 twice. Discord: 伊東 twice.
  memory.Record("slack.exe", "いとう", "伊藤", false, 10);
  EXPECT_EQ(memory.Preferred("slack.exe", "いとう"), "");  // only once
  memory.Record("slack.exe", "いとう", "伊藤", false, 11);
  memory.Record("discord.exe", "いとう", "伊東", false, 12);
  memory.Record("discord.exe", "いとう", "伊東", false, 13);
  EXPECT_EQ(memory.Preferred("slack.exe", "いとう"), "伊藤");
  EXPECT_EQ(memory.Preferred("discord.exe", "いとう"), "伊東");
  // Other applications and other readings are not affected.
  EXPECT_EQ(memory.Preferred("notepad.exe", "いとう"), "");
  EXPECT_EQ(memory.Preferred("slack.exe", "さとう"), "");
  EXPECT_EQ(memory.Preferred("", "いとう"), "");
}

TEST(AppConversionMemoryTest, ReportsOnlyTheMomentOfLearning) {
  AppConversionMemory memory;
  EXPECT_FALSE(memory.Record("a.exe", "かのじょ", "かのじょ", false, 1));
  EXPECT_TRUE(memory.Record("a.exe", "かのじょ", "かのじょ", false, 2));
  // Repeating a learned choice is silent.
  EXPECT_FALSE(memory.Record("a.exe", "かのじょ", "かのじょ", false, 3));
  EXPECT_FALSE(memory.Record("a.exe", "かのじょ", "かのじょ", true, 4));
  // A deliberate choice is learned at once.
  EXPECT_TRUE(memory.Record("b.exe", "きょう", "京", true, 5));
}

TEST(AppConversionMemoryTest, DeliberateChoiceCountsAtOnce) {
  AppConversionMemory memory;
  // Returning "かのじょ" to kana after live conversion made it 彼女.
  memory.Record("notepad.exe", "かのじょ", "かのじょ", true, 5);
  EXPECT_EQ(memory.Preferred("notepad.exe", "かのじょ"), "かのじょ");
}

TEST(AppConversionMemoryTest, LatestHabitWins) {
  AppConversionMemory memory;
  for (int i = 0; i < 4; ++i) memory.Record("a.exe", "きょう", "今日", false, i);
  EXPECT_EQ(memory.Preferred("a.exe", "きょう"), "今日");
  // The user now chooses another one twice: the old one has faded.
  memory.Record("a.exe", "きょう", "京", true, 10);
  memory.Record("a.exe", "きょう", "京", true, 11);
  EXPECT_EQ(memory.Preferred("a.exe", "きょう"), "京");
}

TEST(AppConversionMemoryTest, SerializeAndLoadRoundTrip) {
  AppConversionMemory memory;
  memory.Record("slack.exe", "いとう", "伊藤", true, 100);
  memory.Record("chrome.exe#x", "わろた", "笑", true, 101);
  const std::string text = memory.Serialize();
  AppConversionMemory copy;
  EXPECT_EQ(copy.Load(text), 2);
  EXPECT_EQ(copy.Preferred("slack.exe", "いとう"), "伊藤");
  EXPECT_EQ(copy.Preferred("chrome.exe#x", "わろた"), "笑");
  // Broken lines are skipped.
  AppConversionMemory broken;
  EXPECT_EQ(broken.Load("# comment\nnot a row\na\tb\tc\tx\t1\n"), 0);
}

TEST(AppConversionMemoryTest, RefusesLongOrMultilineText) {
  AppConversionMemory memory;
  memory.Record("a.exe", "あ\tい", "x", true, 1);
  memory.Record("a.exe", "あ", "x\ny", true, 1);
  memory.Record("a.exe", std::string(200, 'a'), "x", true, 1);
  memory.Record("", "あ", "x", true, 1);
  EXPECT_EQ(memory.size(), 0);
}

TEST(AppConversionMemoryTest, KeepsAtMostMaxRows) {
  AppConversionMemory memory;
  for (size_t i = 0; i < AppConversionMemory::kMaxRows + 50; ++i) {
    memory.Record("a.exe", "k" + std::to_string(i), "v", true,
                  static_cast<int64_t>(i));
  }
  EXPECT_LE(memory.size(), AppConversionMemory::kMaxRows);
  // The newest is kept.
  EXPECT_EQ(memory.Preferred("a.exe", "k" + std::to_string(
                                           AppConversionMemory::kMaxRows + 49)),
            "v");
}

TEST(MyInfoTest, ExactAndPrefixLookup) {
  MyInfo info;
  EXPECT_EQ(info.Set("# my info\n"
                     "めあど\tme@example.com\tメールアドレス\n"
                     "めーる\tme@example.com\tメールアドレス\n"
                     "でんわ\t090-0000-0000\t電話番号\n"
                     "じゅうしょ\t札幌市北区1-2-3\\n北海ビル101\t住所\n"
                     "bad line\n"),
            4);
  const auto mail = info.Lookup("めあど");
  ASSERT_EQ(mail.size(), 1);
  EXPECT_EQ(mail[0].value, "me@example.com");
  EXPECT_EQ(mail[0].label, "メールアドレス");
  // A prefix of two or more characters matches; one character does not.
  EXPECT_EQ(info.Lookup("でん").size(), 1);
  EXPECT_EQ(info.Lookup("で").size(), 0);
  EXPECT_EQ(info.Lookup("ほげ").size(), 0);
  EXPECT_EQ(info.Lookup("").size(), 0);
  // "\n" in a value is a line break.
  const auto address = info.Lookup("じゅうしょ");
  ASSERT_EQ(address.size(), 1);
  EXPECT_EQ(address[0].value, "札幌市北区1-2-3\n北海ビル101");
  info.Clear();
  EXPECT_EQ(info.size(), 0);
}

TEST(CopyHistoryTest, KeepsNewestFirstAndRespectsCapacity) {
  CopyHistory history(3);
  EXPECT_TRUE(history.Add("one", 1));
  EXPECT_TRUE(history.Add("two", 2));
  EXPECT_TRUE(history.Add("three", 3));
  EXPECT_TRUE(history.Add("four", 4));
  EXPECT_EQ(history.Items(0),
            (std::vector<std::string>{"four", "three", "two"}));
  // The same text moves to the front instead of being doubled.
  history.Add("two", 5);
  EXPECT_EQ(history.Items(0),
            (std::vector<std::string>{"two", "four", "three"}));
  EXPECT_EQ(history.Items(1), (std::vector<std::string>{"two"}));
}

TEST(CopyHistoryTest, IgnoresEmptyLongAndWhenOff) {
  CopyHistory history(5);
  EXPECT_FALSE(history.Add("", 1));
  EXPECT_FALSE(history.Add("  \n\t ", 1));
  EXPECT_FALSE(history.Add(std::string(CopyHistory::kMaxChars + 1, 'a'), 1));
  EXPECT_TRUE(history.Add("  hello  ", 1));
  EXPECT_EQ(history.Items(0), (std::vector<std::string>{"hello"}));
  history.SetCapacity(0);
  EXPECT_TRUE(history.Items(0).empty());
  EXPECT_FALSE(history.Add("x", 2));
}

TEST(CopyHistoryTest, PinnedItemsSurviveAndAreTheOnlySavedOnes) {
  CopyHistory history(2);
  history.Add("keep me", 1);
  history.Pin("keep me", true);
  history.Add("a", 2);
  history.Add("b", 3);
  history.Add("c", 4);
  // The pinned one does not count against the capacity and is not dropped.
  const auto items = history.Items(0);
  EXPECT_EQ(items.size(), 3);
  EXPECT_TRUE(history.IsPinned("keep me"));
  const std::string saved = history.SerializePins();
  EXPECT_NE(saved.find("keep me"), std::string::npos);
  EXPECT_EQ(saved.find("\nb\n"), std::string::npos);
  EXPECT_EQ(saved.find("\nc\n"), std::string::npos);
  CopyHistory restored(2);
  EXPECT_EQ(restored.LoadPins(saved), 1);
  EXPECT_EQ(restored.Items(0), (std::vector<std::string>{"keep me"}));
  // Multi-line pinned text round trips.
  CopyHistory multi(2);
  multi.Add("line1\nline2\tx", 1);
  multi.Pin("line1\nline2\tx", true);
  CopyHistory again(2);
  again.LoadPins(multi.SerializePins());
  EXPECT_EQ(again.Items(0), (std::vector<std::string>{"line1\nline2\tx"}));
  history.Remove("keep me");
  EXPECT_FALSE(history.IsPinned("keep me"));
}

TEST(CopyHistoryTest, TopicOrderPutsMatchingItemsFirst) {
  CopyHistory history(5);
  history.Add("会議の資料のURL", 1);
  history.Add("旅行の予約番号", 2);
  history.Add("関係ないメモ", 3);
  const auto ordered = history.ItemsForTopic(2, {"会議"});
  ASSERT_EQ(ordered.size(), 2);
  EXPECT_EQ(ordered[0], "会議の資料のURL");
  EXPECT_EQ(ordered[1], "関係ないメモ");  // then the newest
}

TEST(EnglishWordsTest, WordsAndDevWords) {
  EXPECT_GT(EnglishWords::Size(), 800);
  EXPECT_TRUE(EnglishWords::IsWord("meeting"));
  EXPECT_TRUE(EnglishWords::IsWord("design"));
  EXPECT_TRUE(EnglishWords::IsWord("review"));
  EXPECT_FALSE(EnglishWords::IsWord("kitsune"));
  EXPECT_FALSE(EnglishWords::IsWord("Meeting"));  // lower case only
  EXPECT_FALSE(EnglishWords::IsWord(""));
  EXPECT_TRUE(EnglishWords::IsDevWord("commit"));
  EXPECT_TRUE(EnglishWords::IsDevWord("deploy"));
  EXPECT_FALSE(EnglishWords::IsDevWord("meeting"));
  EXPECT_TRUE(EnglishWords::IsDevApp("code.exe"));
  EXPECT_TRUE(EnglishWords::IsDevApp("cursor.exe"));
  EXPECT_TRUE(EnglishWords::IsDevApp("windowsterminal.exe"));
  EXPECT_FALSE(EnglishWords::IsDevApp("slack.exe"));
}

TEST(ExtraCandidatesTest, MyInfoCopyHistoryAndEnglish) {
  MyInfo info;
  info.Set("めあど\tme@example.com\tメールアドレス\n"
           "めーる\tme@example.com\tメールアドレス\n");
  CopyHistory history(5);
  history.Add("https://example.com/a", 100);
  history.Add("会議の議題", 101);

  ExtraRequest request;
  request.app = "notepad.exe";
  request.key = "めあど";
  auto extras = ComputeExtraCandidates(request, info, history);
  ASSERT_EQ(extras.size(), 1);
  EXPECT_EQ(extras[0].value, "me@example.com");
  EXPECT_EQ(extras[0].description, "自分の情報：メールアドレス");
  EXPECT_FALSE(extras[0].top);
  request.my_info = false;
  EXPECT_TRUE(ComputeExtraCandidates(request, info, history).empty());

  // Copy history: opened by "こぴー", the topic comes first.
  ExtraRequest copy;
  copy.key = "こぴー";
  copy.topic_words = {"会議"};
  extras = ComputeExtraCandidates(copy, info, history);
  ASSERT_EQ(extras.size(), 2);
  EXPECT_EQ(extras[0].value, "会議の議題");
  EXPECT_EQ(extras[1].value, "https://example.com/a");
  copy.copy_history = false;
  EXPECT_TRUE(ComputeExtraCandidates(copy, info, history).empty());
  EXPECT_TRUE(IsCopyHistoryReading("ぺーすと"));
  EXPECT_FALSE(IsCopyHistoryReading("こぴ"));

  // English: "meeting" typed as romaji gives みーてぃんぐ; the English word
  // follows the top candidate, and goes first in developer tools.
  ExtraRequest english;
  english.app = "winword.exe";
  english.key = "みーてぃんぐ";
  english.raw = "meeting";
  extras = ComputeExtraCandidates(english, info, history);
  ASSERT_EQ(extras.size(), 1);
  EXPECT_EQ(extras[0].value, "meeting");
  EXPECT_FALSE(extras[0].top);
  english.app = "code.exe";
  extras = ComputeExtraCandidates(english, info, history);
  ASSERT_EQ(extras.size(), 1);
  EXPECT_TRUE(extras[0].top);
  // A topic about code lifts it too; so does a programming word.
  english.app = "chrome.exe";
  english.topic_words = {"deploy", "会議"};
  extras = ComputeExtraCandidates(english, info, history);
  ASSERT_EQ(extras.size(), 1);
  EXPECT_TRUE(extras[0].top);
  ExtraRequest dev_word;
  dev_word.key = "こみっと";
  dev_word.raw = "commit";
  extras = ComputeExtraCandidates(dev_word, info, history);
  ASSERT_EQ(extras.size(), 1);
  EXPECT_TRUE(extras[0].top);
  // Capitalized first letter keeps its case.
  english.raw = "Meeting";
  english.topic_words.clear();
  extras = ComputeExtraCandidates(english, info, history);
  ASSERT_EQ(extras.size(), 1);
  EXPECT_EQ(extras[0].value, "Meeting");
  // Not a word, mixed case, ASCII key (alphanumeric mode) or switched off.
  english.raw = "kitsune";
  EXPECT_TRUE(ComputeExtraCandidates(english, info, history).empty());
  english.raw = "meetING";
  EXPECT_TRUE(ComputeExtraCandidates(english, info, history).empty());
  english.raw = "meeting";
  english.key = "meeting";
  EXPECT_TRUE(ComputeExtraCandidates(english, info, history).empty());
  english.key = "みーてぃんぐ";
  english.english = false;
  EXPECT_TRUE(ComputeExtraCandidates(english, info, history).empty());
}

TEST(CopyHistoryTest, RecentItemOnlyWhenJustCopied) {
  CopyHistory history(5);
  history.Add("fresh", 1000);
  EXPECT_EQ(history.RecentItem(1100, 600), "fresh");
  EXPECT_EQ(history.RecentItem(2000, 600), "");
}

TEST(NumberStyleTest, DefaultsFollowJapaneseWriting) {
  const NumberStyle style;
  EXPECT_EQ(FormatNumber("1", style, ""), "１");
  EXPECT_EQ(FormatNumber("12", style, ""), "12");
  EXPECT_EQ(FormatNumber("999", style, ""), "999");
  EXPECT_EQ(FormatNumber("1000", style, ""), "1,000");
  EXPECT_EQ(FormatNumber("25000", style, ""), "25,000");
  EXPECT_EQ(FormatNumber("1234567", style, ""), "1,234,567");
  EXPECT_EQ(FormatNumber("", style, ""), "");
  EXPECT_EQ(FormatNumber("1a", style, ""), "");
}

TEST(NumberStyleTest, NoCommaForYearsCodesAndPhones) {
  const NumberStyle style;
  EXPECT_EQ(FormatNumber("2026", style, ""), "2026");   // a year
  EXPECT_EQ(FormatNumber("1999", style, ""), "1999");
  EXPECT_EQ(FormatNumber("1899", style, ""), "1,899");  // not year-like
  EXPECT_EQ(FormatNumber("2101", style, ""), "2,101");
  EXPECT_EQ(FormatNumber("0312345678", style, ""), "0312345678");  // leading 0
  EXPECT_EQ(FormatNumber("1000001", style, "〒"), "1000001");
  EXPECT_EQ(FormatNumber("1000", style, "v"), "1000");
  EXPECT_EQ(FormatNumber("5678", style, "03-1234-"), "5678");
  EXPECT_EQ(FormatNumber("1000", style, "No."), "1000");
  EXPECT_EQ(FormatNumber("1000", style, "3."), "1000");  // decimal part
  EXPECT_EQ(FormatNumber("1000", style, "https://a.example/p/"), "1000");
  EXPECT_EQ(FormatNumber("1000", style, "価格は"), "1,000");
  EXPECT_EQ(FormatNumber("1000", style, "価格は "), "1,000");
  NumberStyle off;
  off.comma = false;
  off.fullwidth_single = false;
  EXPECT_EQ(FormatNumber("25000", off, ""), "25000");
  EXPECT_EQ(FormatNumber("1", off, ""), "1");
}

TEST(NumberStyleTest, SpreadsheetsDefaultToNoComma) {
  NumberStylePrefs prefs;
  EXPECT_FALSE(prefs.Effective("excel.exe", NumberStyle()).comma);
  EXPECT_TRUE(prefs.Effective("notepad.exe", NumberStyle()).comma);
  // The user's own switch off stays off.
  NumberStyle off;
  off.comma = false;
  EXPECT_FALSE(prefs.Effective("notepad.exe", off).comma);
}

TEST(NumberStyleTest, LearnsCommaRemovalPerApplicationAndTellsOnce) {
  NumberStylePrefs prefs;
  // The proposal was "25,000"; the user keeps choosing "25000" in memo.exe.
  EXPECT_EQ(prefs.Learn("memo.exe", "25000", "25,000", "25000", true), "");
  EXPECT_EQ(prefs.Learn("memo.exe", "25000", "25,000", "25000", true), "");
  EXPECT_EQ(prefs.Learn("memo.exe", "25000", "25,000", "25000", true),
            "カンマなし");
  EXPECT_EQ(prefs.Learn("memo.exe", "25000", "25,000", "25000", true), "");
  EXPECT_FALSE(prefs.Effective("memo.exe", NumberStyle()).comma);
  EXPECT_TRUE(prefs.Effective("slack.exe", NumberStyle()).comma);
  // Going back takes as many corrections (the habit changes slowly).
  for (int i = 0; i < 7; ++i) {
    prefs.Learn("memo.exe", "25000", "25000", "25,000", true);
  }
  EXPECT_TRUE(prefs.Effective("memo.exe", NumberStyle()).comma);
  // A comma the context forbade is not a correction.
  NumberStylePrefs context;
  for (int i = 0; i < 5; ++i) {
    EXPECT_EQ(context.Learn("a.exe", "2026", "2026", "2,026", false), "");
  }
  EXPECT_TRUE(context.Effective("a.exe", NumberStyle()).comma);
}

TEST(NumberStyleTest, LearnsFullWidthSingleDigit) {
  NumberStylePrefs prefs;
  for (int i = 0; i < 2; ++i) prefs.Learn("a.exe", "1", "１", "1", true);
  EXPECT_EQ(prefs.Learn("a.exe", "1", "１", "1", true), "1桁は半角");
  EXPECT_FALSE(prefs.Effective("a.exe", NumberStyle()).fullwidth_single);
  EXPECT_TRUE(prefs.Effective("b.exe", NumberStyle()).fullwidth_single);
}

TEST(NumberStyleTest, SerializeRoundTripAndDescribe) {
  NumberStylePrefs prefs;
  for (int i = 0; i < 3; ++i) prefs.Learn("memo.exe", "25000", "25,000", "25000", true);
  const std::string saved = prefs.Serialize();
  NumberStylePrefs copy;
  EXPECT_EQ(copy.Load(saved), 1);
  EXPECT_FALSE(copy.Effective("memo.exe", NumberStyle()).comma);
  EXPECT_NE(copy.Describe().find("memo.exe\tカンマなし"), std::string::npos);
  EXPECT_EQ(copy.Load("bad\nx\ty\tz\n"), 0);
}

TEST(TypoTest, NormalizeAndDistance) {
  EXPECT_EQ(NormalizeRomaji("saisho"), "saisyo");
  EXPECT_EQ(NormalizeRomaji("shichi"), "siti");
  EXPECT_EQ(NormalizeRomaji("tsuki"), "tuki");
  EXPECT_EQ(TypoDistance("saisyo", "saisyo", 4), 0);
  EXPECT_EQ(TypoDistance("saisyp", "saisyo", 4), 2);   // o -> p: neighbours
  EXPECT_EQ(TypoDistance("saisoy", "saisyo", 4), 2);   // swapped
  EXPECT_EQ(TypoDistance("saisy", "saisyo", 4), 2);    // one letter missing
  EXPECT_EQ(TypoDistance("saisyoo", "saisyo", 4), 2);  // one letter extra
  EXPECT_EQ(TypoDistance("saiyop", "saisyo", 4), 4);   // missing s, extra p
  EXPECT_GT(TypoDistance("zzzzzz", "saisyo", 4), 4);
}

TEST(TypoTest, SaiyopMeansSaisho) {
  TypoLearned learned;
  TypoRequest request;
  request.raw = "saiyop";
  request.has_leftover = true;
  const auto result = SuggestTypos(request, learned);
  ASSERT_FALSE(result.empty());
  EXPECT_EQ(result[0].value, "最初");
  EXPECT_LE(result.size(), 2);
}

TEST(TypoTest, NothingForCorrectTypingOrWithoutAReason) {
  TypoLearned learned;
  TypoRequest request;
  request.raw = "saisho";  // a correct typing
  request.has_leftover = true;
  EXPECT_TRUE(SuggestTypos(request, learned).empty());
  // A slip that left no Latin letter and has no context support: silent.
  request.raw = "saisyi";
  request.has_leftover = false;
  EXPECT_TRUE(SuggestTypos(request, learned).empty());
  // ...unless the text before already holds the word.
  request.preceding = "最初から最後まで";
  const auto with_context = SuggestTypos(request, learned);
  ASSERT_FALSE(with_context.empty());
  EXPECT_EQ(with_context[0].value, "最初");
  // Too short, non-letters.
  request.raw = "sai";
  EXPECT_TRUE(SuggestTypos(request, learned).empty());
  request.raw = "sai1op";
  EXPECT_TRUE(SuggestTypos(request, learned).empty());
}

TEST(TypoTest, LearnedPairComesFirstAndNeedsNoLeftover) {
  TypoLearned learned;
  EXPECT_TRUE(learned.Record("saiyop", "最後"));
  EXPECT_FALSE(learned.Record("saiyop", "最後"));  // told only once
  EXPECT_FALSE(learned.Record("saiyop", "ほげほげ"));  // not in the list
  EXPECT_FALSE(learned.Record("a1", "最初"));
  TypoRequest request;
  request.raw = "saiyop";
  request.has_leftover = false;
  auto result = SuggestTypos(request, learned);
  ASSERT_EQ(result.size(), 1);
  EXPECT_EQ(result[0].value, "最後");
  EXPECT_TRUE(result[0].learned);
  request.has_leftover = true;
  result = SuggestTypos(request, learned);
  ASSERT_GE(result.size(), 2);
  EXPECT_EQ(result[0].value, "最後");
  EXPECT_EQ(result[1].value, "最初");
}

TEST(TypoTest, SerializeRoundTrip) {
  TypoLearned learned;
  learned.Record("saiyop", "最初");
  learned.Record("saiyop", "最初");
  const std::string saved = learned.Serialize();
  TypoLearned copy;
  EXPECT_EQ(copy.Load(saved), 1);
  EXPECT_EQ(copy.Lookup("saiyop"), std::vector<std::string>{"最初"});
  EXPECT_EQ(copy.Load("saiyop\t秘密\t1\nx\ty\n"), 0);  // unknown word dropped
  EXPECT_FALSE(TypoRomajiOf("最初").empty());
}

TEST(EscapeTest, RoundTrip) {
  const std::string text = "a\tb\nc\\d";
  EXPECT_EQ(UnescapeField(EscapeField(text)), text);
  EXPECT_EQ(EscapeField("x\ry"), "xy");
}

}  // namespace
}  // namespace mozc::prediction
