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


#include "prediction/continuation_user.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <map>
#include <mutex>  // NOLINT
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "absl/time/time.h"
#include "base/clock.h"
#include "base/file_util.h"
#include "base/system_util.h"

namespace mozc::prediction {
namespace {

constexpr size_t kMaxLearnedRows = 2000;
constexpr size_t kMaxRecentShown = 40;
constexpr int64_t kFlushIntervalSeconds = 30;
constexpr int64_t kCheckIntervalSeconds = 60;
// The commit counter is written only every this many commits.
constexpr int64_t kCommitFlushStep = 25;
constexpr absl::string_view kSuppressFile = "continuation_suppress.tsv";
constexpr absl::string_view kLearnedFile = "continuation_learned.tsv";

struct Learned {
  int weight = 0;
  int ignored = 0;  // displays in a row without being chosen
  int chosen = 0;
};

using LearnedKey = std::pair<std::string, std::string>;  // (context, word)

struct Watch {
  uint64_t stamp = 0;
  bool loaded = false;
};

struct State {
  std::mutex mutex;
  std::set<std::string> suppressed;
  std::map<LearnedKey, Learned> learned;
  std::map<std::string, int> chosen_total;
  int64_t commits = 0;

  bool has_shown = false;
  std::string shown_context;
  std::vector<std::string> shown_words;
  int64_t shown_time = 0;
  std::deque<std::string> recent_shown;

  bool dirty_suppress = false;
  bool dirty_learned = false;
  int64_t last_flush = 0;
  bool persist = true;

  int64_t last_check = 0;
  Watch suppress_watch;
  Watch learned_watch;
};

State& S() {
  static State* state = new State();
  return *state;
}

int64_t Now() { return absl::ToUnixSeconds(Clock::GetAbslTime()); }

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

// Calls `f(line)` for each non-empty, non-comment line.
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

int ClampWeight(int w) {
  return std::max(ContinuationUser::kMinWeight,
                  std::min(ContinuationUser::kMaxWeight, w));
}

std::string SuppressDataLocked(const State& s) {
  std::string out =
      "# sakiyomi: words you told the IME to stop suggesting after a "
      "word.\n# One word per line. Delete a line (or this file) to get the "
      "word back.\n";
  for (const std::string& w : s.suppressed) absl::StrAppend(&out, w, "\n");
  return out;
}

std::string LearnedDataLocked(const State& s) {
  std::string out =
      "# sakiyomi: what the IME learned from your choices. Delete this "
      "file to reset.\n"
      "# meta<TAB>commits<TAB>number of commits (statistics only)\n"
      "# learn<TAB>after-word<TAB>suggested word<TAB>weight<TAB>ignored in a "
      "row<TAB>chosen\n"
      "# weight above 0: you chose it. At or below -2 it is not suggested "
      "any more.\n";
  absl::StrAppend(&out, "meta\tcommits\t", s.commits, "\n");
  for (const auto& [key, v] : s.learned) {
    if (v.weight == 0 && v.ignored == 0 && v.chosen == 0) continue;
    absl::StrAppend(&out, "learn\t", key.first, "\t", key.second, "\t",
                    v.weight, "\t", v.ignored, "\t", v.chosen, "\n");
  }
  return out;
}

size_t SetSuppressLocked(State& s, absl::string_view tsv) {
  std::set<std::string> words;
  ForEachLine(tsv, [&](absl::string_view line) {
    const size_t tab = line.find('\t');
    absl::string_view w = line.substr(0, tab);
    while (!w.empty() && w.back() == ' ') w.remove_suffix(1);
    if (!w.empty()) words.insert(std::string(w));
  });
  s.suppressed = std::move(words);
  return s.suppressed.size();
}

size_t SetLearnedLocked(State& s, absl::string_view tsv) {
  std::map<LearnedKey, Learned> learned;
  std::map<std::string, int> chosen_total;
  int64_t commits = 0;
  size_t count = 0;
  ForEachLine(tsv, [&](absl::string_view line) {
    const std::vector<absl::string_view> f = SplitTabs(line);
    if (f.size() == 3 && f[0] == "meta" && f[1] == "commits") {
      commits = std::max<int64_t>(
          0, std::atoll(std::string(f[2]).c_str()));
    } else if (f.size() == 6 && f[0] == "learn" && !f[2].empty()) {
      if (learned.size() >= kMaxLearnedRows) return;
      Learned v;
      v.weight = ClampWeight(std::atoi(std::string(f[3]).c_str()));
      v.ignored = std::max(0, std::atoi(std::string(f[4]).c_str()));
      v.chosen = std::max(0, std::atoi(std::string(f[5]).c_str()));
      learned[{std::string(f[1]), std::string(f[2])}] = v;
      if (v.chosen > 0) chosen_total[std::string(f[2])] += v.chosen;
      ++count;
    }
  });
  s.learned = std::move(learned);
  s.chosen_total = std::move(chosen_total);
  s.commits = commits;
  return count;
}

bool WasShownLocked(const State& s, absl::string_view word) {
  if (std::find(s.shown_words.begin(), s.shown_words.end(), word) !=
      s.shown_words.end()) {
    return true;
  }
  return std::find(s.recent_shown.begin(), s.recent_shown.end(), word) !=
         s.recent_shown.end();
}

void WriteFile(absl::string_view name, const std::string& data, Watch* watch) {
  const std::string path = PathOf(name);
  if (!FileUtil::SetContents(path, data).ok()) return;
  const auto stamp = FileUtil::GetModificationTime(path);
  if (stamp.ok()) {
    watch->stamp = *stamp;
    watch->loaded = true;
  }
}

}  // namespace

// ---- suppression ----

// static
bool ContinuationUser::IsVulgar(absl::string_view word) {
  static constexpr absl::string_view kVulgar[] = {
      "まんこ", "マンコ", "ちんこ", "チンコ", "ちんぽ", "チンポ", "ちんぼ",
      "うんこ", "ウンコ", "うんち", "ウンチ", "おっぱい", "オッパイ",
      "ちんちん", "チンチン", "まんまん", "ファック", "セックス", "オナニー",
      "万子", "萬子", "珍子", "漫湖", "金玉", "キンタマ", "乳首", "チクビ",
  };
  for (const absl::string_view v : kVulgar) {
    if (word.find(v) != absl::string_view::npos) return true;
  }
  return false;
}

// static
bool ContinuationUser::IsSuppressed(absl::string_view word) {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mutex);
  return !s.suppressed.empty() &&
         s.suppressed.find(std::string(word)) != s.suppressed.end();
}

// static
size_t ContinuationUser::SetSuppressData(absl::string_view tsv) {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mutex);
  return SetSuppressLocked(s, tsv);
}

// static
std::string ContinuationUser::SuppressData() {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mutex);
  return SuppressDataLocked(s);
}

// static
size_t ContinuationUser::SuppressSize() {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mutex);
  return s.suppressed.size();
}

// static
void ContinuationUser::Suppress(absl::string_view word) {
  if (word.empty()) return;
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mutex);
  if (s.suppressed.insert(std::string(word)).second) s.dirty_suppress = true;
}

// static
bool ContinuationUser::SuppressIfShown(absl::string_view word) {
  if (word.empty()) return false;
  {
    State& s = S();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!WasShownLocked(s, word)) return false;
    if (s.suppressed.insert(std::string(word)).second) s.dirty_suppress = true;
  }
  FlushIfDue(Now(), /*force=*/true);
  return true;
}

// ---- learning ----

// static
int ContinuationUser::LearnedWeight(absl::string_view context,
                                    absl::string_view word) {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mutex);
  if (s.learned.empty()) return 0;
  const auto it = s.learned.find({std::string(context), std::string(word)});
  return it == s.learned.end() ? 0 : it->second.weight;
}

// static
bool ContinuationUser::IsHidden(absl::string_view context,
                                absl::string_view word) {
  return LearnedWeight(context, word) <= kHideWeight;
}

// static
bool ContinuationUser::IsChosenWord(absl::string_view word) {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mutex);
  return !s.chosen_total.empty() &&
         s.chosen_total.find(std::string(word)) != s.chosen_total.end();
}

// static
void ContinuationUser::NoteShown(absl::string_view context,
                                 const std::vector<std::string>& words,
                                 int64_t now) {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.has_shown = !words.empty();
  s.shown_context = std::string(context);
  s.shown_words = words;
  s.shown_time = now;
  for (const std::string& w : words) {
    const auto it = std::find(s.recent_shown.begin(), s.recent_shown.end(), w);
    if (it != s.recent_shown.end()) s.recent_shown.erase(it);
    s.recent_shown.push_back(w);
    if (s.recent_shown.size() > kMaxRecentShown) s.recent_shown.pop_front();
  }
}

// static
void ContinuationUser::NoteCommit(const std::vector<std::string>& values,
                                  int64_t now) {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mutex);
  ++s.commits;
  if (s.commits % kCommitFlushStep == 0) s.dirty_learned = true;
  if (!s.has_shown) return;
  s.has_shown = false;
  if (now - s.shown_time > kShownExpireSeconds) return;
  for (const std::string& word : s.shown_words) {
    const bool chosen =
        std::find(values.begin(), values.end(), word) != values.end();
    const LearnedKey key(s.shown_context, word);
    auto it = s.learned.find(key);
    if (it == s.learned.end()) {
      if (s.learned.size() >= kMaxLearnedRows) {
        // Make room: forget rows that carry no information.
        for (auto e = s.learned.begin(); e != s.learned.end();) {
          if (e->second.weight == 0 && e->second.chosen == 0) {
            e = s.learned.erase(e);
          } else {
            ++e;
          }
        }
        if (s.learned.size() >= kMaxLearnedRows) continue;
      }
      it = s.learned.emplace(key, Learned()).first;
    }
    Learned& v = it->second;
    if (chosen) {
      v.weight = ClampWeight(v.weight + kChosenGain);
      v.ignored = 0;
      ++v.chosen;
      ++s.chosen_total[word];
    } else {
      ++v.ignored;
      if (v.ignored >= kIgnoreStreak) v.weight = ClampWeight(v.weight - 1);
    }
    s.dirty_learned = true;
  }
}

// static
bool ContinuationUser::WasShownRecently(absl::string_view word) {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mutex);
  return WasShownLocked(s, word);
}

// static
size_t ContinuationUser::SetLearnedData(absl::string_view tsv) {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mutex);
  return SetLearnedLocked(s, tsv);
}

// static
std::string ContinuationUser::LearnedData() {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mutex);
  return LearnedDataLocked(s);
}

// static
size_t ContinuationUser::LearnedSize() {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mutex);
  return s.learned.size();
}

// ---- commits ----

// static
int64_t ContinuationUser::CommitCount() {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mutex);
  return s.commits;
}

// static
void ContinuationUser::SetCommitCount(int64_t count) {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.commits = std::max<int64_t>(0, count);
}

// ---- files ----

// static
void ContinuationUser::MaybeLoad() {
  State& s = S();
  const int64_t now = Now();
  std::lock_guard<std::mutex> lock(s.mutex);
  if (s.last_check != 0 && now - s.last_check < kCheckIntervalSeconds) return;
  s.last_check = now;

  {
    const std::string path = PathOf(kSuppressFile);
    const auto stamp = FileUtil::GetModificationTime(path);
    if (!stamp.ok()) {
      if (s.suppress_watch.loaded) {
        s.suppressed.clear();
        s.dirty_suppress = false;
        s.suppress_watch.loaded = false;
      }
    } else if (!s.suppress_watch.loaded || *stamp != s.suppress_watch.stamp) {
      const auto contents = FileUtil::GetContents(path);
      if (contents.ok()) {
        SetSuppressLocked(s, *contents);
        s.suppress_watch.stamp = *stamp;
        s.suppress_watch.loaded = true;
      }
    }
  }
  {
    const std::string path = PathOf(kLearnedFile);
    const auto stamp = FileUtil::GetModificationTime(path);
    if (!stamp.ok()) {
      if (s.learned_watch.loaded) {
        // The file was deleted: that is the reset.
        s.learned.clear();
        s.chosen_total.clear();
        s.commits = 0;
        s.dirty_learned = false;
        s.learned_watch.loaded = false;
      }
    } else if (!s.learned_watch.loaded || *stamp != s.learned_watch.stamp) {
      const auto contents = FileUtil::GetContents(path);
      if (contents.ok()) {
        SetLearnedLocked(s, *contents);
        s.learned_watch.stamp = *stamp;
        s.learned_watch.loaded = true;
      }
    }
  }
}

// static
void ContinuationUser::FlushIfDue(int64_t now, bool force) {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mutex);
  if (!s.persist) return;
  if (!s.dirty_suppress && !s.dirty_learned) return;
  if (!force && s.last_flush != 0 && now - s.last_flush < kFlushIntervalSeconds) {
    return;
  }
  s.last_flush = now;
  if (s.dirty_suppress) {
    WriteFile(kSuppressFile, SuppressDataLocked(s), &s.suppress_watch);
    s.dirty_suppress = false;
  }
  if (s.dirty_learned) {
    WriteFile(kLearnedFile, LearnedDataLocked(s), &s.learned_watch);
    s.dirty_learned = false;
  }
}

// static
void ContinuationUser::SetPersistenceEnabled(bool enabled) {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.persist = enabled;
}

// static
void ContinuationUser::ClearAll() {
  State& s = S();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.suppressed.clear();
  s.learned.clear();
  s.chosen_total.clear();
  s.commits = 0;
  s.has_shown = false;
  s.shown_words.clear();
  s.recent_shown.clear();
  s.dirty_suppress = false;
  s.dirty_learned = false;
  s.last_flush = 0;
  s.last_check = 0;
  s.suppress_watch = Watch();
  s.learned_watch = Watch();
}

}  // namespace mozc::prediction
