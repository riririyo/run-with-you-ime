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

#include "base/sakiyomi_tip_files.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mozc::sakiyomi_tip {
namespace {

constexpr std::string_view kDllSuffix = ".dll";
constexpr size_t kHexDigits = 16;

char ToLowerAscii(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool EqualsIgnoreCaseAscii(std::string_view lhs, std::string_view rhs) {
  if (lhs.size() != rhs.size()) {
    return false;
  }
  for (size_t i = 0; i < lhs.size(); ++i) {
    if (ToLowerAscii(lhs[i]) != ToLowerAscii(rhs[i])) {
      return false;
    }
  }
  return true;
}

bool EndsWithIgnoreCaseAscii(std::string_view s, std::string_view suffix) {
  return s.size() >= suffix.size() &&
         EqualsIgnoreCaseAscii(s.substr(s.size() - suffix.size()), suffix);
}

bool IsHexDigit(char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
         (c >= 'A' && c <= 'F');
}

std::string ToHex16(uint64_t value) {
  constexpr char kDigits[] = "0123456789abcdef";
  std::string hex(kHexDigits, '0');
  for (size_t i = 0; i < kHexDigits; ++i) {
    hex[kHexDigits - 1 - i] = kDigits[value & 0xf];
    value >>= 4;
  }
  return hex;
}

}  // namespace

std::string MakeVersionedTipName(std::string_view base_name, uint64_t stamp) {
  const std::string suffix = "_" + ToHex16(stamp);
  if (!EndsWithIgnoreCaseAscii(base_name, kDllSuffix)) {
    std::string result(base_name);
    result += suffix;
    return result;
  }
  const size_t stem_size = base_name.size() - kDllSuffix.size();
  std::string result(base_name.substr(0, stem_size));
  result += suffix;
  result += base_name.substr(stem_size);
  return result;
}

bool IsVersionedTipName(std::string_view file_name) {
  constexpr std::string_view kPrefix32 = "mozc_tip32_";
  constexpr std::string_view kPrefix64 = "mozc_tip64_";
  static_assert(kPrefix32.size() == kPrefix64.size());
  constexpr size_t kPrefixSize = kPrefix32.size();
  if (file_name.size() != kPrefixSize + kHexDigits + kDllSuffix.size()) {
    return false;
  }
  const std::string_view prefix = file_name.substr(0, kPrefixSize);
  if (!EqualsIgnoreCaseAscii(prefix, kPrefix32) &&
      !EqualsIgnoreCaseAscii(prefix, kPrefix64)) {
    return false;
  }
  for (size_t i = kPrefixSize; i < kPrefixSize + kHexDigits; ++i) {
    if (!IsHexDigit(file_name[i])) {
      return false;
    }
  }
  return EqualsIgnoreCaseAscii(file_name.substr(kPrefixSize + kHexDigits),
                               kDllSuffix);
}

std::vector<std::string> TipFilesToRemove(
    const std::vector<std::string>& file_names,
    const std::vector<std::string>& keep_names) {
  std::vector<std::string> result;
  for (const std::string& name : file_names) {
    if (!IsVersionedTipName(name)) {
      continue;
    }
    bool keep = false;
    for (const std::string& keep_name : keep_names) {
      if (EqualsIgnoreCaseAscii(name, keep_name)) {
        keep = true;
        break;
      }
    }
    if (!keep) {
      result.push_back(name);
    }
  }
  return result;
}

}  // namespace mozc::sakiyomi_tip
