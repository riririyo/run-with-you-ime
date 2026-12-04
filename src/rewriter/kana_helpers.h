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

// sakiyomi stage 4: auxiliary words that are normally written in hiragana
// (ていい / てもいい, てください, and the formal nouns こと / とき / ところ).
// Pure rule, std only. The rewriter uses it to put the hiragana form first
// among the conversion candidates (never for the live conversion result).

#ifndef MOZC_REWRITER_KANA_HELPERS_H_
#define MOZC_REWRITER_KANA_HELPERS_H_

#include <string>

namespace mozc::rewrite {

// `preceding` is the text just before the segment (the committed or converted
// text; may be empty), `key` is the reading of the segment, for example
// "いい", "ください", "ことが", "ときは", "ところに". True when this is the
// auxiliary use whose hiragana form (the key itself) should come first.
bool IsAuxiliaryKana(const std::string& preceding, const std::string& key);

}  // namespace mozc::rewrite

#endif  // MOZC_REWRITER_KANA_HELPERS_H_
