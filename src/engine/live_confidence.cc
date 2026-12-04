// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
#include "engine/live_confidence.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>

#include "absl/strings/match.h"
#include "absl/strings/string_view.h"
#include "base/strings/japanese.h"
#include "base/util.h"
#include "converter/attribute.h"
#include "converter/candidate.h"
#include "converter/segments.h"

namespace mozc {
namespace engine {
namespace {

using ::mozc::converter::Attribute;
using ::mozc::converter::Candidate;
using ::mozc::converter::Segment;

struct Thresholds {
  int rare_wcost;    // a plain kanji candidate at or above this is rare
  int proper_wcost;  // ... a candidate built on proper nouns, at or above this
  int common_wcost;  // another kanji candidate below this makes the reading common
};

Thresholds ThresholdsFor(uint32_t level) {
  switch (level) {
    case 1:
      return {9000, 7500, 7000};
    case 2:
      return {8500, 6800, 6500};
    default:
      return {8000, 6000, 6000};
  }
}

constexpr int kTailExtra = 1500;  // particles / endings add to wcost
constexpr size_t kMaxChecked = 12;

bool IsNameSuffixKey(absl::string_view key) {
  static constexpr absl::string_view kSuffixes[] = {
      "さん", "くん", "ちゃん", "さま", "せんせい", "ぶちょう", "かちょう",
      "しゃちょう", "どの", "たいちょう", "かんとく", "せんぱい", "こうはい"};
  for (absl::string_view s : kSuffixes) {
    if (absl::StartsWith(key, s)) return true;
  }
  return false;
}

bool LoanwordLike(absl::string_view key) {
  return key.find("ー") != absl::string_view::npos ||
         key.find("ぁ") != absl::string_view::npos ||
         key.find("ぃ") != absl::string_view::npos ||
         key.find("ぅ") != absl::string_view::npos ||
         key.find("ぇ") != absl::string_view::npos ||
         key.find("ぉ") != absl::string_view::npos ||
         key.find("ゔ") != absl::string_view::npos;
}

int FindValue(const Segment& segment, absl::string_view value) {
  const size_t n = std::min(segment.candidates_size(), kMaxChecked * 4);
  for (size_t i = 0; i < n; ++i) {
    if (segment.candidate(i).value == value) return static_cast<int>(i);
  }
  return -1;
}

bool IsRareTop(const Segment& segment, const Thresholds& t) {
  const Candidate& top = segment.candidate(0);
  if (top.key != segment.key() || top.value == segment.key()) return false;
  if (!Util::ContainsScriptType(top.value, Util::KANJI)) return false;
  if (Util::CharsLen(segment.key()) < 2) return false;
  if (top.attributes &
      (Attribute::USER_DICTIONARY | Attribute::USER_HISTORY_PREDICTION)) {
    return false;
  }
  if (!top.user_dictionary_spans.empty()) return false;
  const bool has_tail = top.value != top.content_value;
  const int extra = has_tail ? kTailExtra : 0;
  const bool rare = top.wcost >= t.rare_wcost + extra ||
                    (!top.proper_noun_spans.empty() &&
                     top.wcost >= t.proper_wcost + extra);
  if (!rare) return false;
  // A common spelling of the same reading among the other candidates: the
  // reading is a known word, so leave the ranking to the converter.
  const size_t n = std::min(segment.candidates_size(), kMaxChecked);
  for (size_t i = 1; i < n; ++i) {
    const Candidate& c = segment.candidate(i);
    if (c.key == segment.key() && c.value != segment.key() &&
        Util::ContainsScriptType(c.value, Util::KANJI) &&
        c.wcost < t.common_wcost + extra) {
      return false;
    }
  }
  return true;
}

}  // namespace

int ApplyLiveConfidence(uint32_t level, converter::Segments* segments) {
  if (level == 0 || segments == nullptr) return 0;
  const Thresholds t = ThresholdsFor(level);
  int changed = 0;
  const size_t count = segments->conversion_segments_size();
  for (size_t i = 0; i < count; ++i) {
    Segment* segment = segments->mutable_conversion_segment(i);
    if (segment->candidates_size() < 2) continue;
    if (i + 1 < count &&
        IsNameSuffixKey(segments->conversion_segment(i + 1).key())) {
      continue;
    }
    if (!IsRareTop(*segment, t)) continue;
    int index = -1;
    if (LoanwordLike(segment->key())) {
      index = FindValue(*segment, japanese::HiraganaToKatakana(segment->key()));
    }
    if (index < 0) index = FindValue(*segment, segment->key());
    if (index <= 0) continue;
    segment->move_candidate(index, 0);
    ++changed;
  }
  return changed;
}

}  // namespace engine
}  // namespace mozc
