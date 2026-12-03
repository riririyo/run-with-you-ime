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


#include "prediction/app_tone.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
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

struct KeyTone {
  const char* key;
  const char* tone;
};

constexpr KeyTone kApps[] = {
#include "data/continuation/app_tone_apps.inc"
};

constexpr KeyTone kTitles[] = {
#include "data/continuation/app_tone_titles.inc"
};

struct WordRow {
  const char* tone;
  const char* position;
  const char* word;
  int score;
};

constexpr WordRow kWords[] = {
#include "data/continuation/tone_words.inc"
};

std::string AsciiLower(absl::string_view s) {
  std::string out(s);
  for (char& c : out) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return out;
}

bool IsAsciiAlnum(char c) {
  return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

bool IsAsciiKeyword(absl::string_view keyword) {
  for (char c : keyword) {
    if (static_cast<unsigned char>(c) >= 0x80) return false;
  }
  return !keyword.empty();
}

// `title` is already lower case. Keywords made of ASCII characters must not
// be glued to other ASCII letters / digits ("line" does not match "online").
bool TitleHasKeyword(absl::string_view title, absl::string_view keyword) {
  if (keyword.empty()) return false;
  const bool whole_word = IsAsciiKeyword(keyword);
  size_t pos = 0;
  while ((pos = title.find(keyword, pos)) != absl::string_view::npos) {
    if (!whole_word) return true;
    // The boundary is only checked on a side where the keyword itself starts /
    // ends with a letter or digit (" / x" and "- youtube" may follow letters).
    const bool left_ok = pos == 0 || !IsAsciiAlnum(keyword.front()) ||
                         !IsAsciiAlnum(title[pos - 1]);
    const size_t end = pos + keyword.size();
    const bool right_ok = end >= title.size() || !IsAsciiAlnum(keyword.back()) ||
                          !IsAsciiAlnum(title[end]);
    if (left_ok && right_ok) return true;
    ++pos;
  }
  return false;
}

struct UserData {
  std::mutex mutex;
  std::map<std::string, Tone> apps;
  std::vector<std::pair<std::string, Tone>> titles;
  std::vector<std::pair<Tone, std::pair<std::string, int>>> words;
  std::set<std::string> off;
  size_t size = 0;
};

UserData& User() {
  static UserData* data = new UserData();
  return *data;
}

Tone ToneOrDefault(const char* name) {
  Tone tone = Tone::kDefault;
  AppTone::ParseTone(name, &tone);
  return tone;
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

absl::string_view Trim(absl::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\r')) {
    s.remove_prefix(1);
  }
  while (!s.empty() && (s.back() == ' ' || s.back() == '\r')) {
    s.remove_suffix(1);
  }
  return s;
}

}  // namespace

// static
bool AppTone::ParseTone(absl::string_view name, Tone* tone) {
  const std::string n = AsciiLower(Trim(name));
  if (n == "polite" || n == "ていねい" || n == "丁寧") {
    *tone = Tone::kPolite;
  } else if (n == "casual" || n == "くだけた") {
    *tone = Tone::kCasual;
  } else if (n == "instruction" || n == "指示" || n == "指示文") {
    *tone = Tone::kInstruction;
  } else if (n == "default" || n == "ふつう" || n == "既定") {
    *tone = Tone::kDefault;
  } else {
    return false;
  }
  return true;
}

// static
const char* AppTone::ToneName(Tone tone) {
  switch (tone) {
    case Tone::kPolite:
      return "polite";
    case Tone::kCasual:
      return "casual";
    case Tone::kInstruction:
      return "instruction";
    case Tone::kDefault:
      break;
  }
  return "default";
}

// static
std::string AppTone::NormalizeExeName(absl::string_view exe_name) {
  const size_t slash = exe_name.find_last_of("/\\");
  if (slash != absl::string_view::npos) exe_name.remove_prefix(slash + 1);
  return AsciiLower(Trim(exe_name));
}

// static
Tone AppTone::Resolve(absl::string_view exe_name,
                      absl::string_view window_title) {
  const std::string exe = NormalizeExeName(exe_name);
  UserData& user = User();
  std::string title;
  if (!window_title.empty()) title = AsciiLower(window_title);
  {
    std::lock_guard<std::mutex> lock(user.mutex);
    if (!exe.empty()) {
      const auto it = user.apps.find(exe);
      if (it != user.apps.end()) return it->second;
    }
  }
  if (!exe.empty()) {
    for (const KeyTone& row : kApps) {
      if (exe == row.key) return ToneOrDefault(row.tone);
    }
  }
  if (title.empty()) return Tone::kDefault;
  {
    std::lock_guard<std::mutex> lock(user.mutex);
    for (const auto& [keyword, tone] : user.titles) {
      if (TitleHasKeyword(title, keyword)) return tone;
    }
  }
  for (const KeyTone& row : kTitles) {
    if (TitleHasKeyword(title, row.key)) return ToneOrDefault(row.tone);
  }
  return Tone::kDefault;
}

// static
std::vector<std::pair<std::string, int>> AppTone::Words(Tone tone,
                                                         bool closed) {
  std::vector<std::pair<std::string, int>> out;
  if (tone == Tone::kDefault) return out;
  const char* want = closed ? "closed" : "open";
  for (const WordRow& row : kWords) {
    if (ToneOrDefault(row.tone) != tone) continue;
    const std::string position = row.position;
    if (position != "any" && position != want) continue;
    out.emplace_back(row.word, row.score);
  }
  {
    UserData& user = User();
    std::lock_guard<std::mutex> lock(user.mutex);
    for (const auto& [t, word_score] : user.words) {
      if (t != tone) continue;
      bool found = false;
      for (auto& entry : out) {
        if (entry.first == word_score.first) {
          entry.second = std::max(entry.second, word_score.second);
          found = true;
          break;
        }
      }
      if (!found) out.push_back(word_score);
    }
  }
  std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
    return a.second > b.second;
  });
  return out;
}

// static
size_t AppTone::SetUserData(absl::string_view tsv) {
  std::map<std::string, Tone> apps;
  std::vector<std::pair<std::string, Tone>> titles;
  std::vector<std::pair<Tone, std::pair<std::string, int>>> words;
  std::set<std::string> off;
  size_t count = 0;
  while (!tsv.empty()) {
    const size_t eol = tsv.find('\n');
    absl::string_view line = tsv.substr(0, eol);
    tsv.remove_prefix(eol == absl::string_view::npos ? tsv.size() : eol + 1);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    if (line.empty() || line.front() == '#') continue;
    const std::vector<absl::string_view> f = SplitTabs(line);
    Tone tone = Tone::kDefault;
    if (f.size() == 3 && f[0] == "app") {
      const std::string exe = NormalizeExeName(f[1]);
      if (exe.empty() || !ParseTone(f[2], &tone)) continue;
      apps[exe] = tone;
      ++count;
    } else if (f.size() == 3 && f[0] == "title") {
      const std::string keyword = AsciiLower(Trim(f[1]));
      if (keyword.empty() || !ParseTone(f[2], &tone)) continue;
      titles.emplace_back(keyword, tone);
      ++count;
    } else if (f.size() == 2 && f[0] == "off") {
      const std::string exe = NormalizeExeName(f[1]);
      if (exe.empty()) continue;
      off.insert(exe);
      ++count;
    } else if (f.size() == 4 && f[0] == "word") {
      const std::string word(Trim(f[2]));
      const int score = std::atoi(std::string(f[3]).c_str());
      if (word.empty() || score <= 0 || !ParseTone(f[1], &tone) ||
          tone == Tone::kDefault) {
        continue;
      }
      words.emplace_back(tone, std::make_pair(word, std::min(score, 99)));
      ++count;
    }
  }
  UserData& user = User();
  std::lock_guard<std::mutex> lock(user.mutex);
  user.apps = std::move(apps);
  user.titles = std::move(titles);
  user.words = std::move(words);
  user.off = std::move(off);
  user.size = count;
  return count;
}

// static
std::string AppTone::AppKey(absl::string_view exe_name,
                            absl::string_view window_title) {
  const std::string exe = NormalizeExeName(exe_name);
  if (exe.empty() || window_title.empty()) return exe;
  // Only browsers send a title; an application with its own row needs none.
  for (const KeyTone& row : kApps) {
    if (exe == row.key) return exe;
  }
  const std::string title = AsciiLower(window_title);
  for (const KeyTone& row : kTitles) {
    if (TitleHasKeyword(title, row.key)) {
      // Letters and digits only, so that the key never carries text of the
      // title that is not part of the built-in table.
      std::string site;
      const absl::string_view keyword(row.key);
      if (keyword == "/ x" || keyword == "on x:" || keyword == "x.com" ||
          keyword == "twitter" || keyword == "ツイッター") {
        return absl::StrCat(exe, "#x");
      }
      for (char c : std::string(keyword)) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            static_cast<unsigned char>(c) >= 0x80) {
          site += c;
        }
      }
      if (!site.empty()) return absl::StrCat(exe, "#", site);
    }
  }
  return exe;
}

// static
bool AppTone::IsOff(absl::string_view exe_name) {
  const std::string exe = NormalizeExeName(exe_name);
  if (exe.empty()) return false;
  UserData& user = User();
  std::lock_guard<std::mutex> lock(user.mutex);
  return user.off.find(exe) != user.off.end();
}

// static
void AppTone::ClearUserData() { SetUserData(""); }

// static
size_t AppTone::UserSize() {
  UserData& user = User();
  std::lock_guard<std::mutex> lock(user.mutex);
  return user.size;
}

// static
void AppTone::MaybeLoadUserData() {
  static std::mutex* mutex = new std::mutex();
  static int64_t last_check = 0;
  static uint64_t last_stamp = 0;
  static bool loaded = false;

  const int64_t now = absl::ToUnixSeconds(Clock::GetAbslTime());
  std::lock_guard<std::mutex> lock(*mutex);
  if (last_check != 0 && now - last_check < 60) return;
  last_check = now;

  const std::string path = FileUtil::JoinPath(
      SystemUtil::GetUserProfileDirectory(), "app_tone_user.tsv");
  const auto stamp = FileUtil::GetModificationTime(path);
  if (!stamp.ok()) {
    if (loaded) {
      ClearUserData();
      loaded = false;
    }
    return;
  }
  if (loaded && *stamp == last_stamp) return;
  const auto contents = FileUtil::GetContents(path);
  if (!contents.ok()) return;
  SetUserData(*contents);
  last_stamp = *stamp;
  loaded = true;
}

// static
size_t AppTone::BuiltInAppCount() { return std::size(kApps); }

}  // namespace mozc::prediction
