// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).

#include "session/typing_history.h"

#include <string>
#include <vector>

#include "base/file_util.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace mozc {
namespace session {
namespace {

constexpr int64_t kT0 = 1765500000000;  // some time in December 2025, in ms

TEST(TypingHistoryLogTest, MergesTypedPiecesOfTheSameApp) {
  TypingHistoryLog log;
  EXPECT_TRUE(log.Add(false, "今日は", "notepad.exe", kT0));
  EXPECT_TRUE(log.Add(false, "会議です", "notepad.exe", kT0 + 2000));
  ASSERT_EQ(log.entries().size(), 1);
  EXPECT_EQ(log.entries()[0].text, "今日は会議です");
  EXPECT_EQ(log.entries()[0].start_ms, kT0);
  EXPECT_EQ(log.entries()[0].last_ms, kT0 + 2000);

  // Another application, a deletion, or a long pause starts a new entry.
  log.Add(false, "了解", "slack.exe", kT0 + 3000);
  log.Add(true, "解", "slack.exe", kT0 + 3500, /*backward=*/true);
  log.Add(false, "あとで", "slack.exe",
          kT0 + 3500 + TypingHistoryLog::kMergeGapMs + 1);
  ASSERT_EQ(log.entries().size(), 4);
  EXPECT_EQ(log.entries()[1].text, "了解");
  EXPECT_TRUE(log.entries()[2].deleted);
  EXPECT_EQ(log.entries()[3].text, "あとで");
}

TEST(TypingHistoryLogTest, BackspaceDeletionsReadInTextOrder) {
  TypingHistoryLog log;
  // Backspace over "会議" deletes "議" first, then "会".
  log.Add(true, "議", "", kT0, /*backward=*/true);
  log.Add(true, "会", "", kT0 + 100, /*backward=*/true);
  ASSERT_EQ(log.entries().size(), 1);
  EXPECT_EQ(log.entries()[0].text, "会議");
  // Delete (forward) appends.
  TypingHistoryLog forward;
  forward.Add(true, "会", "", kT0, /*backward=*/false);
  forward.Add(true, "議", "", kT0 + 100, /*backward=*/false);
  EXPECT_EQ(forward.entries()[0].text, "会議");
}

TEST(TypingHistoryLogTest, IgnoresEmptyText) {
  TypingHistoryLog log;
  EXPECT_FALSE(log.Add(false, "", "a.exe", kT0));
  EXPECT_TRUE(log.empty());
}

TEST(TypingHistoryLogTest, PrunesOldEntriesLikeADashcam) {
  TypingHistoryLog log;
  log.SetRetentionMinutes(30);
  log.Add(false, "古い", "a.exe", kT0);
  log.Add(false, "新しい", "b.exe", kT0 + 20 * 60 * 1000);
  EXPECT_FALSE(log.Prune(kT0 + 29 * 60 * 1000));
  EXPECT_EQ(log.entries().size(), 2);
  EXPECT_TRUE(log.Prune(kT0 + 31 * 60 * 1000));
  ASSERT_EQ(log.entries().size(), 1);
  EXPECT_EQ(log.entries()[0].text, "新しい");
}

TEST(TypingHistoryLogTest, RetentionIsClamped) {
  TypingHistoryLog log;
  EXPECT_EQ(log.retention_minutes(), 60);
  log.SetRetentionMinutes(0);
  EXPECT_EQ(log.retention_minutes(), TypingHistoryLog::kMinRetentionMinutes);
  log.SetRetentionMinutes(100000);
  EXPECT_EQ(log.retention_minutes(), TypingHistoryLog::kMaxRetentionMinutes);
}

TEST(TypingHistoryLogTest, SerializeAndParseRoundTrip) {
  TypingHistoryLog log;
  log.Add(false, "タブ\tと\n改行と\\", "my app.exe", kT0);
  log.Add(true, "消した", "my app.exe", kT0 + 10);
  const std::string data = log.Serialize();
  const std::vector<TypingHistoryEntry> parsed = TypingHistoryLog::Parse(data);
  ASSERT_EQ(parsed.size(), 2);
  EXPECT_EQ(parsed[0], log.entries()[0]);
  EXPECT_EQ(parsed[1], log.entries()[1]);
  // One entry per line: the escaped newline did not split it.
  EXPECT_EQ(parsed[0].text, "タブ\tと\n改行と\\");
}

TEST(TypingHistoryLogTest, ParseSkipsBrokenLines) {
  const std::vector<TypingHistoryEntry> parsed = TypingHistoryLog::Parse(
      "# comment\n"
      "garbage\n"
      "1\t2\tx\tapp\ttext\n"           // bad kind
      "5\t4\tt\tapp\ttext\n"           // last before start
      "1000\t1000\tt\tapp\t\n"         // empty text
      "1000\t2000\td\tapp\tok\r\n");   // good (CRLF)
  ASSERT_EQ(parsed.size(), 1);
  EXPECT_TRUE(parsed[0].deleted);
  EXPECT_EQ(parsed[0].text, "ok");
}

TEST(TypingHistoryLogTest, LoadPrunesAndSorts) {
  TypingHistoryLog writer;
  writer.Add(false, "一", "a.exe", kT0);
  writer.Add(false, "二", "b.exe", kT0 + 61 * 60 * 1000);
  TypingHistoryLog reader;
  reader.Load(writer.Serialize(), kT0 + 62 * 60 * 1000);
  ASSERT_EQ(reader.entries().size(), 1);
  EXPECT_EQ(reader.entries()[0].text, "二");
}

TEST(TypingHistoryLogTest, MaskHidesEveryCharacter) {
  EXPECT_EQ(TypingHistoryLog::Mask("pass"), "＊＊＊＊");
  EXPECT_EQ(TypingHistoryLog::Mask("あい"), "＊＊");
  EXPECT_EQ(TypingHistoryLog::Mask(""), "");
}

TEST(TypingHistoryLogTest, RemovedText) {
  EXPECT_EQ(TypingHistoryLog::RemovedText("かいぎ", "かい"), "ぎ");
  EXPECT_EQ(TypingHistoryLog::RemovedText("かいぎ", "かぎ"), "い");
  EXPECT_EQ(TypingHistoryLog::RemovedText("かいぎ", "いぎ"), "か");
  EXPECT_EQ(TypingHistoryLog::RemovedText("かいぎ", ""), "かいぎ");
  EXPECT_EQ(TypingHistoryLog::RemovedText("かk", "か"), "k");
  EXPECT_EQ(TypingHistoryLog::RemovedText("かか", "か"), "か");
  // Not a removal.
  EXPECT_EQ(TypingHistoryLog::RemovedText("かい", "かいぎ"), "");
  EXPECT_EQ(TypingHistoryLog::RemovedText("かい", "かい"), "");
  EXPECT_EQ(TypingHistoryLog::RemovedText("かいぎ", "かき"), "");
  // Characters that share leading bytes stay whole ("ぎ" E3 81 8E, "き" E3 81
  // 8D).
  EXPECT_EQ(TypingHistoryLog::RemovedText("きぎ", "き"), "ぎ");
  EXPECT_EQ(TypingHistoryLog::RemovedText("ぎき", "き"), "ぎ");
}

class TypingHistoryFileTest : public testing::TestWithTempUserProfile {};

TEST_F(TypingHistoryFileTest, WritesOnlyWhileOnAndDeletesWhenOff) {
  TypingHistory::Apply(false, 60);
  TypingHistory::RecordTyped("ひみつ", "a.exe", false);
  TypingHistory::FlushForTest();
  EXPECT_FALSE(FileUtil::FileExists(TypingHistory::FilePath()).ok());

  TypingHistory::Apply(true, 60);
  EXPECT_TRUE(TypingHistory::IsEnabled());
  TypingHistory::RecordTyped("こんにちは", "a.exe", false);
  TypingHistory::RecordTyped("hunter2", "chrome.exe", /*mask=*/true);
  TypingHistory::RecordDeleted("は", "a.exe", true, false);
  TypingHistory::FlushForTest();
  const auto contents = FileUtil::GetContents(TypingHistory::FilePath());
  ASSERT_TRUE(contents.ok());
  const std::vector<TypingHistoryEntry> parsed =
      TypingHistoryLog::Parse(*contents);
  ASSERT_EQ(parsed.size(), 3);
  EXPECT_EQ(parsed[0].text, "こんにちは");
  EXPECT_EQ(parsed[1].text, "＊＊＊＊＊＊＊");
  EXPECT_EQ(parsed[1].app, "chrome.exe");
  EXPECT_TRUE(parsed[2].deleted);
  EXPECT_EQ(contents->find("hunter2"), std::string::npos);
  EXPECT_EQ(contents->find("ひみつ"), std::string::npos);

  TypingHistory::Clear();
  TypingHistory::FlushForTest();
  EXPECT_FALSE(FileUtil::FileExists(TypingHistory::FilePath()).ok());

  TypingHistory::RecordTyped("また", "a.exe", false);
  TypingHistory::FlushForTest();
  EXPECT_TRUE(FileUtil::FileExists(TypingHistory::FilePath()).ok());
  TypingHistory::Apply(false, 60);
  TypingHistory::FlushForTest();
  EXPECT_FALSE(TypingHistory::IsEnabled());
  EXPECT_FALSE(FileUtil::FileExists(TypingHistory::FilePath()).ok());
}

}  // namespace
}  // namespace session
}  // namespace mozc
