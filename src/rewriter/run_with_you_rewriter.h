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

// Run with you: candidates that need no language model.
//   * the candidate the user usually chooses in this application goes first
//     (AppConversionMemory),
//   * "my information" (e-mail, phone, ...) by reading,
//   * the copy history by "こぴー",
//   * the typed romaji as an English word.
// Each part has a setting and everything is off when `run_with_you_continuation`
// is off.

#ifndef MOZC_REWRITER_RUN_WITH_YOU_REWRITER_H_
#define MOZC_REWRITER_RUN_WITH_YOU_REWRITER_H_

#include <optional>
#include <string>

#include "converter/segments.h"
#include "request/conversion_request.h"
#include "rewriter/rewriter_interface.h"

namespace mozc {

class RunWithYouRewriter final : public RewriterInterface {
 public:
  RunWithYouRewriter() = default;

  // "line では、「かのじょ」を「かのじょ」にすると覚えました": set when a
  // correction was learned for the first time (and the setting is on), taken
  // once by the display code. Returns "" when there is none.
  static std::string TakeLearnedNotice();

  int capability(const ConversionRequest& request) const override;
  // Round 18 (experiment): when the whole typed romaji is a word of the
  // English list but the converter split its reading into several segments
  // (meeting -> めえちんｇ), asks for one segment over the whole reading, so
  // that the English word can be offered (it is added to a single
  // whole-reading segment only). Nothing is asked otherwise.
  std::optional<ResizeSegmentsRequest> CheckResizeSegmentsRequest(
      const ConversionRequest& request,
      const Segments& segments) const override;
  // Evaluation only (the before / after comparison in one process): turns the
  // request above off. On by default.
  static void SetSplitEnglishResizeEnabledForEval(bool enabled);
  bool Rewrite(const ConversionRequest& request,
               Segments* segments) const override;
  // Remembers what was committed (per application).
  void Finish(const ConversionRequest& request,
              const Segments& segments) override;
};

}  // namespace mozc

#endif  // MOZC_REWRITER_RUN_WITH_YOU_REWRITER_H_
