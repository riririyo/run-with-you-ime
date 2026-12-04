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

// sakiyomi stage 6: update check. Pure logic (no network, no Windows API):
// the build id, comparing it with a release tag, reading the GitHub
// "releases/latest" answer, and deciding whether a download URL is one we
// are willing to run. The Windows part is gui/tool/sakiyomi_update_win.cc.
//
// A build id looks like "20261204-1530-abc1234" (UTC date, UTC time, short
// commit). The release tag is "build-" + the build id. A developer build has
// the id "dev" and is older than every release.

#ifndef MOZC_BASE_SAKIYOMI_UPDATE_H_
#define MOZC_BASE_SAKIYOMI_UPDATE_H_

#include <cstdint>
#include <string>

namespace mozc::sakiyomi_update {

// Where the latest release is looked up, and the only place a download may
// come from.
inline constexpr char kLatestReleaseApiUrl[] =
    "https://api.github.com/repos/riririyo/run-with-you-ime/releases/latest";
inline constexpr char kDownloadUrlPrefix[] =
    "https://github.com/riririyo/run-with-you-ime/releases/download/";
// Where the user can download by hand without logging in.
inline constexpr char kLatestReleasePageUrl[] =
    "https://github.com/riririyo/run-with-you-ime/releases/latest";

// The id embedded at build time (base/sakiyomi_build_id.inc), "dev" if none.
const char* CurrentBuildId();

// "20261204-1530-abc1234" or "build-20261204-1530-abc1234" -> the sortable
// stamp 202612041530. Returns false for anything else (including "dev").
bool ParseBuildId(const std::string& id_or_tag, int64_t* stamp);

// True when `latest_tag` is strictly newer than `current_id`. A current id
// that does not parse ("dev") is older than any valid tag; an invalid tag is
// never newer. Equal stamps are compared by the commit part: different
// commits with the same minute are treated as not newer (the same build).
bool IsNewer(const std::string& current_id, const std::string& latest_tag);

struct ReleaseInfo {
  std::string tag;           // tag_name
  std::string page_url;      // html_url
  std::string msi_url;       // browser_download_url of the first .msi asset
  std::string msi_sha256;    // lower-case hex from the asset "digest", or ""
};

// Reads the JSON of GET /releases/latest. Tolerant, no JSON library: finds
// "tag_name", "html_url" and the first asset whose name ends in ".msi".
// Returns false when there is no tag or no msi asset.
bool ParseLatestRelease(const std::string& json, ReleaseInfo* info);

// https only, under kDownloadUrlPrefix, no control characters, no spaces,
// and a file name ending in ".msi".
bool IsTrustedDownloadUrl(const std::string& url);

}  // namespace mozc::sakiyomi_update

#endif  // MOZC_BASE_SAKIYOMI_UPDATE_H_
