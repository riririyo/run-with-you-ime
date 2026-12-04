// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).

#include "session/zenz_topic_hint.h"

#include <chrono>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include "base/util.h"
#include "session/zenz_prompt_builder.h"
#include "testing/gunit.h"

namespace mozc {
namespace session {
namespace {

using Topics = std::vector<std::pair<std::string, double>>;

TEST(ZenzTopicHintTest, JoinsStrongWords) {
  const Topics topics = {{"見積もり", 1.0}, {"会議", 0.8}, {"予算", 0.5}};
  EXPECT_EQ(BuildZenzTopicHint(topics, ""), "見積もり、会議、予算");
}

TEST(ZenzTopicHintTest, EmptyWithoutTopics) {
  EXPECT_EQ(BuildZenzTopicHint({}, "なにか"), "");
}

TEST(ZenzTopicHintTest, SkipsWeakAndKnownWords) {
  const Topics topics = {{"会議", 0.9}, {"野球", 0.1}, {"資料", 0.7}};
  // 会議 is already in the left context, 野球 is too weak.
  EXPECT_EQ(BuildZenzTopicHint(topics, "明日の会議は"), "資料");
}

TEST(ZenzTopicHintTest, CapsLengthAndWordCount) {
  const Topics topics = {{"サーバー", 1.0}, {"エラー", 0.9}, {"ログ", 0.8},
                         {"設定", 0.7},     {"原因", 0.6},   {"調査", 0.5}};
  const std::string hint = BuildZenzTopicHint(topics, "");
  EXPECT_EQ(hint, "サーバー、エラー、ログ、設定");  // 4 words at most
  EXPECT_LE(Util::CharsLen(hint), kZenzTopicHintMaxChars);
  EXPECT_EQ(BuildZenzTopicHint(topics, "", 8), "サーバー、エラー");
  // A word longer than 8 characters is left out.
  EXPECT_EQ(BuildZenzTopicHint({{"とてもながいことばですね", 1.0}}, ""), "");
}

TEST(ZenzTopicHintTest, NeverPassesControlCharacters) {
  const Topics topics = {{"会\xEE\xB8\x84議", 1.0}, {"予算", 0.9}};
  EXPECT_EQ(BuildZenzTopicHint(topics, ""), "予算");
}


// Cost of the extra work per Zenz request: build the topic text and the
// prompt with it. The model's own time (token reading, about one token per
// character for the topic) is not measured here (no model in CI); the topic is
// at most 20 characters and sits after the left context, so the left context
// prefix stays cacheable.
TEST(ZenzTopicHintTest, PromptBuildingCost) {
  const Topics topics = {{"サーバー", 1.0}, {"エラー", 0.9}, {"ログ", 0.8},
                         {"設定", 0.7},     {"原因", 0.6},   {"調査", 0.5},
                         {"会議", 0.4},     {"資料", 0.3}};
  const std::string left(150 * 3, 'a');
  constexpr int kRuns = 20000;
  ZenzPromptBuilder builder;
  size_t total = 0;
  const auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < kRuns; ++i) {
    ZenzPromptOptions options;
    options.left_context = left;
    options.topic = BuildZenzTopicHint(topics, left);
    total += builder.Build("こんにちは", options).size();
  }
  const double us = std::chrono::duration<double, std::micro>(
                        std::chrono::steady_clock::now() - t0)
                        .count() /
                    kRuns;
  std::cerr << "RWY_BENCH zenz_topic_prompt avg_us=" << us << " (" << total
            << ")" << std::endl;
  EXPECT_LT(us, 200.0);
}

}  // namespace
}  // namespace session
}  // namespace mozc
