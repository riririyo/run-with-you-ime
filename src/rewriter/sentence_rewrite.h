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

// sakiyomi stage 4: the "rewrite menu". A selected sentence is offered in
// other registers (polite / casual / short / for a boss / colleague /
// junior) as extra candidates of the reconversion. Rule based, std only, no
// model. A sentence the rules do not understand is left as it is, and a style
// whose result equals the input is not offered.
//
// A better rewriter (for example a language model) can be plugged in with
// SetExternalProvider(); it is asked after the rules and its candidates are
// put before the rule-based ones. Nothing is installed by default.

#ifndef MOZC_REWRITER_SENTENCE_REWRITE_H_
#define MOZC_REWRITER_SENTENCE_REWRITE_H_

#include <memory>
#include <string>
#include <vector>

namespace mozc::rewrite {

enum class Style {
  kPolite = 0,  // ていねいに
  kCasual,      // くだけて
  kShort,       // 短く
  kBoss,        // 上司へ（尊敬・謙譲）
  kPeer,        // 同僚へ
  kJunior,      // 後輩へ
};

const char* StyleLabel(Style style);  // "ていねいに", "上司へ" ...

// What the rewriter knows about the situation. All fields are optional.
struct Context {
  // "polite", "casual", "instruction" or "default" (the application's tone).
  std::string app_tone = "default";
  // Recent topic words (RAM topic memory); used only as a weak hint.
  std::vector<std::string> topic_words;
};

struct Suggestion {
  Style style = Style::kPolite;
  std::string value;        // the rewritten text
  std::string description;  // shown at the right of the candidate
  bool recommended = false;
};

// The guessed addressee/register and the reason (for example
// "文中の「部長」"). `reason` may be empty.
Style GuessStyle(const std::string& text, const Context& context,
                 std::string* reason);

// One style. Returns "" when nothing changes (or the rules do not apply).
std::string RewriteAs(Style style, const std::string& text);

// All styles that produce a different text, the guessed one first (marked
// recommended), then the others in the fixed order above. At most 6.
std::vector<Suggestion> Suggest(const std::string& text,
                                const Context& context);

// Hook for a better rewriter. Not installed by default.
class ExternalProvider {
 public:
  virtual ~ExternalProvider() = default;
  // Fills `out` with extra suggestions (style, value, description). Must be
  // quick; it is called on the conversion path. Returns false for none.
  virtual bool Rewrite(const std::string& text, const Context& context,
                       std::vector<Suggestion>* out) = 0;
};
void SetExternalProvider(std::shared_ptr<ExternalProvider> provider);

// True when `text` looks like something worth offering the menu for: at
// least 6 characters, no line break only, not a URL / e-mail / code-like
// ASCII string.
bool LooksLikeSentence(const std::string& text);

}  // namespace mozc::rewrite

#endif  // MOZC_REWRITER_SENTENCE_REWRITE_H_
