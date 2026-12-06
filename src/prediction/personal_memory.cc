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

#include <algorithm>
#include <cstdlib>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <initializer_list>
#include <iterator>
#include <map>
#include <mutex>  // NOLINT
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/match.h"
#include "absl/strings/string_view.h"
#include "absl/time/time.h"
#include "base/clock.h"
#include "base/file_util.h"
#include "base/system_util.h"
#include "base/util.h"

namespace mozc::prediction {
namespace {

constexpr int64_t kCheckIntervalSeconds = 60;
constexpr int64_t kFlushIntervalSeconds = 30;
constexpr absl::string_view kAppMemoryFile = "app_conversion_memory.tsv";
constexpr absl::string_view kMyInfoFile = "my_info.tsv";
constexpr absl::string_view kPinsFile = "copy_pins.tsv";
constexpr absl::string_view kNumberFile = "number_style_learned.tsv";
constexpr absl::string_view kTypoFile = "typo_learned.tsv";

struct EnglishRow {
  const char* word;
  int dev;
};
constexpr EnglishRow kEnglish[] = {
#include "data/continuation/english_words.inc"
};

struct TypoRow {
  const char* romaji;
  const char* value;
};
constexpr TypoRow kTypoWords[] = {
#include "data/continuation/typo_words.inc"
};

constexpr absl::string_view kDevApps[] = {
    "code.exe",     "cursor.exe",     "devenv.exe",   "idea64.exe",
    "pycharm64.exe", "webstorm64.exe", "clion64.exe",  "rider64.exe",
    "sublime_text.exe", "notepad++.exe", "windowsterminal.exe", "wt.exe",
    "cmd.exe",      "powershell.exe", "pwsh.exe",     "mintty.exe",
    "alacritty.exe", "wezterm-gui.exe", "gitkraken.exe", "githubdesktop.exe",
    "windsurf.exe", "zed.exe",        "androidstudio64.exe", "eclipse.exe",
    "claude.exe"};

std::string PathOf(absl::string_view name) {
  return FileUtil::JoinPath(SystemUtil::GetUserProfileDirectory(), name);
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

template <typename F>
void ForEachLine(absl::string_view text, F f) {
  while (!text.empty()) {
    const size_t eol = text.find('\n');
    absl::string_view line = text.substr(0, eol);
    text.remove_prefix(eol == absl::string_view::npos ? text.size() : eol + 1);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    if (line.empty() || line.front() == '#') continue;
    f(line);
  }
}

bool ParseInt(absl::string_view s, int64_t* out) {
  if (s.empty() || s.size() > 18) return false;
  int64_t v = 0;
  for (char c : s) {
    if (c < '0' || c > '9') return false;
    v = v * 10 + (c - '0');
  }
  *out = v;
  return true;
}

struct Watch {
  uint64_t stamp = 0;
  bool loaded = false;
};

// Reads `name` when it exists or changed. Returns true and fills `contents`
// when the caller should (re)load; sets *deleted when the file went away.
bool ReadIfChanged(absl::string_view name, Watch* watch, std::string* contents,
                   bool* deleted) {
  *deleted = false;
  const std::string path = PathOf(name);
  const auto stamp = FileUtil::GetModificationTime(path);
  if (!stamp.ok()) {
    if (watch->loaded) {
      *deleted = true;
      watch->loaded = false;
    }
    return false;
  }
  if (watch->loaded && *stamp == watch->stamp) return false;
  const auto data = FileUtil::GetContents(path);
  if (!data.ok()) return false;
  *contents = *data;
  watch->stamp = *stamp;
  watch->loaded = true;
  return true;
}

void WriteFileAndWatch(absl::string_view name, const std::string& data,
                       Watch* watch) {
  const std::string path = PathOf(name);
  if (!FileUtil::SetContents(path, data).ok()) return;
  const auto stamp = FileUtil::GetModificationTime(path);
  if (stamp.ok()) {
    watch->stamp = *stamp;
    watch->loaded = true;
  }
}

int64_t Now() { return absl::ToUnixSeconds(Clock::GetAbslTime()); }

struct FileState {
  std::mutex mutex;
  bool persist = true;
  int64_t last_check = 0;
  int64_t last_flush = 0;
  Watch watch;
};

FileState& AppMemoryFile() {
  static FileState* s = new FileState();
  return *s;
}
FileState& MyInfoFileState() {
  static FileState* s = new FileState();
  return *s;
}
FileState& TypoFileState() {
  static FileState* s = new FileState();
  return *s;
}
FileState& NumberFileState() {
  static FileState* s = new FileState();
  return *s;
}
FileState& PinsFile() {
  static FileState* s = new FileState();
  return *s;
}

}  // namespace

std::string EscapeField(absl::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (char c : text) {
    switch (c) {
      case '\t':
        out += "\\t";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        break;
      case '\\':
        out += "\\\\";
        break;
      default:
        out += c;
    }
  }
  return out;
}

std::string UnescapeField(absl::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '\\' && i + 1 < text.size()) {
      const char n = text[i + 1];
      if (n == 't') {
        out += '\t';
        ++i;
        continue;
      }
      if (n == 'n') {
        out += '\n';
        ++i;
        continue;
      }
      if (n == '\\') {
        out += '\\';
        ++i;
        continue;
      }
    }
    out += text[i];
  }
  return out;
}

// ---- AppConversionMemory ----

bool AppConversionMemory::Record(absl::string_view app, absl::string_view key,
                                 absl::string_view value, bool strong,
                                 int64_t now) {
  if (app.empty() || key.empty() || value.empty()) return false;
  if (Util::CharsLen(key) > kMaxKeyChars ||
      Util::CharsLen(value) > kMaxKeyChars * 2) {
    return false;
  }
  if (key.find_first_of("\t\r\n") != absl::string_view::npos ||
      value.find_first_of("\t\r\n") != absl::string_view::npos ||
      app.find_first_of("\t\r\n") != absl::string_view::npos) {
    return false;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  const Key k{std::string(app), std::string(key)};
  auto it = rows_.find(k);
  if (it == rows_.end()) {
    if (total_ >= kMaxRows) {
      // Drop the oldest row.
      auto oldest = rows_.end();
      int64_t oldest_time = INT64_MAX;
      for (auto i = rows_.begin(); i != rows_.end(); ++i) {
        for (const auto& [v, row] : i->second) {
          if (row.time < oldest_time) {
            oldest_time = row.time;
            oldest = i;
          }
        }
      }
      if (oldest != rows_.end()) {
        total_ -= oldest->second.size();
        rows_.erase(oldest);
      }
    }
    it = rows_.emplace(k, std::map<std::string, Row>()).first;
  }
  auto& values = it->second;
  // The latest habit wins: older different choices fade.
  for (auto& [v, row] : values) {
    if (v != value) row.count /= 2;
  }
  for (auto i = values.begin(); i != values.end();) {
    if (i->second.count <= 0 && i->first != value) {
      i = values.erase(i);
      --total_;
    } else {
      ++i;
    }
  }
  auto vit = values.find(std::string(value));
  if (vit == values.end()) {
    vit = values.emplace(std::string(value), Row()).first;
    ++total_;
  }
  const int before = vit->second.count;
  vit->second.count =
      std::min(kMaxCount, vit->second.count + (strong ? 2 : 1));
  vit->second.time = now;
  dirty_ = true;
  // Newly applicable: crossed the threshold with this choice. Repeating an
  // already learned choice returns false (no second notice).
  return before < kApplyThreshold && vit->second.count >= kApplyThreshold;
}

std::string AppConversionMemory::Preferred(absl::string_view app,
                                           absl::string_view key) const {
  if (app.empty() || key.empty()) return "";
  std::lock_guard<std::mutex> lock(mutex_);
  const auto it = rows_.find(Key(std::string(app), std::string(key)));
  if (it == rows_.end()) return "";
  const std::string* best = nullptr;
  int best_count = 0;
  int64_t best_time = 0;
  for (const auto& [value, row] : it->second) {
    if (row.count < kApplyThreshold) continue;
    if (row.count > best_count ||
        (row.count == best_count && row.time > best_time)) {
      best = &value;
      best_count = row.count;
      best_time = row.time;
    }
  }
  return best == nullptr ? std::string() : *best;
}

size_t AppConversionMemory::size() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return total_;
}

void AppConversionMemory::Clear() {
  std::lock_guard<std::mutex> lock(mutex_);
  rows_.clear();
  total_ = 0;
  dirty_ = false;
}

std::string AppConversionMemory::Serialize() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::string out =
      "# sakiyomi: which candidate you chose in which application.\n"
      "# app<TAB>reading<TAB>chosen text<TAB>count<TAB>last time (unix s)\n"
      "# Delete this file (or a line) to forget. Used only on this PC.\n";
  for (const auto& [k, values] : rows_) {
    for (const auto& [value, row] : values) {
      absl::StrAppend(&out, k.first, "\t", k.second, "\t", value, "\t",
                      row.count, "\t", row.time, "\n");
    }
  }
  return out;
}

size_t AppConversionMemory::Load(absl::string_view tsv) {
  std::lock_guard<std::mutex> lock(mutex_);
  rows_.clear();
  total_ = 0;
  size_t n = 0;
  ForEachLine(tsv, [&](absl::string_view line) {
    const auto f = SplitTabs(line);
    if (f.size() != 5) return;
    int64_t count = 0, time = 0;
    if (f[0].empty() || f[1].empty() || f[2].empty() ||
        !ParseInt(f[3], &count) || !ParseInt(f[4], &time) || count <= 0) {
      return;
    }
    if (total_ >= kMaxRows) return;
    Row row;
    row.count = static_cast<int>(std::min<int64_t>(count, kMaxCount));
    row.time = time;
    auto& values = rows_[Key(std::string(f[0]), std::string(f[1]))];
    if (values.emplace(std::string(f[2]), row).second) {
      ++total_;
      ++n;
    }
  });
  dirty_ = false;
  return n;
}

// static
AppConversionMemory& AppConversionMemory::Global() {
  static AppConversionMemory* instance = new AppConversionMemory();
  return *instance;
}

// static
void AppConversionMemory::SetPersistenceEnabled(bool enabled) {
  FileState& f = AppMemoryFile();
  std::lock_guard<std::mutex> lock(f.mutex);
  f.persist = enabled;
}

// static
void AppConversionMemory::MaybeLoadFile() {
  FileState& f = AppMemoryFile();
  std::lock_guard<std::mutex> lock(f.mutex);
  if (!f.persist) return;
  const int64_t now = Now();
  if (f.last_check != 0 && now - f.last_check < kCheckIntervalSeconds) return;
  f.last_check = now;
  std::string contents;
  bool deleted = false;
  if (ReadIfChanged(kAppMemoryFile, &f.watch, &contents, &deleted)) {
    Global().Load(contents);
  } else if (deleted) {
    Global().Clear();
  }
}

// static
void AppConversionMemory::FlushIfDue(int64_t now, bool force) {
  FileState& f = AppMemoryFile();
  std::lock_guard<std::mutex> lock(f.mutex);
  if (!f.persist) return;
  AppConversionMemory& g = Global();
  bool dirty;
  {
    std::lock_guard<std::mutex> inner(g.mutex_);
    dirty = g.dirty_;
  }
  if (!dirty) return;
  if (!force && f.last_flush != 0 && now - f.last_flush < kFlushIntervalSeconds) {
    return;
  }
  f.last_flush = now;
  WriteFileAndWatch(kAppMemoryFile, g.Serialize(), &f.watch);
  std::lock_guard<std::mutex> inner(g.mutex_);
  g.dirty_ = false;
}

// ---- MyInfo ----

size_t MyInfo::Set(absl::string_view tsv) {
  std::vector<Entry> entries;
  ForEachLine(tsv, [&](absl::string_view line) {
    const auto f = SplitTabs(line);
    if (f.size() < 2 || f[0].empty() || f[1].empty()) return;
    Entry e;
    e.reading = std::string(f[0]);
    e.value = UnescapeField(f[1]);
    if (f.size() >= 3) e.label = std::string(f[2]);
    if (entries.size() < 200) entries.push_back(std::move(e));
  });
  std::lock_guard<std::mutex> lock(mutex_);
  entries_ = std::move(entries);
  return entries_.size();
}

void MyInfo::Clear() {
  std::lock_guard<std::mutex> lock(mutex_);
  entries_.clear();
}

size_t MyInfo::size() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return entries_.size();
}

std::vector<MyInfo::Entry> MyInfo::Lookup(absl::string_view key) const {
  std::vector<Entry> exact, prefix;
  if (key.empty()) return exact;
  const bool prefix_ok = Util::CharsLen(key) >= 2;
  std::lock_guard<std::mutex> lock(mutex_);
  for (const Entry& e : entries_) {
    if (e.reading == key) {
      exact.push_back(e);
    } else if (prefix_ok && e.reading.size() > key.size() &&
               absl::string_view(e.reading).substr(0, key.size()) == key) {
      prefix.push_back(e);
    }
  }
  for (Entry& e : prefix) exact.push_back(std::move(e));
  return exact;
}

// static
MyInfo& MyInfo::Global() {
  static MyInfo* instance = new MyInfo();
  return *instance;
}

// static
void MyInfo::MaybeLoadFile() {
  FileState& f = MyInfoFileState();
  std::lock_guard<std::mutex> lock(f.mutex);
  const int64_t now = Now();
  if (f.last_check != 0 && now - f.last_check < kCheckIntervalSeconds) return;
  f.last_check = now;
  std::string contents;
  bool deleted = false;
  if (ReadIfChanged(kMyInfoFile, &f.watch, &contents, &deleted)) {
    Global().Set(contents);
  } else if (deleted) {
    Global().Clear();
  }
}

// ---- CopyHistory ----

void CopyHistory::SetCapacity(size_t capacity) {
  std::lock_guard<std::mutex> lock(mutex_);
  capacity_ = capacity;
  if (capacity_ == 0) {
    // Off: forget everything that is not pinned.
    for (auto it = items_.begin(); it != items_.end();) {
      it = it->pinned ? std::next(it) : items_.erase(it);
    }
  }
  TrimLocked();
}

size_t CopyHistory::capacity() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return capacity_;
}

void CopyHistory::TrimLocked() {
  // Pinned items do not count against the capacity.
  size_t unpinned = 0;
  for (auto it = items_.begin(); it != items_.end();) {
    if (it->pinned) {
      ++it;
      continue;
    }
    if (unpinned >= capacity_) {
      it = items_.erase(it);
    } else {
      ++unpinned;
      ++it;
    }
  }
}

bool CopyHistory::Add(absl::string_view text, int64_t now) {
  // Trim blanks at both ends.
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t' ||
                           text.front() == '\n' || text.front() == '\r')) {
    text.remove_prefix(1);
  }
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t' ||
                           text.back() == '\n' || text.back() == '\r')) {
    text.remove_suffix(1);
  }
  if (text.empty() || Util::CharsLen(text) > kMaxChars) return false;
  if (!Util::IsValidUtf8(text)) return false;
  std::lock_guard<std::mutex> lock(mutex_);
  if (capacity_ == 0) return false;
  bool pinned = false;
  for (auto it = items_.begin(); it != items_.end(); ++it) {
    if (it->text == text) {
      pinned = it->pinned;
      items_.erase(it);
      break;
    }
  }
  Item item;
  item.text = std::string(text);
  item.pinned = pinned;
  item.time = now;
  items_.push_front(std::move(item));
  TrimLocked();
  if (pinned) dirty_ = true;
  return true;
}

void CopyHistory::Pin(absl::string_view text, bool pinned) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (Item& item : items_) {
    if (item.text == text) {
      if (item.pinned != pinned) dirty_ = true;
      item.pinned = pinned;
      return;
    }
  }
  if (pinned && !text.empty() && Util::CharsLen(text) <= kMaxChars) {
    Item item;
    item.text = std::string(text);
    item.pinned = true;
    items_.push_back(std::move(item));
    dirty_ = true;
  }
}

bool CopyHistory::IsPinned(absl::string_view text) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const Item& item : items_) {
    if (item.text == text) return item.pinned;
  }
  return false;
}

void CopyHistory::Remove(absl::string_view text) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (auto it = items_.begin(); it != items_.end(); ++it) {
    if (it->text == text) {
      if (it->pinned) dirty_ = true;
      items_.erase(it);
      return;
    }
  }
}

void CopyHistory::Clear() {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const Item& item : items_) {
    if (item.pinned) dirty_ = true;
  }
  items_.clear();
}

std::vector<std::string> CopyHistory::Items(size_t max) const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<std::string> out;
  for (const Item& item : items_) {
    if (max != 0 && out.size() >= max) break;
    out.push_back(item.text);
  }
  return out;
}

std::vector<std::string> CopyHistory::ItemsForTopic(
    size_t max, const std::vector<std::string>& topic_words) const {
  std::vector<std::string> all = Items(0);
  std::vector<std::string> match, rest;
  for (std::string& text : all) {
    bool hit = false;
    for (const std::string& word : topic_words) {
      if (!word.empty() && text.find(word) != std::string::npos) {
        hit = true;
        break;
      }
    }
    (hit ? match : rest).push_back(std::move(text));
  }
  for (std::string& text : rest) match.push_back(std::move(text));
  if (max != 0 && match.size() > max) match.resize(max);
  return match;
}

std::string CopyHistory::SerializePins() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::string out =
      "# sakiyomi: pinned copy-history items (only pinned ones are saved).\n"
      "# One text per line, tab and newline written as \\t and \\n.\n";
  for (const Item& item : items_) {
    if (item.pinned) absl::StrAppend(&out, EscapeField(item.text), "\n");
  }
  return out;
}

size_t CopyHistory::LoadPins(absl::string_view tsv) {
  size_t n = 0;
  std::vector<std::string> texts;
  ForEachLine(tsv, [&](absl::string_view line) {
    texts.push_back(UnescapeField(line));
  });
  std::lock_guard<std::mutex> lock(mutex_);
  // Replace the pinned items; keep the unpinned ones.
  for (auto it = items_.begin(); it != items_.end();) {
    it = it->pinned ? items_.erase(it) : std::next(it);
  }
  for (const std::string& text : texts) {
    if (text.empty() || Util::CharsLen(text) > kMaxChars) continue;
    Item item;
    item.text = text;
    item.pinned = true;
    items_.push_back(std::move(item));
    ++n;
  }
  dirty_ = false;
  return n;
}

// static
CopyHistory& CopyHistory::Global() {
  static CopyHistory* instance = new CopyHistory();
  return *instance;
}

// static
void CopyHistory::SetPersistenceEnabled(bool enabled) {
  FileState& f = PinsFile();
  std::lock_guard<std::mutex> lock(f.mutex);
  f.persist = enabled;
}

// static
void CopyHistory::MaybeLoadFile() {
  FileState& f = PinsFile();
  std::lock_guard<std::mutex> lock(f.mutex);
  if (!f.persist) return;
  const int64_t now = Now();
  if (f.last_check != 0 && now - f.last_check < kCheckIntervalSeconds) return;
  f.last_check = now;
  std::string contents;
  bool deleted = false;
  if (ReadIfChanged(kPinsFile, &f.watch, &contents, &deleted)) {
    Global().LoadPins(contents);
  } else if (deleted) {
    Global().LoadPins("");
  }
}

// static
void CopyHistory::FlushIfDue(int64_t now, bool force) {
  FileState& f = PinsFile();
  std::lock_guard<std::mutex> lock(f.mutex);
  if (!f.persist) return;
  CopyHistory& g = Global();
  bool dirty;
  {
    std::lock_guard<std::mutex> inner(g.mutex_);
    dirty = g.dirty_;
  }
  if (!dirty) return;
  if (!force && f.last_flush != 0 && now - f.last_flush < kFlushIntervalSeconds) {
    return;
  }
  f.last_flush = now;
  WriteFileAndWatch(kPinsFile, g.SerializePins(), &f.watch);
  std::lock_guard<std::mutex> inner(g.mutex_);
  g.dirty_ = false;
}

std::string CopyHistory::RecentItem(int64_t now,
                                    int64_t within_seconds) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const Item& item : items_) {
    if (item.time == 0) continue;  // restored pin: not "just copied"
    if (now - item.time <= within_seconds) return item.text;
    // Newest first: the rest is older.
    break;
  }
  return "";
}

// ---- EnglishWords ----

namespace {
const EnglishRow* FindEnglish(absl::string_view word) {
  const EnglishRow* begin = std::begin(kEnglish);
  const EnglishRow* end = std::end(kEnglish);
  const EnglishRow* it = std::lower_bound(
      begin, end, word, [](const EnglishRow& row, absl::string_view w) {
        return absl::string_view(row.word) < w;
      });
  if (it != end && absl::string_view(it->word) == word) return it;
  return nullptr;
}
}  // namespace

// static
bool EnglishWords::IsWord(absl::string_view word) {
  const EnglishRow* row = FindEnglish(word);
  if (row == nullptr) return false;
  return word.size() >= 4 || (row->dev != 0 && word.size() >= 3);
}

// static
bool EnglishWords::IsDevWord(absl::string_view word) {
  const EnglishRow* row = FindEnglish(word);
  return row != nullptr && row->dev != 0;
}

// static
bool EnglishWords::IsDevApp(absl::string_view normalized_exe_name) {
  for (absl::string_view app : kDevApps) {
    if (normalized_exe_name == app) return true;
  }
  return false;
}

// static
size_t EnglishWords::Size() { return std::size(kEnglish); }

// ---- extra candidates ----

namespace {
bool IsAsciiLower(char c) { return c >= 'a' && c <= 'z'; }
bool IsAsciiUpper(char c) { return c >= 'A' && c <= 'Z'; }

bool IsAsciiOnly(absl::string_view text) {
  for (char c : text) {
    if (static_cast<unsigned char>(c) >= 0x80) return false;
  }
  return true;
}
}  // namespace

bool IsCopyHistoryReading(absl::string_view key) {
  return key == "こぴー" || key == "ぺーすと" || key == "こぴーれきし" ||
         key == "くりっぷぼーど";
}

std::vector<ExtraCandidate> ComputeExtraCandidates(const ExtraRequest& request,
                                                   const MyInfo& my_info,
                                                   const CopyHistory& history) {
  std::vector<ExtraCandidate> out;
  if (request.key.empty()) return out;

  if (request.my_info) {
    size_t n = 0;
    for (const MyInfo::Entry& e : my_info.Lookup(request.key)) {
      ExtraCandidate c;
      c.value = e.value;
      c.description =
          e.label.empty() ? "自分の情報" : absl::StrCat("自分の情報：", e.label);
      bool dup = false;
      for (const ExtraCandidate& o : out) dup |= (o.value == c.value);
      if (dup) continue;
      out.push_back(std::move(c));
      if (++n >= 3) break;
    }
  }

  if (request.copy_history && IsCopyHistoryReading(request.key)) {
    for (const std::string& text :
         history.ItemsForTopic(5, request.topic_words)) {
      ExtraCandidate c;
      c.value = text;
      c.description = history.IsPinned(text) ? "コピー履歴（ピン留め）"
                                             : "コピー履歴";
      out.push_back(std::move(c));
    }
  }

  if (request.english && !request.raw.empty() && !IsAsciiOnly(request.key) &&
      request.raw.size() <= 14) {
    // A lower case word, or one with a capital first letter.
    bool shape_ok = true;
    for (size_t i = 0; i < request.raw.size(); ++i) {
      const char c = request.raw[i];
      if (!(IsAsciiLower(c) || (i == 0 && IsAsciiUpper(c)))) {
        shape_ok = false;
        break;
      }
    }
    std::string lower = request.raw;
    for (char& c : lower) {
      if (IsAsciiUpper(c)) c = static_cast<char>(c - 'A' + 'a');
    }
    if (shape_ok && EnglishWords::IsWord(lower)) {
      bool dev = EnglishWords::IsDevWord(lower) ||
                 EnglishWords::IsDevApp(request.app);
      if (!dev) {
        for (const std::string& word : request.topic_words) {
          std::string w = word;
          for (char& c : w) {
            if (IsAsciiUpper(c)) c = static_cast<char>(c - 'A' + 'a');
          }
          if (IsAsciiOnly(w) && EnglishWords::IsDevWord(w)) {
            dev = true;
            break;
          }
        }
      }
      ExtraCandidate c;
      c.value = request.raw;
      c.description = "英単語";
      c.top = dev;
      out.push_back(std::move(c));
    }
  }
  return out;
}

// ---- number style ----

namespace {
constexpr absl::string_view kSpreadsheetApps[] = {
    "excel.exe", "scalc.exe", "numbers.exe", "et.exe"};

bool EndsWithAny(absl::string_view text,
                 std::initializer_list<absl::string_view> suffixes) {
  for (absl::string_view suffix : suffixes) {
    if (text.size() >= suffix.size() &&
        text.substr(text.size() - suffix.size()) == suffix) {
      return true;
    }
  }
  return false;
}
}  // namespace

bool IsAsciiDigits(absl::string_view text) {
  if (text.empty()) return false;
  for (char c : text) {
    if (c < '0' || c > '9') return false;
  }
  return true;
}

bool NumberCommaAllowed(absl::string_view digits, absl::string_view preceding) {
  if (!IsAsciiDigits(digits) || digits.size() < 4) return false;
  if (digits[0] == '0') return false;
  if (digits.size() == 4) {
    const int value = (digits[0] - '0') * 1000 + (digits[1] - '0') * 100 +
                      (digits[2] - '0') * 10 + (digits[3] - '0');
    if (value >= 1900 && value <= 2100) return false;  // a year
  }
  // Part of a larger number or code: the character before decides.
  if (!preceding.empty()) {
    const char last = preceding.back();
    if ((last >= '0' && last <= '9') || last == '-' || last == '.' ||
        last == '#' || last == '/' || last == ':' || last == '_' ||
        (last >= 'a' && last <= 'z') || (last >= 'A' && last <= 'Z')) {
      return false;
    }
    if (EndsWithAny(preceding, {"〒", "－", "ー", "．", "：", "／", "＃", "№"})) {
      return false;
    }
  }
  return true;
}

std::string FormatNumber(absl::string_view digits, const NumberStyle& style,
                         absl::string_view preceding) {
  if (!IsAsciiDigits(digits)) return "";
  if (digits.size() == 1) {
    if (!style.fullwidth_single) return std::string(digits);
    // U+FF10 + digit, in UTF-8: EF BC 90 + digit.
    std::string out = "\xEF\xBC";
    out += static_cast<char>(0x90 + (digits[0] - '0'));
    return out;
  }
  if (style.comma && NumberCommaAllowed(digits, preceding)) {
    std::string out;
    const size_t n = digits.size();
    for (size_t i = 0; i < n; ++i) {
      if (i > 0 && (n - i) % 3 == 0) out += ',';
      out += digits[i];
    }
    return out;
  }
  return std::string(digits);
}

NumberStyle NumberStylePrefs::Effective(absl::string_view app,
                                        const NumberStyle& base) const {
  NumberStyle style = base;
  for (absl::string_view sheet : kSpreadsheetApps) {
    if (app == sheet) style.comma = false;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  const auto it = apps_.find(std::string(app));
  if (it == apps_.end()) return style;
  if (it->second.comma >= kFlipScore) style.comma = true;
  if (it->second.comma <= -kFlipScore) style.comma = false;
  if (it->second.fullwidth >= kFlipScore) style.fullwidth_single = true;
  if (it->second.fullwidth <= -kFlipScore) style.fullwidth_single = false;
  return style;
}

std::string NumberStylePrefs::Learn(absl::string_view app,
                                    absl::string_view digits,
                                    absl::string_view proposed,
                                    absl::string_view chosen,
                                    bool comma_allowed) {
  if (app.empty() || !IsAsciiDigits(digits) || proposed == chosen ||
      chosen.empty()) {
    return "";
  }
  std::string noticed;
  std::lock_guard<std::mutex> lock(mutex_);
  if (apps_.size() >= kMaxApps && apps_.find(std::string(app)) == apps_.end()) {
    return "";
  }
  Scores& scores = apps_[std::string(app)];
  const auto bump = [](int* score, int direction, bool* flipped) {
    const int before = *score;
    *score = std::max(-NumberStylePrefs::kMaxScore,
                      std::min(NumberStylePrefs::kMaxScore, *score + direction));
    const auto sign = [](int v) {
      return v >= NumberStylePrefs::kFlipScore
                 ? 1
                 : (v <= -NumberStylePrefs::kFlipScore ? -1 : 0);
    };
    *flipped = sign(*score) != 0 && sign(*score) != sign(before);
  };
  bool flipped = false;
  if (digits.size() == 1) {
    // Full-width or half-width single digit.
    const bool chosen_full = chosen != digits;
    bump(&scores.fullwidth, chosen_full ? 1 : -1, &flipped);
    if (flipped) noticed = chosen_full ? "1桁は全角" : "1桁は半角";
  } else if (comma_allowed && digits.size() >= 4) {
    const bool chosen_comma = chosen.find(',') != absl::string_view::npos;
    const bool proposed_comma = proposed.find(',') != absl::string_view::npos;
    if (chosen_comma != proposed_comma) {
      bump(&scores.comma, chosen_comma ? 1 : -1, &flipped);
      if (flipped) noticed = chosen_comma ? "カンマあり" : "カンマなし";
    }
  }
  if (!noticed.empty() || flipped || true) dirty_ = true;
  return noticed;
}

std::string NumberStylePrefs::Describe() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::string out;
  for (const auto& [app, s] : apps_) {
    std::string what;
    if (s.comma >= kFlipScore) what += "カンマあり ";
    if (s.comma <= -kFlipScore) what += "カンマなし ";
    if (s.fullwidth >= kFlipScore) what += "1桁は全角 ";
    if (s.fullwidth <= -kFlipScore) what += "1桁は半角 ";
    if (!what.empty()) absl::StrAppend(&out, app, "\t", what, "\n");
  }
  return out;
}

std::string NumberStylePrefs::Serialize() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::string out =
      "# sakiyomi: number style learned per application.\n"
      "# app<TAB>comma score<TAB>full-width score (3 or more / -3 or less = "
      "applied)\n# Delete this file to forget.\n";
  for (const auto& [app, s] : apps_) {
    absl::StrAppend(&out, app, "\t", s.comma, "\t", s.fullwidth, "\n");
  }
  return out;
}

size_t NumberStylePrefs::Load(absl::string_view tsv) {
  std::lock_guard<std::mutex> lock(mutex_);
  apps_.clear();
  size_t n = 0;
  const auto parse_signed = [](absl::string_view v, int* out) {
    bool neg = false;
    if (!v.empty() && v[0] == '-') {
      neg = true;
      v.remove_prefix(1);
    }
    int64_t x = 0;
    if (!ParseInt(v, &x) || x > 100) return false;
    *out = neg ? -static_cast<int>(x) : static_cast<int>(x);
    return true;
  };
  ForEachLine(tsv, [&](absl::string_view line) {
    const auto f = SplitTabs(line);
    if (f.size() != 3 || f[0].empty() || apps_.size() >= kMaxApps) return;
    Scores s;
    if (!parse_signed(f[1], &s.comma) || !parse_signed(f[2], &s.fullwidth)) {
      return;
    }
    s.comma = std::max(-kMaxScore, std::min(kMaxScore, s.comma));
    s.fullwidth = std::max(-kMaxScore, std::min(kMaxScore, s.fullwidth));
    apps_[std::string(f[0])] = s;
    ++n;
  });
  dirty_ = false;
  return n;
}

void NumberStylePrefs::Clear() {
  std::lock_guard<std::mutex> lock(mutex_);
  apps_.clear();
  dirty_ = false;
}

// static
NumberStylePrefs& NumberStylePrefs::Global() {
  static NumberStylePrefs* instance = new NumberStylePrefs();
  return *instance;
}

// static
void NumberStylePrefs::SetPersistenceEnabled(bool enabled) {
  FileState& f = NumberFileState();
  std::lock_guard<std::mutex> lock(f.mutex);
  f.persist = enabled;
}

// static
void NumberStylePrefs::MaybeLoadFile() {
  FileState& f = NumberFileState();
  std::lock_guard<std::mutex> lock(f.mutex);
  if (!f.persist) return;
  const int64_t now = Now();
  if (f.last_check != 0 && now - f.last_check < kCheckIntervalSeconds) return;
  f.last_check = now;
  std::string contents;
  bool deleted = false;
  if (ReadIfChanged(kNumberFile, &f.watch, &contents, &deleted)) {
    Global().Load(contents);
  } else if (deleted) {
    Global().Clear();
  }
}

// static
void NumberStylePrefs::FlushIfDue(int64_t now, bool force) {
  FileState& f = NumberFileState();
  std::lock_guard<std::mutex> lock(f.mutex);
  if (!f.persist) return;
  NumberStylePrefs& g = Global();
  bool dirty;
  {
    std::lock_guard<std::mutex> inner(g.mutex_);
    dirty = g.dirty_;
  }
  if (!dirty) return;
  if (!force && f.last_flush != 0 && now - f.last_flush < kFlushIntervalSeconds) {
    return;
  }
  f.last_flush = now;
  WriteFileAndWatch(kNumberFile, g.Serialize(), &f.watch);
  std::lock_guard<std::mutex> inner(g.mutex_);
  g.dirty_ = false;
}

// ---- typo suggestions ----

namespace {
// QWERTY neighbours.
bool KeysAdjacent(char a, char b) {
  static const char* const kRows[] = {"qwertyuiop", "asdfghjkl", "zxcvbnm"};
  int ra = -1, ca = -1, rb = -1, cb = -1;
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; kRows[r][c] != '\0'; ++c) {
      if (kRows[r][c] == a) { ra = r; ca = c; }
      if (kRows[r][c] == b) { rb = r; cb = c; }
    }
  }
  if (ra < 0 || rb < 0) return false;
  if (ra == rb) return ca - cb == 1 || cb - ca == 1;
  if (rb == ra + 1) return cb == ca || cb == ca - 1;
  if (ra == rb + 1) return ca == cb || ca == cb - 1;
  return false;
}

bool ReplaceAll(std::string* text, absl::string_view from, absl::string_view to) {
  bool any = false;
  size_t pos = 0;
  while ((pos = text->find(from.data(), pos, from.size())) != std::string::npos) {
    text->replace(pos, from.size(), to.data(), to.size());
    pos += to.size();
    any = true;
  }
  return any;
}

struct NormalizedTypo {
  std::string typing;
  const char* value;
};
const std::vector<NormalizedTypo>& NormalizedLexicon() {
  static const std::vector<NormalizedTypo>* v = [] {
    auto* out = new std::vector<NormalizedTypo>();
    for (const TypoRow& row : kTypoWords) {
      out->push_back({NormalizeRomaji(row.romaji), row.value});
    }
    return out;
  }();
  return *v;
}

bool IsLowerAlpha(absl::string_view s) {
  if (s.empty()) return false;
  for (char c : s) {
    if (c < 'a' || c > 'z') return false;
  }
  return true;
}
}  // namespace

std::string NormalizeRomaji(absl::string_view romaji) {
  std::string out(romaji);
  static const std::pair<const char*, const char*> kRules[] = {
      {"shi", "si"}, {"sh", "sy"}, {"chi", "ti"}, {"ch", "ty"},
      {"tsu", "tu"}, {"ji", "zi"}, {"j", "zy"},   {"fu", "hu"}};
  for (const auto& [from, to] : kRules) ReplaceAll(&out, from, to);
  return out;
}

std::string KanaToRomaji(absl::string_view reading) {
  static const std::map<std::string, std::string>* kMap = [] {
    auto* m = new std::map<std::string, std::string>();
    const char* rows[][2] = {
        {"あいうえお", "a i u e o"},     {"かきくけこ", "ka ki ku ke ko"},
        {"さしすせそ", "sa si su se so"}, {"たちつてと", "ta ti tu te to"},
        {"なにぬねの", "na ni nu ne no"}, {"はひふへほ", "ha hi hu he ho"},
        {"まみむめも", "ma mi mu me mo"}, {"やゆよ", "ya yu yo"},
        {"らりるれろ", "ra ri ru re ro"}, {"わを", "wa wo"},
        {"がぎぐげご", "ga gi gu ge go"}, {"ざじずぜぞ", "za zi zu ze zo"},
        {"だぢづでど", "da di du de do"}, {"ばびぶべぼ", "ba bi bu be bo"},
        {"ぱぴぷぺぽ", "pa pi pu pe po"}, {"ぁぃぅぇぉ", "xa xi xu xe xo"},
        {"ゔ", "vu"}};
    for (const auto& row : rows) {
      const std::vector<std::string> chars =
          Util::SplitStringToUtf8Chars(row[0]);
      std::vector<std::string> keys;
      std::string cur;
      for (const char c : std::string(row[1]) + " ") {
        if (c == ' ') {
          keys.push_back(cur);
          cur.clear();
        } else {
          cur += c;
        }
      }
      for (size_t i = 0; i < chars.size() && i < keys.size(); ++i) {
        (*m)[chars[i]] = keys[i];
      }
    }
    return m;
  }();
  static const std::map<std::string, std::string> kYoon = {
      {"ゃ", "a"}, {"ゅ", "u"}, {"ょ", "o"}};
  static const std::map<std::string, std::string> kYoonBase = {
      {"き", "ky"}, {"ぎ", "gy"}, {"し", "sy"}, {"じ", "zy"}, {"ち", "ty"},
      {"に", "ny"}, {"ひ", "hy"}, {"び", "by"}, {"ぴ", "py"}, {"み", "my"},
      {"り", "ry"}};
  // Katakana -> hiragana first.
  std::vector<std::string> chars;
  for (const std::string& c : Util::SplitStringToUtf8Chars(reading)) {
    chars.push_back(c);
  }
  std::vector<std::string> hira;
  for (const std::string& c : chars) {
    char32_t code = 0;
    if (c.size() == 3) {
      code = ((static_cast<unsigned char>(c[0]) & 0x0F) << 12) |
             ((static_cast<unsigned char>(c[1]) & 0x3F) << 6) |
             (static_cast<unsigned char>(c[2]) & 0x3F);
    }
    if (code >= 0x30A1 && code <= 0x30F6) {
      code -= 0x60;
      std::string h;
      h += static_cast<char>(0xE0 | (code >> 12));
      h += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
      h += static_cast<char>(0x80 | (code & 0x3F));
      hira.push_back(h);
    } else {
      hira.push_back(c);
    }
  }
  std::string out;
  bool geminate = false;
  for (size_t i = 0; i < hira.size(); ++i) {
    const std::string& c = hira[i];
    if (c == "っ") {
      geminate = true;
      continue;
    }
    std::string unit;
    if (c == "ー") {
      unit = "-";
    } else if (c == "ん") {
      const bool vowel_next =
          i + 1 < hira.size() &&
          (kMap->count(hira[i + 1]) != 0 || kYoonBase.count(hira[i + 1]) != 0) &&
          ((*kMap).at(hira[i + 1]).empty() ||
           std::string("aiueoyn").find((*kMap).at(hira[i + 1])[0]) !=
               std::string::npos);
      unit = (i + 1 == hira.size() || vowel_next) ? "nn" : "n";
    } else if (i + 1 < hira.size() && kYoonBase.count(c) != 0 &&
               kYoon.count(hira[i + 1]) != 0) {
      unit = kYoonBase.at(c) + kYoon.at(hira[i + 1]);
      ++i;
    } else {
      const auto it = kMap->find(c);
      if (it == kMap->end()) return "";
      unit = it->second;
    }
    if (geminate) {
      if (unit.empty() || unit[0] == 'n' || unit[0] == '-') return "";
      out += unit[0];
      geminate = false;
    }
    out += unit;
  }
  if (geminate) return "";
  return out;
}

int TypoDistance(absl::string_view typed, absl::string_view word, int limit) {
  const int n = static_cast<int>(typed.size());
  const int m = static_cast<int>(word.size());
  if (std::abs(n - m) * 2 > limit) return limit + 1;
  constexpr int kIndel = 2, kNear = 2, kFar = 4, kSwap = 2;
  std::vector<std::vector<int>> d(n + 1, std::vector<int>(m + 1, 0));
  for (int i = 0; i <= n; ++i) d[i][0] = i * kIndel;
  for (int j = 0; j <= m; ++j) d[0][j] = j * kIndel;
  for (int i = 1; i <= n; ++i) {
    for (int j = 1; j <= m; ++j) {
      const char a = typed[i - 1], b = word[j - 1];
      int sub = d[i - 1][j - 1];
      if (a != b) sub += KeysAdjacent(a, b) ? kNear : kFar;
      int best = std::min({sub, d[i - 1][j] + kIndel, d[i][j - 1] + kIndel});
      if (i > 1 && j > 1 && a == word[j - 2] && typed[i - 2] == b && a != b) {
        best = std::min(best, d[i - 2][j - 2] + kSwap);
      }
      d[i][j] = best;
    }
  }
  return d[n][m];
}

std::vector<std::string> TypoRomajiOf(absl::string_view value) {
  std::vector<std::string> out;
  for (const NormalizedTypo& row : NormalizedLexicon()) {
    if (absl::string_view(row.value) == value) out.push_back(row.typing);
  }
  return out;
}

bool TypoLearned::Record(absl::string_view typed, absl::string_view value) {
  const std::string key = NormalizeRomaji(typed);
  if (!IsLowerAlpha(key) || key.size() < 3 || key.size() > 24) return false;
  // Any word the user committed after the slip (the rewriter only calls this
  // for a near miss of the committed reading), not only the built-in list.
  if (value.empty() || value.size() > 96 ||
      value.find_first_of("\t\r\n") != absl::string_view::npos) {
    return false;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  if (pairs_.size() >= kMaxPairs && pairs_.find(key) == pairs_.end()) {
    return false;
  }
  int& count = pairs_[key][std::string(value)];
  const bool first = count == 0;
  count = std::min(count + 1, 99);
  dirty_ = true;
  return first;
}

std::vector<std::string> TypoLearned::Lookup(absl::string_view typed) const {
  std::vector<std::pair<int, std::string>> found;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = pairs_.find(NormalizeRomaji(typed));
    if (it == pairs_.end()) return {};
    for (const auto& [value, count] : it->second) {
      found.push_back({-count, value});
    }
  }
  std::sort(found.begin(), found.end());
  std::vector<std::string> out;
  for (auto& f : found) out.push_back(std::move(f.second));
  return out;
}

size_t TypoLearned::size() const {
  std::lock_guard<std::mutex> lock(mutex_);
  size_t n = 0;
  for (const auto& [key, values] : pairs_) n += values.size();
  return n;
}

std::string TypoLearned::Serialize() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::string out =
      "# sakiyomi: typing slips you corrected (typed romaji, word, times).\n"
      "# Only words of the built-in list are kept. Delete this file to forget.\n";
  for (const auto& [key, values] : pairs_) {
    for (const auto& [value, count] : values) {
      absl::StrAppend(&out, key, "\t", value, "\t", count, "\n");
    }
  }
  return out;
}

size_t TypoLearned::Load(absl::string_view tsv) {
  std::lock_guard<std::mutex> lock(mutex_);
  pairs_.clear();
  size_t n = 0;
  ForEachLine(tsv, [&](absl::string_view line) {
    const auto f = SplitTabs(line);
    int64_t count = 0;
    if (f.size() != 3 || !IsLowerAlpha(f[0]) || !ParseInt(f[2], &count) ||
        count < 1 || count > 99 || pairs_.size() >= kMaxPairs) {
      return;
    }
    bool known = false;
    for (const TypoRow& row : kTypoWords) {
      if (absl::string_view(row.value) == f[1]) known = true;
    }
    if (!known) return;
    pairs_[std::string(f[0])][std::string(f[1])] = static_cast<int>(count);
    ++n;
  });
  dirty_ = false;
  return n;
}

void TypoLearned::Clear() {
  std::lock_guard<std::mutex> lock(mutex_);
  pairs_.clear();
  dirty_ = false;
}

// static
TypoLearned& TypoLearned::Global() {
  static TypoLearned* instance = new TypoLearned();
  return *instance;
}

// static
void TypoLearned::SetPersistenceEnabled(bool enabled) {
  FileState& f = TypoFileState();
  std::lock_guard<std::mutex> lock(f.mutex);
  f.persist = enabled;
}

// static
void TypoLearned::MaybeLoadFile() {
  FileState& f = TypoFileState();
  std::lock_guard<std::mutex> lock(f.mutex);
  if (!f.persist) return;
  const int64_t now = Now();
  if (f.last_check != 0 && now - f.last_check < kCheckIntervalSeconds) return;
  f.last_check = now;
  std::string contents;
  bool deleted = false;
  if (ReadIfChanged(kTypoFile, &f.watch, &contents, &deleted)) {
    Global().Load(contents);
  } else if (deleted) {
    Global().Clear();
  }
}

// static
void TypoLearned::FlushIfDue(int64_t now, bool force) {
  FileState& f = TypoFileState();
  std::lock_guard<std::mutex> lock(f.mutex);
  if (!f.persist) return;
  TypoLearned& g = Global();
  bool dirty;
  {
    std::lock_guard<std::mutex> inner(g.mutex_);
    dirty = g.dirty_;
  }
  if (!dirty) return;
  if (!force && f.last_flush != 0 && now - f.last_flush < kFlushIntervalSeconds) {
    return;
  }
  f.last_flush = now;
  WriteFileAndWatch(kTypoFile, g.Serialize(), &f.watch);
  std::lock_guard<std::mutex> inner(g.mutex_);
  g.dirty_ = false;
}

std::vector<TypoSuggestion> SuggestTypos(const TypoRequest& request,
                                         const TypoLearned& learned) {
  std::vector<TypoSuggestion> out;
  std::string lower;
  for (char c : request.raw) {
    lower += (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
  }
  if (!IsLowerAlpha(lower) || lower.size() < 4 || lower.size() > 24 ||
      request.max_results == 0) {
    return out;
  }
  const std::string typed = NormalizeRomaji(lower);
  const auto add = [&](const std::string& value, int cost, bool is_learned) {
    for (const TypoSuggestion& s : out) {
      if (s.value == value) return;
    }
    out.push_back({value, cost, is_learned});
  };
  // 1. What the user corrected before.
  for (const std::string& value : learned.Lookup(typed)) add(value, 0, true);

  // 2. The lexicon: one slip for short typings, two from 5 letters on.
  const int limit = typed.size() >= 5 ? 4 : 2;
  struct Hit {
    int cost;
    size_t order;
    const char* value;
  };
  std::vector<Hit> hits;
  const std::vector<NormalizedTypo>& lexicon = NormalizedLexicon();
  for (size_t i = 0; i < lexicon.size(); ++i) {
    const int cost = TypoDistance(typed, lexicon[i].typing, limit);
    if (cost == 0 || cost > limit) continue;  // 0: typed correctly
    hits.push_back({cost, i, lexicon[i].value});
  }
  // A correct typing of some word means nothing was mistyped.
  for (const NormalizedTypo& row : lexicon) {
    if (row.typing == typed && out.empty()) return out;
  }
  std::sort(hits.begin(), hits.end(), [&](const Hit& a, const Hit& b) {
    if (a.cost != b.cost) return a.cost < b.cost;
    return a.order < b.order;
  });
  for (const Hit& hit : hits) {
    const std::string value = hit.value;
    bool in_context = request.preceding.find(value) != std::string::npos;
    for (const std::string& topic : request.topic_words) {
      if (topic == value) in_context = true;
    }
    if (!request.has_leftover && !in_context) continue;
    add(value, hit.cost, false);
  }
  // Learned pairs first, then by cost; at most `max_results`.
  std::stable_sort(out.begin(), out.end(),
                   [](const TypoSuggestion& a, const TypoSuggestion& b) {
                     if (a.learned != b.learned) return a.learned;
                     return a.cost < b.cost;
                   });
  if (out.size() > request.max_results) out.resize(request.max_results);
  return out;
}

namespace {
std::mutex& LearnedNoticeMutex() {
  static std::mutex* m = new std::mutex();
  return *m;
}
std::string& LearnedNoticeText() {
  static std::string* t = new std::string();
  return *t;
}
}  // namespace

void SetLearnedNotice(absl::string_view text) {
  std::lock_guard<std::mutex> lock(LearnedNoticeMutex());
  LearnedNoticeText().assign(text.data(), text.size());
}

std::string TakeLearnedNotice() {
  std::lock_guard<std::mutex> lock(LearnedNoticeMutex());
  std::string out;
  out.swap(LearnedNoticeText());
  return out;
}

bool LooksLikeSecret(absl::string_view text) {
  if (text.size() < 8) return false;
  if (absl::StartsWith(text, "http://") || absl::StartsWith(text, "https://") ||
      absl::StartsWith(text, "www.")) {
    return false;
  }
  bool lower = false, upper = false, digit = false, symbol = false;
  size_t at = 0;
  for (const char c : text) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (u >= 0x80 || u <= ' ') return false;  // Japanese or blanks: prose
    if (c >= 'a' && c <= 'z') {
      lower = true;
    } else if (c >= 'A' && c <= 'Z') {
      upper = true;
    } else if (c >= '0' && c <= '9') {
      digit = true;
    } else {
      symbol = true;
      if (c == '@') ++at;
    }
  }
  // name@example.com
  if (at == 1 && text.find('.') != absl::string_view::npos && !upper &&
      !digit) {
    return false;
  }
  const int classes = lower + upper + digit + symbol;
  return (lower || upper) && (digit || symbol) && classes >= 2;
}


// ---------------------------------------------------------------------------
// TypoFix
namespace {

constexpr absl::string_view kTypoFixFile = "typo_fix_rejected.tsv";

constexpr absl::string_view kTypoFixPhrases[] = {
    "ありがとうございます", "ありがとうございました",
    "よろしくおねがいします", "よろしくおねがいいたします",
    "おつかれさまです", "おつかれさまでした",
    "おせわになっております", "おせわになります",
    "もうしわけございません", "もうしわけありません",
    "おまたせしました", "おまたせいたしました",
    "おはようございます", "おめでとうございます",
    "ごれんらくありがとうございます", "ごかくにんください",
    "ごかくにんをおねがいします", "ごたいおうありがとうございます",
    "ごそうだんさせてください", "おしらせいたします",
    "おねがいいたします", "おねがいできますでしょうか",
    "いかがでしょうか", "よろしいでしょうか", "だいじょうぶです",
    "かしこまりました", "しょうちいたしました", "しょうちしました",
    "おおくりします", "おくりいたします", "おそれいりますが",
    "おいそがしいところ", "おいそがしいなか", "ごえんりょなく",
    "ごあんないいたします", "おりかえしごれんらくいたします",
    "たいへんおせわになっております", "ひきつづきよろしくおねがいします",
    "こちらこそありがとうございます", "さきほどはありがとうございました",
    "ほんじつはありがとうございました", "ごちそうさまでした",
    "おやすみなさい", "おげんきですか", "おひさしぶりです",
    "ごぶさたしております", "おねがいもうしあげます",
    "ごれんらくをおまちしております", "おまちしております",
    "しつれいいたします", "しつれいします", "ごくろうさまです",
    "ごくろうさまでした", "おじゃまします", "おじゃましました",
    "ごめんなさい", "ふつつかものですが", "よろしくおねがいもうしあげます",
};

struct TypoFixState {
  std::mutex mutex;
  std::set<std::string> rejected;  // "from\tto"
  bool dirty = false;
};
TypoFixState& TypoFixData() {
  static TypoFixState* s = new TypoFixState();
  return *s;
}
FileState& TypoFixFileState() {
  static FileState* s = new FileState();
  return *s;
}

// Exactly one edit apart (not zero).
bool OneSlipApart(const std::vector<std::string>& a,
                  const std::vector<std::string>& b) {
  if (a == b) return false;
  const size_t na = a.size();
  const size_t nb = b.size();
  if (na == nb) {
    size_t first = 0;
    while (first < na && a[first] == b[first]) ++first;
    size_t last = na;
    while (last > first && a[last - 1] == b[last - 1]) --last;
    if (last - first == 1) return true;  // substitution
    return last - first == 2 && a[first] == b[first + 1] &&
           a[first + 1] == b[first];  // transposition
  }
  if (na + 1 != nb && nb + 1 != na) return false;
  const std::vector<std::string>& shorter = na < nb ? a : b;
  const std::vector<std::string>& longer = na < nb ? b : a;
  size_t i = 0;
  while (i < shorter.size() && shorter[i] == longer[i]) ++i;
  for (size_t k = i; k < shorter.size(); ++k) {
    if (shorter[k] != longer[k + 1]) return false;
  }
  return true;
}

}  // namespace

// static
bool TypoFix::Find(absl::string_view reading, TypoFixResult* out) {
  if (reading.size() < 21 || reading.size() > 120) return false;  // 7+ chars
  const std::vector<std::string> typed = Util::SplitStringToUtf8Chars(reading);
  if (typed.size() < 7) return false;
  for (const std::string& ch : typed) {
    // Hiragana (and the prolonged sound mark) only.
    const unsigned char b0 = static_cast<unsigned char>(ch[0]);
    if (ch.size() != 3 || b0 != 0xE3) return false;
    const unsigned char b1 = static_cast<unsigned char>(ch[1]);
    if (!(b1 == 0x81 || b1 == 0x82)) return false;
  }
  for (const absl::string_view phrase : kTypoFixPhrases) {
    if (phrase == reading) return false;  // a phrase itself
  }
  for (const absl::string_view phrase : kTypoFixPhrases) {
    const std::vector<std::string> target = Util::SplitStringToUtf8Chars(phrase);
    if (target.size() < 7 || typed.size() + 1 < target.size() ||
        typed.size() > target.size() + 1) {
      continue;
    }
    // Still ends like the phrase: half-typed longer phrases are left alone.
    if (typed[typed.size() - 1] != target[target.size() - 1] ||
        typed[typed.size() - 2] != target[target.size() - 2]) {
      continue;
    }
    if (OneSlipApart(typed, target)) {
      out->from = std::string(reading);
      out->to = std::string(phrase);
      return true;
    }
  }
  return false;
}

// static
bool TypoFix::IsRejected(const TypoFixResult& fix) {
  TypoFixState& s = TypoFixData();
  std::lock_guard<std::mutex> lock(s.mutex);
  return s.rejected.count(fix.from + "\t" + fix.to) > 0;
}

// static
void TypoFix::Reject(const TypoFixResult& fix) {
  TypoFixState& s = TypoFixData();
  std::lock_guard<std::mutex> lock(s.mutex);
  if (s.rejected.size() >= 500) return;
  if (s.rejected.insert(fix.from + "\t" + fix.to).second) s.dirty = true;
}

// static
size_t TypoFix::Load(absl::string_view tsv) {
  TypoFixState& s = TypoFixData();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.rejected.clear();
  ForEachLine(tsv, [&](absl::string_view line) {
    const auto f = SplitTabs(line);
    if (f.size() != 2 || f[0].empty() || f[1].empty() ||
        s.rejected.size() >= 500) {
      return;
    }
    s.rejected.insert(std::string(f[0]) + "\t" + std::string(f[1]));
  });
  s.dirty = false;
  return s.rejected.size();
}

// static
std::string TypoFix::Serialize() {
  TypoFixState& s = TypoFixData();
  std::lock_guard<std::mutex> lock(s.mutex);
  std::string out =
      "# sakiyomi: automatic typo corrections that you took back (typed, "
      "phrase).\n# They are never applied again. Delete this file to forget.\n";
  for (const std::string& pair : s.rejected) absl::StrAppend(&out, pair, "\n");
  return out;
}

// static
void TypoFix::Clear() {
  TypoFixState& s = TypoFixData();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.rejected.clear();
  s.dirty = false;
}

// static
void TypoFix::SetPersistenceEnabled(bool enabled) {
  FileState& f = TypoFixFileState();
  std::lock_guard<std::mutex> lock(f.mutex);
  f.persist = enabled;
}

// static
void TypoFix::MaybeLoadFile() {
  FileState& f = TypoFixFileState();
  std::lock_guard<std::mutex> lock(f.mutex);
  if (!f.persist) return;
  const int64_t now = Now();
  if (f.last_check != 0 && now - f.last_check < kCheckIntervalSeconds) return;
  f.last_check = now;
  std::string contents;
  bool deleted = false;
  if (ReadIfChanged(kTypoFixFile, &f.watch, &contents, &deleted)) {
    Load(contents);
  } else if (deleted) {
    Clear();
  }
}

// static
void TypoFix::FlushIfDue(int64_t now, bool force) {
  FileState& f = TypoFixFileState();
  std::lock_guard<std::mutex> lock(f.mutex);
  if (!f.persist) return;
  bool dirty;
  {
    TypoFixState& s = TypoFixData();
    std::lock_guard<std::mutex> inner(s.mutex);
    dirty = s.dirty;
  }
  if (!dirty) return;
  if (!force && f.last_flush != 0 && now - f.last_flush < kFlushIntervalSeconds) {
    return;
  }
  f.last_flush = now;
  WriteFileAndWatch(kTypoFixFile, Serialize(), &f.watch);
  TypoFixState& s = TypoFixData();
  std::lock_guard<std::mutex> inner(s.mutex);
  s.dirty = false;
}

}  // namespace mozc::prediction
