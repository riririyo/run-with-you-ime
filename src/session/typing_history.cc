// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).

#include "session/typing_history.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "absl/time/time.h"
#include "base/clock.h"
#include "base/file_util.h"
#include "base/system_util.h"
#include "base/util.h"

namespace mozc {
namespace session {
namespace {

constexpr absl::string_view kMaskChar = "\xEF\xBC\x8A";  // "＊"

bool IsContinuationByte(char c) {
  return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

std::string Escape(absl::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (const char c : s) {
    switch (c) {
      case '\\':
        out += "\\\\";
        break;
      case '\t':
        out += "\\t";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      default:
        out += c;
    }
  }
  return out;
}

std::string Unescape(absl::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '\\' || i + 1 >= s.size()) {
      out += s[i];
      continue;
    }
    const char n = s[++i];
    switch (n) {
      case 't':
        out += '\t';
        break;
      case 'n':
        out += '\n';
        break;
      case 'r':
        out += '\r';
        break;
      default:
        out += n;  // "\\" and anything unknown
    }
  }
  return out;
}

std::vector<absl::string_view> SplitTabs(absl::string_view line) {
  std::vector<absl::string_view> fields;
  while (true) {
    const size_t tab = line.find('\t');
    fields.push_back(line.substr(0, tab));
    if (tab == absl::string_view::npos) break;
    line.remove_prefix(tab + 1);
  }
  return fields;
}

}  // namespace

// ---- TypingHistoryLog ----

void TypingHistoryLog::SetRetentionMinutes(uint32_t minutes) {
  retention_minutes_ =
      std::clamp(minutes, kMinRetentionMinutes, kMaxRetentionMinutes);
}

bool TypingHistoryLog::Add(bool deleted, absl::string_view text,
                           absl::string_view app, int64_t now_ms,
                           bool backward) {
  if (text.empty()) return false;
  if (!entries_.empty()) {
    TypingHistoryEntry& last = entries_.back();
    if (last.deleted == deleted && last.app == app &&
        now_ms >= last.last_ms && now_ms - last.last_ms <= kMergeGapMs &&
        last.text.size() + text.size() <= kMaxEntryBytes) {
      if (deleted && backward) {
        last.text.insert(0, text.data(), text.size());
      } else {
        last.text.append(text.data(), text.size());
      }
      last.last_ms = now_ms;
      return true;
    }
  }
  TypingHistoryEntry entry;
  entry.start_ms = now_ms;
  entry.last_ms = now_ms;
  entry.deleted = deleted;
  entry.app = std::string(app);
  entry.text = std::string(text);
  entries_.push_back(std::move(entry));
  while (entries_.size() > kMaxEntries) entries_.pop_front();
  return true;
}

bool TypingHistoryLog::Prune(int64_t now_ms) {
  const int64_t keep_ms = static_cast<int64_t>(retention_minutes_) * 60 * 1000;
  bool changed = false;
  while (!entries_.empty() && now_ms - entries_.front().last_ms > keep_ms) {
    entries_.pop_front();
    changed = true;
  }
  while (entries_.size() > kMaxEntries) {
    entries_.pop_front();
    changed = true;
  }
  return changed;
}

std::string TypingHistoryLog::Serialize() const {
  std::string out =
      "# sakiyomi: typing history (打った文字の履歴). Delete this file, or "
      "switch the setting off, to erase it.\n"
      "# start_ms<TAB>last_ms<TAB>t (typed) or d (deleted)<TAB>app<TAB>text\n";
  for (const TypingHistoryEntry& e : entries_) {
    absl::StrAppend(&out, e.start_ms, "\t", e.last_ms, "\t",
                    e.deleted ? "d" : "t", "\t", Escape(e.app), "\t",
                    Escape(e.text), "\n");
  }
  return out;
}

// static
std::vector<TypingHistoryEntry> TypingHistoryLog::Parse(
    absl::string_view data) {
  std::vector<TypingHistoryEntry> result;
  while (!data.empty()) {
    const size_t eol = data.find('\n');
    absl::string_view line = data.substr(0, eol);
    data.remove_prefix(eol == absl::string_view::npos ? data.size() : eol + 1);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    if (line.empty() || line.front() == '#') continue;
    const std::vector<absl::string_view> f = SplitTabs(line);
    if (f.size() != 5 || (f[2] != "t" && f[2] != "d") || f[4].empty()) {
      continue;
    }
    TypingHistoryEntry e;
    e.start_ms = std::atoll(std::string(f[0]).c_str());
    e.last_ms = std::atoll(std::string(f[1]).c_str());
    if (e.start_ms <= 0 || e.last_ms < e.start_ms) continue;
    e.deleted = f[2] == "d";
    e.app = Unescape(f[3]);
    e.text = Unescape(f[4]);
    result.push_back(std::move(e));
  }
  return result;
}

void TypingHistoryLog::Load(absl::string_view data, int64_t now_ms) {
  entries_.clear();
  for (TypingHistoryEntry& e : Parse(data)) entries_.push_back(std::move(e));
  std::stable_sort(entries_.begin(), entries_.end(),
                   [](const TypingHistoryEntry& a,
                      const TypingHistoryEntry& b) {
                     return a.start_ms < b.start_ms;
                   });
  Prune(now_ms);
}

// static
std::string TypingHistoryLog::Mask(absl::string_view text) {
  if (text.empty()) return "";
  const size_t n = std::max<size_t>(1, Util::CharsLen(text));
  std::string out;
  out.reserve(n * kMaskChar.size());
  for (size_t i = 0; i < n; ++i) out.append(kMaskChar);
  return out;
}

// static
std::string TypingHistoryLog::RemovedText(absl::string_view before,
                                          absl::string_view after) {
  if (after.size() >= before.size()) return "";
  // Common prefix, backed off to a character boundary.
  size_t prefix = 0;
  while (prefix < after.size() && before[prefix] == after[prefix]) ++prefix;
  while (prefix > 0 && prefix < before.size() &&
         IsContinuationByte(before[prefix])) {
    --prefix;
  }
  // Common suffix within what is left, also on a character boundary.
  const size_t max_suffix = after.size() - prefix;
  size_t suffix = 0;
  while (suffix < max_suffix &&
         before[before.size() - 1 - suffix] == after[after.size() - 1 - suffix]) {
    ++suffix;
  }
  while (suffix > 0 && IsContinuationByte(before[before.size() - suffix])) {
    --suffix;
  }
  if (prefix + suffix != after.size()) return "";  // not a plain removal
  const absl::string_view removed =
      before.substr(prefix, before.size() - prefix - suffix);
  if (removed.empty()) return "";
  return std::string(removed);
}

// ---- TypingHistory (process-wide) ----

namespace {

int64_t NowMs() { return absl::ToUnixMillis(Clock::GetAbslTime()); }

struct State {
  std::mutex mu;
  // Held while one writer takes the work and writes it, so two writers
  // (the thread and FlushForTest) never write out of order.
  std::mutex write_mu;
  std::condition_variable cv;
  TypingHistoryLog log;
  bool enabled = false;
  bool applied_once = false;
  bool dirty = false;
  bool delete_file = false;
  bool thread_started = false;
};

State& S() {
  static State* state = new State();
  return *state;
}

void WriteNow(const std::string& data, bool remove) {
  const std::string path = TypingHistory::FilePath();
  if (remove) {
    FileUtil::UnlinkIfExists(path).IgnoreError();
    return;
  }
  const std::string tmp = path + ".tmp";
  if (!FileUtil::SetContents(tmp, data).ok()) return;
  if (!FileUtil::AtomicRename(tmp, path).ok()) {
    FileUtil::UnlinkIfExists(tmp).IgnoreError();
  }
}

// Takes what has to be written. Called with the lock held.
bool TakeWorkLocked(State& s, std::string* data, bool* remove) {
  if (s.delete_file) {
    s.delete_file = false;
    s.dirty = false;
    *remove = true;
    data->clear();
    return true;
  }
  if (s.dirty) {
    s.dirty = false;
    s.log.Prune(NowMs());
    *remove = s.log.empty();
    *data = *remove ? std::string() : s.log.Serialize();
    return true;
  }
  return false;
}

void WriterLoop() {
  State& s = S();
  while (true) {
    {
      std::unique_lock<std::mutex> lock(s.mu);
      s.cv.wait(lock, [&s] { return s.dirty || s.delete_file; });
      // Gather a burst of typing into one write (notifications in between do
      // not cut the wait short).
      const auto deadline =
          std::chrono::steady_clock::now() + std::chrono::milliseconds(800);
      s.cv.wait_until(lock, deadline, [] { return false; });
    }
    std::lock_guard<std::mutex> write_lock(s.write_mu);
    std::string data;
    bool remove = false;
    {
      std::lock_guard<std::mutex> lock(s.mu);
      if (!TakeWorkLocked(s, &data, &remove)) continue;
    }
    WriteNow(data, remove);
  }
}

void WakeWriterLocked(State& s) {
  if (!s.thread_started) {
    s.thread_started = true;
    std::thread(WriterLoop).detach();
  }
  s.cv.notify_one();
}

}  // namespace

// static
std::string TypingHistory::FilePath() {
  return FileUtil::JoinPath(SystemUtil::GetUserProfileDirectory(), kFileName);
}

// static
void TypingHistory::Apply(bool enabled, uint32_t retention_minutes) {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mu);
  s.log.SetRetentionMinutes(retention_minutes);
  if (s.applied_once && enabled == s.enabled) return;
  const bool first = !s.applied_once;
  s.applied_once = true;
  s.enabled = enabled;
  if (enabled) {
    // Read what an earlier server process left (cheap: at most one hour or
    // one day of typing).
    const auto contents = FileUtil::GetContents(FilePath());
    if (contents.ok()) s.log.Load(*contents, NowMs());
    return;
  }
  s.log.Clear();
  // Off: delete the file (also at the first call, in case it was switched
  // off while the server was not running).
  if (first) {
    if (FileUtil::FileExists(FilePath()).ok()) {
      s.delete_file = true;
      WakeWriterLocked(s);
    }
    return;
  }
  s.delete_file = true;
  WakeWriterLocked(s);
}

// static
bool TypingHistory::IsEnabled() {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mu);
  return s.enabled;
}

namespace {

void Record(bool deleted, absl::string_view text, absl::string_view app,
            bool backward, bool mask) {
  if (text.empty()) return;
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mu);
  if (!s.enabled) return;
  const std::string stored =
      mask ? TypingHistoryLog::Mask(text) : std::string(text);
  const int64_t now = NowMs();
  s.log.Prune(now);
  if (s.log.Add(deleted, stored, app, now, backward)) {
    s.dirty = true;
    WakeWriterLocked(s);
  }
}

}  // namespace

// static
void TypingHistory::RecordTyped(absl::string_view text, absl::string_view app,
                                bool mask) {
  Record(/*deleted=*/false, text, app, /*backward=*/false, mask);
}

// static
void TypingHistory::RecordDeleted(absl::string_view text,
                                  absl::string_view app, bool backward,
                                  bool mask) {
  Record(/*deleted=*/true, text, app, backward, mask);
}

// static
void TypingHistory::Clear() {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mu);
  s.log.Clear();
  s.delete_file = true;
  WakeWriterLocked(s);
}

// static
void TypingHistory::FlushForTest() {
  State& s = S();
  std::lock_guard<std::mutex> write_lock(s.write_mu);
  std::string data;
  bool remove = false;
  {
    std::lock_guard<std::mutex> lock(s.mu);
    if (!TakeWorkLocked(s, &data, &remove)) return;
  }
  WriteNow(data, remove);
}

}  // namespace session
}  // namespace mozc
