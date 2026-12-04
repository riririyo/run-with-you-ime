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

#include "base/sakiyomi_update.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace mozc::sakiyomi_update {
namespace {

// The build id is written by the release workflow before the build; the
// committed file says "dev".
constexpr char kBuildId[] =
#include "base/sakiyomi_build_id.inc"
    ;

bool IsDigits(const std::string& s, size_t from, size_t len) {
  if (from + len > s.size()) return false;
  for (size_t i = from; i < from + len; ++i) {
    if (s[i] < '0' || s[i] > '9') return false;
  }
  return true;
}

struct Parsed {
  int64_t stamp = 0;
  std::string commit;
};

bool Parse(const std::string& id_or_tag, Parsed* out) {
  std::string s = id_or_tag;
  const std::string prefix = "build-";
  if (s.compare(0, prefix.size(), prefix) == 0) s = s.substr(prefix.size());
  // YYYYMMDD-HHMM-<hex>
  if (s.size() < 15 || !IsDigits(s, 0, 8) || s[8] != '-' ||
      !IsDigits(s, 9, 4) || s[13] != '-') {
    return false;
  }
  const std::string commit = s.substr(14);
  if (commit.empty() || commit.size() > 40) return false;
  for (char c : commit) {
    const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    if (!hex) return false;
  }
  out->stamp = std::stoll(s.substr(0, 8)) * 10000 + std::stoll(s.substr(9, 4));
  out->commit = commit;
  return true;
}

// Reads a JSON string value that starts at `pos` (just after the opening
// quote). Handles \" \\ \/ \n \t and \uXXXX (kept as '?'; urls do not use it).
std::string ReadString(const std::string& json, size_t pos, size_t* end) {
  std::string out;
  size_t i = pos;
  while (i < json.size() && json[i] != '"') {
    if (json[i] == '\\' && i + 1 < json.size()) {
      const char c = json[i + 1];
      switch (c) {
        case 'n': out.push_back('\n'); break;
        case 't': out.push_back('\t'); break;
        case 'u': out.push_back('?'); i += 4; break;
        default: out.push_back(c); break;
      }
      i += 2;
    } else {
      out.push_back(json[i++]);
    }
  }
  if (end != nullptr) *end = i;
  return out;
}

// Value of the first "key": "value" at or after `from`.
bool FindString(const std::string& json, const std::string& key, size_t from,
                std::string* value, size_t* after) {
  const std::string needle = "\"" + key + "\"";
  size_t p = json.find(needle, from);
  while (p != std::string::npos) {
    size_t q = p + needle.size();
    while (q < json.size() && (json[q] == ' ' || json[q] == '\n' ||
                               json[q] == '\r' || json[q] == '\t')) {
      ++q;
    }
    if (q < json.size() && json[q] == ':') {
      ++q;
      while (q < json.size() && (json[q] == ' ' || json[q] == '\n' ||
                                 json[q] == '\r' || json[q] == '\t')) {
        ++q;
      }
      if (q < json.size() && json[q] == '"') {
        size_t end = 0;
        *value = ReadString(json, q + 1, &end);
        if (after != nullptr) *after = end;
        return true;
      }
    }
    p = json.find(needle, p + 1);
  }
  return false;
}

bool EndsWith(const std::string& s, const std::string& suffix) {
  return s.size() >= suffix.size() &&
         s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

}  // namespace

const char* CurrentBuildId() { return kBuildId; }

bool ParseBuildId(const std::string& id_or_tag, int64_t* stamp) {
  Parsed p;
  if (!Parse(id_or_tag, &p)) return false;
  if (stamp != nullptr) *stamp = p.stamp;
  return true;
}

bool IsNewer(const std::string& current_id, const std::string& latest_tag) {
  Parsed latest;
  if (!Parse(latest_tag, &latest)) return false;
  Parsed current;
  if (!Parse(current_id, &current)) return true;
  return latest.stamp > current.stamp;
}

bool ParseLatestRelease(const std::string& json, ReleaseInfo* info) {
  ReleaseInfo r;
  if (!FindString(json, "tag_name", 0, &r.tag, nullptr) || r.tag.empty()) {
    return false;
  }
  // The release's own page url comes before the assets.
  const size_t assets = json.find("\"assets\"");
  FindString(json, "html_url", 0, &r.page_url, nullptr);
  if (assets == std::string::npos) return false;
  // Walk the assets: each has "name" (before) and "browser_download_url".
  size_t pos = assets;
  while (true) {
    std::string url;
    size_t after = 0;
    if (!FindString(json, "browser_download_url", pos, &url, &after)) break;
    pos = after;
    if (!EndsWith(url, ".msi")) continue;
    r.msi_url = url;
    // The digest of this asset sits in the same object, before or after the
    // url. Search the object's text: from the previous '{' to the next '}'.
    const size_t open = json.rfind('{', after);
    size_t close = json.find('}', after);
    if (close == std::string::npos) close = json.size();
    if (open != std::string::npos) {
      const std::string object = json.substr(open, close - open);
      std::string digest;
      if (FindString(object, "digest", 0, &digest, nullptr)) {
        const std::string pre = "sha256:";
        if (digest.compare(0, pre.size(), pre) == 0) {
          r.msi_sha256 = digest.substr(pre.size());
          for (char& c : r.msi_sha256) {
            if (c >= 'A' && c <= 'F') c = static_cast<char>(c - 'A' + 'a');
          }
        }
      }
    }
    break;
  }
  if (r.msi_url.empty()) return false;
  *info = r;
  return true;
}

bool IsTrustedDownloadUrl(const std::string& url) {
  const std::string prefix = kDownloadUrlPrefix;
  if (url.size() <= prefix.size() || url.compare(0, prefix.size(), prefix) != 0) {
    return false;
  }
  for (char c : url) {
    if (static_cast<unsigned char>(c) <= 0x20 || c == '"' || c == '\\') {
      return false;
    }
  }
  return EndsWith(url, ".msi");
}

}  // namespace mozc::sakiyomi_update
