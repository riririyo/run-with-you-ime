// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
//
// sakiyomi: typing history ("ドラレコ"). When the user switches it on
// (config run_with_you_typing_history, off by default), the text committed
// through sakiyomi and the text that was deleted (Backspace / Delete / Esc,
// inside a composition or in the application) are kept in time order, so the
// user can look back at what they typed and deleted. Entries older than the
// retention (default 60 minutes) are dropped as new ones come in.
//
// Storage: typing_history.tsv in the user profile folder, written by a small
// background thread at most about once a second. Switching the setting off
// deletes the file. Password, private (IS_PRIVATE) and incognito input is kept
// only as "＊" (one per character), never as text.
//
// This is separate from the RAM-only topic memory used for prediction
// (prediction/topic_memory.h); nothing here is used for prediction.

#ifndef MOZC_SESSION_TYPING_HISTORY_H_
#define MOZC_SESSION_TYPING_HISTORY_H_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "absl/strings/string_view.h"

namespace mozc {
namespace session {

struct TypingHistoryEntry {
  int64_t start_ms = 0;  // when the entry began (Unix time, milliseconds)
  int64_t last_ms = 0;   // when it was last extended
  bool deleted = false;  // false: typed (committed), true: deleted
  std::string app;       // executable name, e.g. "notepad.exe" (may be empty)
  std::string text;      // UTF-8; "＊..." for masked input

  bool operator==(const TypingHistoryEntry& other) const {
    return start_ms == other.start_ms && last_ms == other.last_ms &&
           deleted == other.deleted && app == other.app && text == other.text;
  }
};

// The pure part: entries, merging, pruning, file format. No globals, no
// files, no threads (unit tested on Linux).
class TypingHistoryLog {
 public:
  // Consecutive pieces of the same kind in the same application are merged
  // into one entry when they come within this time of each other.
  static constexpr int64_t kMergeGapMs = 5000;
  // One entry never grows beyond this many bytes (a new one is started).
  static constexpr size_t kMaxEntryBytes = 2000;
  // At most this many entries are kept, whatever the retention.
  static constexpr size_t kMaxEntries = 20000;
  static constexpr uint32_t kMinRetentionMinutes = 10;
  static constexpr uint32_t kMaxRetentionMinutes = 1440;
  static constexpr uint32_t kDefaultRetentionMinutes = 60;

  TypingHistoryLog() = default;

  // Minutes; clamped to [kMinRetentionMinutes, kMaxRetentionMinutes].
  void SetRetentionMinutes(uint32_t minutes);
  uint32_t retention_minutes() const { return retention_minutes_; }

  // Adds a piece of text. |backward| matters only for deletions: a deletion
  // before the cursor (Backspace) is put in front of the previous deleted
  // piece, so repeated Backspace over "会議" reads "会議", not "議会".
  // Empty text is ignored. Returns true when something changed.
  bool Add(bool deleted, absl::string_view text, absl::string_view app,
           int64_t now_ms, bool backward = false);

  // Drops entries whose last change is older than the retention. Returns true
  // when something was dropped.
  bool Prune(int64_t now_ms);

  void Clear() { entries_.clear(); }
  bool empty() const { return entries_.empty(); }
  const std::deque<TypingHistoryEntry>& entries() const { return entries_; }

  // File format (UTF-8, one entry per line, tab separated):
  //   start_ms <TAB> last_ms <TAB> t|d <TAB> app <TAB> text
  // Tab, newline, carriage return and backslash in app / text are written as
  // \t, \n, \r and \\. Lines starting with '#' are comments.
  std::string Serialize() const;
  static std::vector<TypingHistoryEntry> Parse(absl::string_view data);
  // Replaces the entries with the parsed ones (then prunes to the limits).
  void Load(absl::string_view data, int64_t now_ms);

  // "＊" for every character of |text| (at least one when |text| is not
  // empty).
  static std::string Mask(absl::string_view text);

  // When |after| is |before| with one run of characters taken out, returns
  // that run ("かいぎ" -> "かい" gives "ぎ"; "かいぎ" -> "かぎ" gives "い").
  // Otherwise (nothing removed, text added or replaced) returns "".
  // Works on whole UTF-8 characters.
  static std::string RemovedText(absl::string_view before,
                                 absl::string_view after);

 private:
  std::deque<TypingHistoryEntry> entries_;
  uint32_t retention_minutes_ = kDefaultRetentionMinutes;
};

// The process-wide history of the IME server (the part with the file and the
// writer thread). All functions are thread safe and cheap: they only touch
// memory; the file is written by a background thread.
class TypingHistory {
 public:
  TypingHistory() = delete;

  // Applies the setting. Call it before Record*: when |enabled| turns false,
  // the memory is cleared and the file is deleted; when it turns true, the
  // existing file is read once (so a restart of the server keeps the
  // history).
  static void Apply(bool enabled, uint32_t retention_minutes);
  static bool IsEnabled();

  // Records committed text / deleted text. |mask| replaces the text by "＊"
  // (password, private or incognito input). No-op while disabled.
  static void RecordTyped(absl::string_view text, absl::string_view app,
                          bool mask);
  static void RecordDeleted(absl::string_view text, absl::string_view app,
                            bool backward, bool mask);

  // Empties the history (memory and file). Used by "履歴を消す".
  static void Clear();

  // Writes the file now (used by tests and on SyncData).
  static void FlushForTest();

  // Full path of typing_history.tsv.
  static std::string FilePath();
  static constexpr absl::string_view kFileName = "typing_history.tsv";
};

}  // namespace session
}  // namespace mozc

#endif  // MOZC_SESSION_TYPING_HISTORY_H_
