// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).

#include "session/zenz_topic_hint.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/string_view.h"
#include "base/util.h"

namespace mozc {
namespace session {

std::string BuildZenzTopicHint(
    const std::vector<std::pair<std::string, double>>& topics,
    absl::string_view left_context, size_t max_chars) {
  constexpr absl::string_view kSeparator = "、";
  std::string out;
  size_t chars = 0;
  size_t words = 0;
  for (const auto& [word, weight] : topics) {
    if (words >= kZenzTopicHintMaxWords) break;
    if (word.empty() || weight < kZenzTopicHintMinWeight) continue;
    const size_t len = Util::CharsLen(word);
    if (len > 8) continue;
    if (left_context.find(word) != absl::string_view::npos) continue;
    // Never pass the Zenz control characters (U+EE00..U+EE0F) or controls;
    // the prompt builder strips them too, this keeps the count honest.
    bool clean = true;
    for (const char32_t c : Util::Utf8ToUtf32(word)) {
      if (c < 0x20 || (c >= 0xEE00 && c <= 0xEE0F)) {
        clean = false;
        break;
      }
    }
    if (!clean) continue;
    const size_t add = len + (out.empty() ? 0 : 1);
    if (chars + add > max_chars) continue;
    if (!out.empty()) out.append(kSeparator);
    out.append(word);
    chars += add;
    ++words;
  }
  return out;
}

}  // namespace session
}  // namespace mozc
