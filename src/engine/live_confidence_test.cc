// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
#include "engine/live_confidence.h"

#include <string>

#include "absl/strings/string_view.h"
#include "converter/candidate.h"
#include "converter/segments.h"
#include "testing/gunit.h"

namespace mozc {
namespace engine {
namespace {

using ::mozc::converter::Candidate;
using ::mozc::converter::Segment;
using ::mozc::converter::Segments;

void Add(Segment* segment, absl::string_view value, int wcost,
         bool proper = false) {
  Candidate* c = segment->add_candidate();
  c->key = std::string(segment->key());
  c->content_key = c->key;
  c->value = std::string(value);
  c->content_value = c->value;
  c->wcost = wcost;
  c->cost = wcost;
  if (proper) {
    converter::ProperNounSpan span;
    span.key = c->key;
    span.value = c->value;
    c->proper_noun_spans.push_back(span);
  }
}

Segment* NewSegment(Segments* segments, absl::string_view key) {
  Segment* segment = segments->add_segment();
  segment->set_segment_type(Segment::FREE);
  segment->set_key(key);
  return segment;
}

TEST(LiveConfidenceTest, RareProperNounBecomesHiragana) {
  Segments segments;
  Segment* s = NewSegment(&segments, "まんこ");
  Add(s, "万光寺", 7200, true);
  Add(s, "漫湖", 7353);
  Add(s, "まんこ", 9000);
  EXPECT_EQ(ApplyLiveConfidence(2, &segments), 1);
  EXPECT_EQ(segments.conversion_segment(0).candidate(0).value, "まんこ");
  EXPECT_EQ(segments.conversion_segment(0).candidates_size(), 3);
}

TEST(LiveConfidenceTest, OffChangesNothing) {
  Segments segments;
  Segment* s = NewSegment(&segments, "まんこ");
  Add(s, "万光寺", 7200, true);
  Add(s, "まんこ", 9000);
  EXPECT_EQ(ApplyLiveConfidence(0, &segments), 0);
  EXPECT_EQ(segments.conversion_segment(0).candidate(0).value, "万光寺");
}

TEST(LiveConfidenceTest, CommonWordIsKept) {
  Segments segments;
  Segment* s = NewSegment(&segments, "かいぎ");
  Add(s, "会議", 3000);
  Add(s, "かいぎ", 9000);
  EXPECT_EQ(ApplyLiveConfidence(3, &segments), 0);
  EXPECT_EQ(segments.conversion_segment(0).candidate(0).value, "会議");
}

TEST(LiveConfidenceTest, CommonAlternativeKeepsTheRanking) {
  Segments segments;
  Segment* s = NewSegment(&segments, "かんの");
  Add(s, "神野", 6500, true);
  Add(s, "菅野", 4337, true);
  Add(s, "かんの", 9000);
  EXPECT_EQ(ApplyLiveConfidence(3, &segments), 0);
  EXPECT_EQ(segments.conversion_segment(0).candidate(0).value, "神野");
}

TEST(LiveConfidenceTest, NameBeforeSuffixIsKept) {
  Segments segments;
  Segment* a = NewSegment(&segments, "しんのう");
  Add(a, "神農", 7000, true);
  Add(a, "しんのう", 9000);
  Segment* b = NewSegment(&segments, "さんが");
  Add(b, "さんが", 1000);
  EXPECT_EQ(ApplyLiveConfidence(3, &segments), 0);
  EXPECT_EQ(segments.conversion_segment(0).candidate(0).value, "神農");
}

TEST(LiveConfidenceTest, LoanwordLikeReadingBecomesKatakana) {
  Segments segments;
  Segment* s = NewSegment(&segments, "ふぁぷー");
  Add(s, "不破府", 9500, true);
  Add(s, "ふぁぷー", 11000);
  Add(s, "ファプー", 11000);
  EXPECT_EQ(ApplyLiveConfidence(2, &segments), 1);
  EXPECT_EQ(segments.conversion_segment(0).candidate(0).value, "ファプー");
}

TEST(LiveConfidenceTest, UserDictionaryIsKept) {
  Segments segments;
  Segment* s = NewSegment(&segments, "まんこ");
  Add(s, "万光寺", 9500, true);
  Add(s, "まんこ", 9000);
  s->mutable_candidate(0)->attributes |= converter::Attribute::USER_DICTIONARY;
  EXPECT_EQ(ApplyLiveConfidence(3, &segments), 0);
}

}  // namespace
}  // namespace engine
}  // namespace mozc
