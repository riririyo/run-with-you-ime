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

// sakiyomi: updating without a restart. Pure file-name logic for the
// versioned copies of the TSF text-service DLLs (no Windows API, UTF-8
// names), used by win32/custom_action/custom_action.cc.
//
// The MSI stages mozc_tip64.dll / mozc_tip32.dll in "<install dir>\tip".
// At install time each staged DLL is copied to a new, unique name in the
// install directory, e.g. "mozc_tip64_000001db4c2a9f10.dll", and the COM
// server is registered with that copy. Applications that already loaded an
// older copy keep it; older copies are removed after the install (or at the
// next reboot if still in use).

#ifndef MOZC_BASE_SAKIYOMI_TIP_FILES_H_
#define MOZC_BASE_SAKIYOMI_TIP_FILES_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mozc::sakiyomi_tip {

// "mozc_tip64.dll" + 0x1a -> "mozc_tip64_000000000000001a.dll".
// Inserts "_" + 16 lower-case hex digits before the ".dll" extension (ASCII
// case-insensitive match, the original extension is kept). If `base_name`
// does not end in ".dll", "_<hex>" is appended.
std::string MakeVersionedTipName(std::string_view base_name, uint64_t stamp);

// True only for "mozc_tip32_" or "mozc_tip64_" followed by exactly 16 hex
// digits and ".dll", ASCII case-insensitive. False for the unversioned names
// ("mozc_tip64.dll", "mozc_tip64x.dll", "mozc_tip64arm.dll", ...).
bool IsVersionedTipName(std::string_view file_name);

// Returns the entries of `file_names` that are versioned TIP names and are
// not in `keep_names` (ASCII case-insensitive), in input order.
std::vector<std::string> TipFilesToRemove(
    const std::vector<std::string>& file_names,
    const std::vector<std::string>& keep_names);

}  // namespace mozc::sakiyomi_tip

#endif  // MOZC_BASE_SAKIYOMI_TIP_FILES_H_
