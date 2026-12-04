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

#include <cstdint>
#include <string>

#include "testing/gunit.h"

namespace mozc::sakiyomi_update {
namespace {

TEST(SakiyomiUpdateTest, ParseBuildId) {
  int64_t stamp = 0;
  EXPECT_TRUE(ParseBuildId("20261204-1530-abc1234", &stamp));
  EXPECT_EQ(stamp, 202612041530);
  EXPECT_TRUE(ParseBuildId("build-20261204-1530-abc1234", &stamp));
  EXPECT_EQ(stamp, 202612041530);
  EXPECT_FALSE(ParseBuildId("dev", &stamp));
  EXPECT_FALSE(ParseBuildId("", &stamp));
  EXPECT_FALSE(ParseBuildId("build-2026120-1530-abc", &stamp));
  EXPECT_FALSE(ParseBuildId("20261204-1530-XYZ", &stamp));
  EXPECT_FALSE(ParseBuildId("v1.2.3", &stamp));
}

TEST(SakiyomiUpdateTest, IsNewer) {
  const std::string current = "20261204-1530-abc1234";
  EXPECT_TRUE(IsNewer(current, "build-20261204-1531-def5678"));
  EXPECT_TRUE(IsNewer(current, "build-20261205-0000-def5678"));
  EXPECT_TRUE(IsNewer(current, "build-20270101-0000-def5678"));
  // Same minute / older / same: not newer.
  EXPECT_FALSE(IsNewer(current, "build-20261204-1530-def5678"));
  EXPECT_FALSE(IsNewer(current, "build-20261204-1529-def5678"));
  EXPECT_FALSE(IsNewer(current, "build-20261203-2359-def5678"));
  EXPECT_FALSE(IsNewer(current, "build-20261204-1530-abc1234"));
  // A developer build is older than every release; junk tags are never newer.
  EXPECT_TRUE(IsNewer("dev", "build-20261204-1530-abc1234"));
  EXPECT_FALSE(IsNewer("dev", "latest"));
  EXPECT_FALSE(IsNewer(current, ""));
}

TEST(SakiyomiUpdateTest, EmbeddedBuildIdIsAString) {
  ASSERT_NE(CurrentBuildId(), nullptr);
  EXPECT_FALSE(std::string(CurrentBuildId()).empty());
}

constexpr char kJson[] = R"({
  "url": "https://api.github.com/repos/riririyo/run-with-you-ime/releases/1",
  "html_url": "https://github.com/riririyo/run-with-you-ime/releases/tag/build-20261204-1530-abc1234",
  "tag_name": "build-20261204-1530-abc1234",
  "name": "sakiyomi 2026-12-04 15:30",
  "assets": [
    {
      "name": "notes.txt",
      "browser_download_url": "https://github.com/riririyo/run-with-you-ime/releases/download/build-20261204-1530-abc1234/notes.txt"
    },
    {
      "url": "https://api.github.com/repos/riririyo/run-with-you-ime/releases/assets/9",
      "name": "sakiyomi.msi",
      "digest": "sha256:ABCDEF0123456789abcdef0123456789abcdef0123456789abcdef0123456789",
      "browser_download_url": "https://github.com/riririyo/run-with-you-ime/releases/download/build-20261204-1530-abc1234/sakiyomi.msi"
    }
  ]
})";

TEST(SakiyomiUpdateTest, ParseLatestRelease) {
  ReleaseInfo info;
  ASSERT_TRUE(ParseLatestRelease(kJson, &info));
  EXPECT_EQ(info.tag, "build-20261204-1530-abc1234");
  EXPECT_EQ(info.msi_url,
            "https://github.com/riririyo/run-with-you-ime/releases/download/"
            "build-20261204-1530-abc1234/sakiyomi.msi");
  EXPECT_EQ(info.msi_sha256,
            "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789");
  EXPECT_NE(info.page_url.find("/releases/tag/"), std::string::npos);
  EXPECT_TRUE(IsTrustedDownloadUrl(info.msi_url));
}

TEST(SakiyomiUpdateTest, ParseLatestReleaseFailures) {
  ReleaseInfo info;
  EXPECT_FALSE(ParseLatestRelease("", &info));
  EXPECT_FALSE(ParseLatestRelease("{\"message\": \"Not Found\"}", &info));
  // No msi asset.
  EXPECT_FALSE(ParseLatestRelease(
      "{\"tag_name\": \"build-20261204-1530-abc\", \"assets\": []}", &info));
  // Rate limit answer.
  EXPECT_FALSE(ParseLatestRelease(
      "{\"message\": \"API rate limit exceeded\", \"documentation_url\": "
      "\"https://docs.github.com\"}",
      &info));
}

TEST(SakiyomiUpdateTest, TrustedDownloadUrl) {
  const std::string base =
      "https://github.com/riririyo/run-with-you-ime/releases/download/";
  EXPECT_TRUE(IsTrustedDownloadUrl(base + "build-1/sakiyomi.msi"));
  EXPECT_FALSE(IsTrustedDownloadUrl("http://github.com/riririyo/run-with-you-ime/releases/download/x/a.msi"));
  EXPECT_FALSE(IsTrustedDownloadUrl("https://evil.example/riririyo/run-with-you-ime/releases/download/x/a.msi"));
  EXPECT_FALSE(IsTrustedDownloadUrl("https://github.com/someone/else/releases/download/x/a.msi"));
  EXPECT_FALSE(IsTrustedDownloadUrl(base + "x/a.exe"));
  EXPECT_FALSE(IsTrustedDownloadUrl(base + "x/a b.msi"));
  EXPECT_FALSE(IsTrustedDownloadUrl(base + "x/a.msi\" & calc"));
  EXPECT_FALSE(IsTrustedDownloadUrl(""));
}

}  // namespace
}  // namespace mozc::sakiyomi_update
