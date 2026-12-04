// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
//
// sakiyomi: the topic words of the last 30 minutes (RAM-only topic memory)
// as the Zenz "topic" condition (U+EE04 field of the prompt), so that the
// homophone Zenz chooses follows what the user has been writing about.

#ifndef MOZC_SESSION_ZENZ_TOPIC_HINT_H_
#define MOZC_SESSION_ZENZ_TOPIC_HINT_H_

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/string_view.h"

namespace mozc {
namespace session {

// At most this many characters of topic text go into the prompt (each
// character is one token for the Zenz character tokenizer). The prompt
// prefix (left context + topic) is reused by llama-server's prompt cache
// while the user keeps typing, so only a change of topic costs a re-read.
inline constexpr size_t kZenzTopicHintMaxChars = 20;
// At most this many words.
inline constexpr size_t kZenzTopicHintMaxWords = 4;
// Words weaker than this (about 25 minutes old, or from another
// application and old) are left out.
inline constexpr double kZenzTopicHintMinWeight = 0.15;

// Builds the topic text from `topics` (word, weight in [0, 1], strongest
// first, as TopicMemory::Topics returns them): words joined with "、",
// skipping weak words, words already in `left_context` (Zenz reads those
// anyway) and words longer than 8 characters. Returns "" when nothing is
// left.
std::string BuildZenzTopicHint(
    const std::vector<std::pair<std::string, double>>& topics,
    absl::string_view left_context,
    size_t max_chars = kZenzTopicHintMaxChars);

}  // namespace session
}  // namespace mozc

#endif  // MOZC_SESSION_ZENZ_TOPIC_HINT_H_
