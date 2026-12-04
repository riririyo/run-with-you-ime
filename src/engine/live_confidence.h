// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
#ifndef MOZC_ENGINE_LIVE_CONFIDENCE_H_
#define MOZC_ENGINE_LIVE_CONFIDENCE_H_

#include <cstdint>

#include "converter/segments.h"

namespace mozc {
namespace engine {

// Display-only confidence rule for live conversion.
//
// When the first candidate of a segment is a rare entry (high word cost, or a
// proper noun of modest cost) and the reading has no common kanji spelling
// among the other candidates, the hiragana of the segment (katakana for
// loanword-like readings) is moved to the first place, so that gibberish and
// rare readings stay as typed instead of becoming an obscure kanji. All other
// candidates stay in the list (Space shows them as before). Segments in front
// of a name suffix (さん, くん, ...), candidates from the user dictionary or
// the user history, and one-character readings are never touched.
//
// level: 0 = off, 1 = conservative, 2 = default-candidate, 3 = aggressive.
// Returns the number of segments changed.
int ApplyLiveConfidence(uint32_t level, converter::Segments* segments);

}  // namespace engine
}  // namespace mozc

#endif  // MOZC_ENGINE_LIVE_CONFIDENCE_H_
