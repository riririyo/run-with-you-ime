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

#include "rewriter/run_with_you_rewriter.h"

#include <string>
#include <utility>
#include <vector>

#include <cstdint>
#include "absl/time/time.h"
#include "base/clock.h"
#include "base/file/temp_dir.h"
#include "base/system_util.h"
#include "composer/composer.h"
#include "converter/attribute.h"
#include "converter/candidate.h"
#include "converter/segments.h"
#include "prediction/personal_memory.h"
#include "prediction/topic_memory.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace mozc {
namespace {

using ::mozc::prediction::AppConversionMemory;
using ::mozc::prediction::CopyHistory;
using ::mozc::prediction::MyInfo;
using ::mozc::prediction::NumberStylePrefs;
using ::mozc::prediction::TypoLearned;

int64_t ContinuationNow() {
  return absl::ToUnixSeconds(Clock::GetAbslTime());
}

class RunWithYouRewriterTest : public ::testing::Test {
 protected:
  void SetUp() override {
    SystemUtil::SetUserProfileDirectory(dir_.path());
    AppConversionMemory::SetPersistenceEnabled(false);
    CopyHistory::Global().Clear();
    NumberStylePrefs::SetPersistenceEnabled(false);
    NumberStylePrefs::Global().Clear();
    TypoLearned::SetPersistenceEnabled(false);
    TypoLearned::Global().Clear();
    AppConversionMemory::Global().Clear();
    MyInfo::Global().Clear();
    CopyHistory::Global().Clear();
    CopyHistory::Global().SetCapacity(20);
  }

  static Segments OneSegment(const std::string& key,
                             const std::vector<std::string>& values) {
    Segments segments;
    Segment* segment = segments.push_back_segment();
    segment->set_key(key);
    for (const std::string& value : values) {
      converter::Candidate* c = segment->add_candidate();
      c->key = key;
      c->content_key = key;
      c->value = value;
      c->content_value = value;
      c->cost = 1000;
    }
    return segments;
  }

  static ConversionRequest Request(ConversionRequest::RequestType type,
                                   const std::string& exe,
                                   const std::string& title,
                                   const std::string& raw,
                                   const config::Config& config) {
    commands::Context context;
    if (!exe.empty()) context.set_application_exe_name(exe);
    if (!title.empty()) context.set_foreground_window_title(title);
    composer::Composer composer;
    if (!raw.empty()) composer.InsertCharacter(raw);
    return ConversionRequestBuilder()
        .SetComposer(composer)
        .SetContext(context)
        .SetConfig(config)
        .SetRequestType(type)
        .Build();
  }

  static std::vector<std::string> Values(const Segments& segments) {
    std::vector<std::string> values;
    const Segment& segment = segments.conversion_segment(0);
    for (size_t i = 0; i < segment.candidates_size(); ++i) {
      values.push_back(segment.candidate(i).value);
    }
    return values;
  }

  TempDirectory dir_ = testing::MakeTempDirectoryOrDie();
  RunWithYouRewriter rewriter_;
};

TEST_F(RunWithYouRewriterTest, MyInformationFollowsTheTopCandidate) {
  MyInfo::Global().Set("めあど\tme@example.com\tメールアドレス\n");
  config::Config config;
  Segments segments = OneSegment("めあど", {"メアド", "目あど"});
  const ConversionRequest request =
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config);
  EXPECT_TRUE(rewriter_.Rewrite(request, &segments));
  EXPECT_EQ(Values(segments),
            (std::vector<std::string>{"メアド", "me@example.com", "目あど"}));
  EXPECT_EQ(segments.conversion_segment(0).candidate(1).description,
            "自分の情報：メールアドレス");
  // Switched off by the setting or by the master switch.
  config.set_run_with_you_my_info(false);
  Segments off = OneSegment("めあど", {"メアド"});
  EXPECT_FALSE(rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
      &off));
  config.set_run_with_you_my_info(true);
  config.set_run_with_you_continuation(false);
  Segments master_off = OneSegment("めあど", {"メアド"});
  EXPECT_FALSE(rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
      &master_off));
}

TEST_F(RunWithYouRewriterTest, CopyHistoryOpensWithKopii) {
  CopyHistory::Global().Add("コピーした文章", 100);
  config::Config config;
  Segments segments = OneSegment("こぴー", {"コピー"});
  EXPECT_TRUE(rewriter_.Rewrite(
      Request(ConversionRequest::SUGGESTION, "", "", "", config), &segments));
  EXPECT_EQ(Values(segments),
            (std::vector<std::string>{"コピー", "コピーした文章"}));
  config.set_run_with_you_copy_history_size(0);
  Segments off = OneSegment("こぴー", {"コピー"});
  EXPECT_FALSE(rewriter_.Rewrite(
      Request(ConversionRequest::SUGGESTION, "", "", "", config), &off));
}

TEST_F(RunWithYouRewriterTest, EnglishWordFromRomaji) {
  config::Config config;
  Segments segments = OneSegment("みーてぃんぐ", {"ミーティング", "みーてぃんぐ"});
  EXPECT_TRUE(rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "winword.exe", "", "meeting",
              config),
      &segments));
  EXPECT_EQ(Values(segments),
            (std::vector<std::string>{"ミーティング", "meeting",
                                      "みーてぃんぐ"}));
  // In a developer tool the English word comes first.
  Segments dev = OneSegment("みーてぃんぐ", {"ミーティング", "みーてぃんぐ"});
  EXPECT_TRUE(rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "Code.exe", "", "meeting", config),
      &dev));
  EXPECT_EQ(Values(dev).front(), "meeting");
  // Off by the setting.
  config.set_run_with_you_english_candidates(false);
  Segments off = OneSegment("みーてぃんぐ", {"ミーティング"});
  EXPECT_FALSE(rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "winword.exe", "", "meeting",
              config),
      &off));
}

// Round 18 (experiment): a reading the converter split asks for one
// whole-reading segment only when the typed romaji is an English word.
TEST_F(RunWithYouRewriterTest, SplitEnglishWordAsksForOneSegment) {
  config::Config config;
  const auto split = [](const std::vector<std::string>& keys) {
    Segments segments;
    for (const std::string& key : keys) {
      Segment* segment = segments.push_back_segment();
      segment->set_key(key);
      converter::Candidate* c = segment->add_candidate();
      c->key = key;
      c->content_key = key;
      c->value = key;
      c->content_value = key;
    }
    return segments;
  };
  const Segments meeting = split({"め", "え", "ち", "んｇ"});
  const auto resize = rewriter_.CheckResizeSegmentsRequest(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "meeting",
              config),
      meeting);
  ASSERT_TRUE(resize.has_value());
  EXPECT_EQ(resize->segment_index, 0);
  EXPECT_EQ(resize->segment_sizes[0], 5);
  EXPECT_EQ(resize->segment_sizes[1], 0);
  // Not an English word: nothing.
  EXPECT_FALSE(rewriter_
                   .CheckResizeSegmentsRequest(
                       Request(ConversionRequest::CONVERSION, "notepad.exe", "",
                               "kyouhaame", config),
                       split({"きょうは", "あめ"}))
                   .has_value());
  // One segment already, or the user resized: nothing.
  EXPECT_FALSE(rewriter_
                   .CheckResizeSegmentsRequest(
                       Request(ConversionRequest::CONVERSION, "notepad.exe", "",
                               "same", config),
                       split({"さめ"}))
                   .has_value());
  Segments resized = split({"め", "え", "ち", "んｇ"});
  resized.set_resized(true);
  EXPECT_FALSE(rewriter_
                   .CheckResizeSegmentsRequest(
                       Request(ConversionRequest::CONVERSION, "notepad.exe", "",
                               "meeting", config),
                       resized)
                   .has_value());
  // Prediction / suggestion, the setting off, the master switch off: nothing.
  EXPECT_FALSE(rewriter_
                   .CheckResizeSegmentsRequest(
                       Request(ConversionRequest::SUGGESTION, "notepad.exe", "",
                               "meeting", config),
                       meeting)
                   .has_value());
  config::Config off = config;
  off.set_run_with_you_english_candidates(false);
  EXPECT_FALSE(rewriter_
                   .CheckResizeSegmentsRequest(
                       Request(ConversionRequest::CONVERSION, "notepad.exe", "",
                               "meeting", off),
                       meeting)
                   .has_value());
  off = config;
  off.set_run_with_you_continuation(false);
  EXPECT_FALSE(rewriter_
                   .CheckResizeSegmentsRequest(
                       Request(ConversionRequest::CONVERSION, "notepad.exe", "",
                               "meeting", off),
                       meeting)
                   .has_value());
  // A word of the English input exceptions (json -> JSON) keeps its own
  // handling.
  off = config;
  off.set_enable_english_input_exceptions(true);
  auto* rule = off.add_english_input_exceptions();
  rule->set_input("meeting");
  rule->set_preferred("Meeting");
  rule->set_behavior(config::Config::EnglishInputException::CANDIDATE_ONLY);
  EXPECT_FALSE(rewriter_
                   .CheckResizeSegmentsRequest(
                       Request(ConversionRequest::CONVERSION, "notepad.exe", "",
                               "meeting", off),
                       meeting)
                   .has_value());
}

TEST_F(RunWithYouRewriterTest, HomophoneSharingAKanjiWithTheTopicWins) {
  config::Config config;
  prediction::TopicMemory& memory = prediction::TopicMemory::Global();
  memory.Clear();
  const auto build = [&]() {
    // 分量 is 2316 cheaper than 文量 in the dictionary.
    Segments segments = OneSegment("ぶんりょう", {"分量", "文量", "豊量"});
    segments.mutable_conversion_segment(0)->mutable_candidate(0)->cost = 4974;
    segments.mutable_conversion_segment(0)->mutable_candidate(1)->cost = 7290;
    segments.mutable_conversion_segment(0)->mutable_candidate(2)->cost = 9000;
    return segments;
  };
  const auto run = [&](Segments* segments) {
    rewriter_.Rewrite(
        Request(ConversionRequest::CONVERSION, "", "", "", config), segments);
  };
  // Nothing typed before: the dictionary order stays.
  Segments none = build();
  run(&none);
  EXPECT_EQ(Values(none).front(), "分量");
  // After 文章 (just now) 文量 comes first.
  memory.Record("文章を書く", ContinuationNow(), "");
  Segments after = build();
  run(&after);
  EXPECT_EQ(Values(after).front(), "文量");
  // Unrelated topic: untouched.
  memory.Clear();
  memory.Record("会議の資料", ContinuationNow(), "");
  Segments unrelated = build();
  run(&unrelated);
  EXPECT_EQ(Values(unrelated).front(), "分量");
  // A topic older than 30 minutes is forgotten.
  memory.Clear();
  memory.Record("文章を書く", ContinuationNow() - 31 * 60, "");
  Segments old = build();
  run(&old);
  EXPECT_EQ(Values(old).front(), "分量");
  memory.Clear();
}

// Two segments: the time word and what follows ("きのうは" + "いそがしかった").
static Segments KinouSentence(const std::string& rest) {
  Segments segments;
  Segment* first = segments.push_back_segment();
  first->set_key("きのうは");
  const std::vector<std::pair<std::string, int>> values = {
      {"機能は", 5870}, {"昨日は", 6638}, {"帰納は", 9500}};
  for (const auto& [value, cost] : values) {
    converter::Candidate* c = first->add_candidate();
    c->key = "きのうは";
    c->content_key = "きのう";
    c->value = value;
    c->content_value = value.substr(0, value.size() - 3);
    c->cost = cost;
  }
  if (!rest.empty()) {
    Segment* second = segments.push_back_segment();
    second->set_key(rest);
    converter::Candidate* c = second->add_candidate();
    c->key = rest;
    c->content_key = rest;
    c->value = rest;
    c->content_value = rest;
    c->cost = 1000;
  }
  return segments;
}

static ConversionRequest RequestWithField(const config::Config& config,
                                          const std::string& exe,
                                          const std::string& field) {
  commands::Context context;
  if (!exe.empty()) context.set_application_exe_name(exe);
  if (!field.empty()) context.set_preceding_text(field);
  composer::Composer composer;
  return ConversionRequestBuilder()
      .SetComposer(composer)
      .SetContext(context)
      .SetConfig(config)
      .SetRequestType(ConversionRequest::CONVERSION)
      .Build();
}

TEST_F(RunWithYouRewriterTest, FieldTextChoosesTheHomophoneOfTheTopic) {
  config::Config config;
  prediction::TopicMemory::Global().Clear();
  const auto convert = [&](const std::string& field) {
    // Dictionary order and costs of こうえん.
    Segments segments = OneSegment("こうえん", {"公園", "公演", "講演"});
    segments.mutable_conversion_segment(0)->mutable_candidate(0)->cost = 3696;
    segments.mutable_conversion_segment(0)->mutable_candidate(1)->cost = 3791;
    segments.mutable_conversion_segment(0)->mutable_candidate(2)->cost = 3946;
    rewriter_.Rewrite(RequestWithField(config, "notepad.exe", field),
                      &segments);
    return Values(segments).front();
  };
  EXPECT_EQ(convert(""), "公園");
  EXPECT_EQ(convert("よろしくお願いします。"), "公園");
  EXPECT_EQ(convert("昨日のライブ、チケット取れてよかった。"), "公演");
  EXPECT_EQ(convert("来週のセミナーの講師が決まりました。"), "講演");
  EXPECT_EQ(convert("犬と散歩してきた。"), "公園");
  // 標準変換 and sakiyomi off: the dictionary order.
  config.set_run_with_you_plain_mode(true);
  EXPECT_EQ(convert("昨日のライブ、チケット取れてよかった。"), "公園");
  config.set_run_with_you_plain_mode(false);
  config.set_run_with_you_continuation(false);
  EXPECT_EQ(convert("昨日のライブ、チケット取れてよかった。"), "公園");
}

TEST_F(RunWithYouRewriterTest, TimeWordAtTheStartOfAPastSentence) {
  config::Config config;
  prediction::TopicMemory::Global().Clear();
  const auto convert = [&](const std::string& field, const std::string& rest) {
    Segments segments = KinouSentence(rest);
    rewriter_.Rewrite(RequestWithField(config, "notepad.exe", field),
                      &segments);
    return Values(segments).front();
  };
  // 「きのうは忙しかった」: the day, with no context and ordinary context.
  EXPECT_EQ(convert("", "いそがしかった"), "昨日は");
  EXPECT_EQ(convert("おつかれさま。", "いそがしかった"), "昨日は");
  EXPECT_EQ(convert("", "たのしかったね"), "昨日は");
  EXPECT_EQ(convert("", ""), "昨日は");
  // Not about the past: the dictionary order stays.
  EXPECT_EQ(convert("", "べんりです"), "機能は");
  // Not at the start of a sentence.
  EXPECT_EQ(convert("この", "いそがしかった"), "機能は");
  // About settings: the feature, even in the past tense...
  EXPECT_EQ(convert("設定画面のオプションを開いた。", "つかえなかった"),
            "機能は");
  EXPECT_EQ(convert("設定画面のオプションを開いた。", "なかった"), "機能は");
  // ...but a busy day is still a day.
  EXPECT_EQ(convert("設定画面のオプションを開いた。", "いそがしかった"),
            "昨日は");
}

TEST_F(RunWithYouRewriterTest, ChoiceIsRememberedPerApplication) {
  config::Config config;
  const auto finish = [&](const std::string& exe, const std::string& value) {
    // The converter's own first choice is 伊藤 everywhere.
    Segments shown = OneSegment("いとう", {"伊藤", "伊東", "いとう"});
    rewriter_.Rewrite(
        Request(ConversionRequest::CONVERSION, exe, "", "", config), &shown);
    Segments committed = OneSegment("いとう", {value});
    rewriter_.Finish(
        Request(ConversionRequest::CONVERSION, exe, "", "", config), committed);
  };
  finish("slack.exe", "伊藤");
  finish("slack.exe", "伊藤");
  finish("discord.exe", "伊東");
  finish("discord.exe", "伊東");
  const auto convert = [&](const std::string& exe) {
    Segments segments = OneSegment("いとう", {"伊藤", "伊東", "いとう"});
    rewriter_.Rewrite(
        Request(ConversionRequest::CONVERSION, exe, "", "", config),
        &segments);
    return Values(segments);
  };
  EXPECT_EQ(convert("slack.exe").front(), "伊藤");
  EXPECT_EQ(convert("discord.exe").front(), "伊東");
  EXPECT_EQ(convert("notepad.exe").front(), "伊藤");  // untouched
  // Switched off: nothing is reordered.
  config.set_run_with_you_app_learning(false);
  EXPECT_EQ(convert("discord.exe").front(), "伊藤");
}

TEST_F(RunWithYouRewriterTest, ReturnToKanaIsLearnedAtOnceAndAppliedToLive) {
  config::Config config;
  Segments first = OneSegment("かのじょ", {"彼女", "かのじょ"});
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
      &first);
  Segments committed = OneSegment("かのじょ", {"かのじょ"});
  committed.mutable_conversion_segment(0)->mutable_candidate(0)->attributes |=
      converter::Attribute::RERANKED;
  rewriter_.Finish(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
      committed);
  EXPECT_EQ(RunWithYouRewriter::TakeLearnedNotice(),
            "notepad では、「かのじょ」を「かのじょ」にすると覚えました");
  EXPECT_EQ(RunWithYouRewriter::TakeLearnedNotice(), "");  // taken once
  Segments live = OneSegment("かのじょ", {"彼女", "かのじょ"});
  EXPECT_TRUE(rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
      &live));
  EXPECT_EQ(Values(live).front(), "かのじょ");
  // Another application keeps the normal result.
  Segments other = OneSegment("かのじょ", {"彼女", "かのじょ"});
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "line.exe", "", "", config),
      &other);
  EXPECT_EQ(Values(other).front(), "彼女");
}

TEST_F(RunWithYouRewriterTest, BrowserSiteIsPartOfTheKey) {
  config::Config config;
  for (int i = 0; i < 2; ++i) {
    Segments shown = OneSegment("いとう", {"伊藤", "伊東"});
    rewriter_.Rewrite(Request(ConversionRequest::CONVERSION, "chrome.exe",
                              "ホーム / X - Google Chrome", "", config),
                      &shown);
    Segments committed = OneSegment("いとう", {"伊東"});
    rewriter_.Finish(Request(ConversionRequest::CONVERSION, "chrome.exe",
                             "ホーム / X - Google Chrome", "", config),
                     committed);
  }
  Segments on_x = OneSegment("いとう", {"伊藤", "伊東"});
  rewriter_.Rewrite(Request(ConversionRequest::CONVERSION, "chrome.exe",
                            "ホーム / X - Google Chrome", "", config),
                    &on_x);
  EXPECT_EQ(Values(on_x).front(), "伊東");
  Segments elsewhere = OneSegment("いとう", {"伊藤", "伊東"});
  rewriter_.Rewrite(Request(ConversionRequest::CONVERSION, "chrome.exe",
                            "Gmail", "", config),
                    &elsewhere);
  EXPECT_EQ(Values(elsewhere).front(), "伊藤");
}

TEST_F(RunWithYouRewriterTest, AcceptedResultsAreNeverLearned) {
  config::Config config;
  for (int i = 0; i < 5; ++i) {
    Segments shown = OneSegment("かのじょ", {"彼女", "かのじょ"});
    rewriter_.Rewrite(
        Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
        &shown);
    Segments committed = OneSegment("かのじょ", {"彼女"});
    rewriter_.Finish(
        Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
        committed);
  }
  EXPECT_EQ(AppConversionMemory::Global().size(), 0);
  // A different first choice later is not forced back.
  Segments later = OneSegment("かのじょ", {"かのじょ", "彼女"});
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
      &later);
  EXPECT_EQ(Values(later).front(), "かのじょ");
}

TEST_F(RunWithYouRewriterTest, NothingLearnedInPrivateOrPasswordFields) {
  config::Config config;
  Segments committed = OneSegment("いとう", {"伊東"});
  commands::Context context;
  context.set_application_exe_name("slack.exe");
  context.set_is_private_input(true);
  composer::Composer composer;
  const ConversionRequest request = ConversionRequestBuilder()
                                        .SetComposer(composer)
                                        .SetContext(context)
                                        .SetConfig(config)
                                        .Build();
  rewriter_.Finish(request, committed);
  rewriter_.Finish(request, committed);
  EXPECT_EQ(AppConversionMemory::Global().size(), 0);
}

TEST_F(RunWithYouRewriterTest, NumberStyleChangesOnlyTheFirstCandidate) {
  config::Config config;
  // The number as typed stays first; the comma form stays on the list.
  Segments segments = OneSegment("25000", {"25000", "25,000", "２５，０００"});
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
      &segments);
  EXPECT_EQ(Values(segments),
            (std::vector<std::string>{"25000", "25,000", "２５，０００"}));
  // A comma form that came first (for example from an old habit) goes back
  // to second.
  Segments id = OneSegment("12345678", {"12,345,678", "12345678"});
  EXPECT_TRUE(rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
      &id));
  EXPECT_EQ(Values(id),
            (std::vector<std::string>{"12345678", "12,345,678"}));
  // A missing comma form is added as the second candidate.
  Segments bare = OneSegment("25000", {"25000"});
  EXPECT_TRUE(rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
      &bare));
  EXPECT_EQ(Values(bare), (std::vector<std::string>{"25000", "25,000"}));
  // A single digit is full-width, two digits half-width.
  Segments one = OneSegment("1", {"1", "１", "一"});
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
      &one);
  EXPECT_EQ(Values(one).front(), "１");
  Segments two = OneSegment("12", {"１２", "12"});
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
      &two);
  EXPECT_EQ(Values(two).front(), "12");
  // A year has no comma; a number missing from the list is inserted.
  Segments year = OneSegment("2026", {"２０２６", "二千二十六"});
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
      &year);
  EXPECT_EQ(Values(year).front(), "2026");
  EXPECT_EQ(Values(year).size(), 3);
  // Spreadsheets default to no comma.
  Segments sheet = OneSegment("25000", {"25000", "25,000"});
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "excel.exe", "", "", config),
      &sheet);
  EXPECT_EQ(Values(sheet).front(), "25000");
}

TEST_F(RunWithYouRewriterTest, NumberStyleSwitchesAndPrecedingText) {
  config::Config off;
  off.set_run_with_you_number_format(false);
  Segments untouched = OneSegment("25000", {"25000", "25,000"});
  EXPECT_FALSE(rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", off),
      &untouched));
  EXPECT_EQ(Values(untouched).front(), "25000");
  config::Config no_comma;
  no_comma.set_run_with_you_number_comma(false);
  Segments plain = OneSegment("25000", {"25,000", "25000"});
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", no_comma),
      &plain);
  EXPECT_EQ(Values(plain).front(), "25000");
  // After a postal mark no comma is used.
  config::Config config;
  commands::Context context;
  context.set_application_exe_name("notepad.exe");
  context.set_preceding_text("〒");
  composer::Composer composer;
  const ConversionRequest request = ConversionRequestBuilder()
                                        .SetComposer(composer)
                                        .SetContext(context)
                                        .SetConfig(config)
                                        .SetRequestType(ConversionRequest::CONVERSION)
                                        .Build();
  Segments postal = OneSegment("1000001", {"1,000,001", "1000001"});
  rewriter_.Rewrite(request, &postal);
  EXPECT_EQ(Values(postal).front(), "1000001");
  // Digits are never put into the per-reading application memory.
  EXPECT_EQ(AppConversionMemory::Global().size(), 0);
}

TEST_F(RunWithYouRewriterTest, NumberCorrectionsAreLearnedPerApplication) {
  RunWithYouRewriter::TakeLearnedNotice();  // left by an earlier test
  config::Config config;
  std::string notice;
  // Picking the comma form is not learned: the number as typed stays first.
  for (int i = 0; i < 3; ++i) {
    Segments shown = OneSegment("25000", {"25000", "25,000"});
    rewriter_.Rewrite(
        Request(ConversionRequest::CONVERSION, "memo.exe", "", "", config),
        &shown);
    Segments committed = OneSegment("25000", {"25,000"});
    rewriter_.Finish(
        Request(ConversionRequest::CONVERSION, "memo.exe", "", "", config),
        committed);
    const std::string taken = RunWithYouRewriter::TakeLearnedNotice();
    if (!taken.empty()) notice = taken;
  }
  EXPECT_EQ(notice, "");
  Segments after = OneSegment("25000", {"25000", "25,000"});
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "memo.exe", "", "", config),
      &after);
  EXPECT_EQ(Values(after).front(), "25000");
  // The width of a single digit is still learned per application.
  for (int i = 0; i < 3; ++i) {
    Segments shown = OneSegment("1", {"1", "１"});
    rewriter_.Rewrite(
        Request(ConversionRequest::CONVERSION, "memo.exe", "", "", config),
        &shown);
    Segments committed = OneSegment("1", {"1"});
    rewriter_.Finish(
        Request(ConversionRequest::CONVERSION, "memo.exe", "", "", config),
        committed);
    const std::string taken = RunWithYouRewriter::TakeLearnedNotice();
    if (!taken.empty()) notice = taken;
  }
  EXPECT_FALSE(notice.empty());
  Segments one = OneSegment("1", {"１", "1"});
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "memo.exe", "", "", config),
      &one);
  EXPECT_EQ(Values(one).front(), "1");
  // Other applications are not affected.
  Segments other = OneSegment("1", {"1", "１"});
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "slack.exe", "", "", config),
      &other);
  EXPECT_EQ(Values(other).front(), "１");
  // Accepting the proposal is never a correction.
  EXPECT_EQ(AppConversionMemory::Global().size(), 0);
}

TEST_F(RunWithYouRewriterTest, TypoSuggestionIsAddedAfterTheFirstCandidate) {
  config::Config config;
  // "saiyop": the live conversion result stays first, "最初" is offered.
  Segments segments = OneSegment("さいよp", {"再夜p", "採用p"});
  EXPECT_TRUE(rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "saiyop",
              config),
      &segments));
  const std::vector<std::string> values = Values(segments);
  ASSERT_GE(values.size(), 3u);
  EXPECT_EQ(values[0], "再夜p");
  EXPECT_EQ(values[1], "最初");
  EXPECT_EQ(segments.conversion_segment(0).candidate(1).description, "もしかして");
  // Switched off: untouched.
  config.set_run_with_you_typo_suggest(false);
  Segments off = OneSegment("さいよp", {"再夜p", "採用p"});
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "saiyop",
              config),
      &off);
  EXPECT_EQ(Values(off), (std::vector<std::string>{"再夜p", "採用p"}));
  // A correctly typed word is left alone.
  config.set_run_with_you_typo_suggest(true);
  Segments fine = OneSegment("さいしょ", {"最初"});
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "saisyo",
              config),
      &fine);
  EXPECT_EQ(Values(fine), (std::vector<std::string>{"最初"}));
}

TEST_F(RunWithYouRewriterTest, RetypedSlipIsLearnedAndShownFirstNextTime) {
  config::Config config;
  // The slip is on screen, then the user retypes and commits the right word.
  Segments slip = OneSegment("さいよp", {"再夜p"});
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "saiyop",
              config),
      &slip);
  Segments committed = OneSegment("さいしょ", {"最初"});
  rewriter_.Finish(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "saisyo",
              config),
      committed);
  EXPECT_NE(RunWithYouRewriter::TakeLearnedNotice().find("最初"),
            std::string::npos);
  EXPECT_EQ(TypoLearned::Global().Lookup("saiyop"),
            std::vector<std::string>{"最初"});
  // Next time the slip gives the learned word first among the suggestions,
  // even without a leftover letter.
  Segments again = OneSegment("さいよぷ", {"再夜ぷ"});
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "saiyop",
              config),
      &again);
  EXPECT_EQ(Values(again)[1], "最初");
}

TEST_F(RunWithYouRewriterTest, SlipOfWordOutsideTheBuiltInListIsLearned) {
  config::Config config;
  // つぺっく typed (a plain kana word, no leftover letter), deleted; then
  // スペック is typed (it is on screen too) and committed.
  Segments slip = OneSegment("つぺっく", {"つぺっく"});
  rewriter_.Rewrite(
      Request(ConversionRequest::SUGGESTION, "notepad.exe", "", "tupekku",
              config),
      &slip);
  Segments right = OneSegment("すぺっく", {"スペック"});
  rewriter_.Rewrite(
      Request(ConversionRequest::SUGGESTION, "notepad.exe", "", "supekku",
              config),
      &right);
  Segments committed = OneSegment("すぺっく", {"スペック"});
  rewriter_.Finish(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "supekku",
              config),
      committed);
  EXPECT_EQ(TypoLearned::Global().Lookup("tupekku"),
            std::vector<std::string>{"スペック"});
  // The correctly typed word is not paired with itself.
  EXPECT_TRUE(TypoLearned::Global().Lookup("supekku").empty());
  // Typing the slip again offers it, in the suggestion list and in the
  // conversion list.
  for (const auto type :
       {ConversionRequest::SUGGESTION, ConversionRequest::CONVERSION}) {
    Segments again = OneSegment("つぺっく", {"つぺっく"});
    rewriter_.Rewrite(
        Request(type, "notepad.exe", "", "tupekku", config), &again);
    ASSERT_GE(Values(again).size(), 2u);
    EXPECT_EQ(Values(again)[1], "スペック");
  }
}

TEST_F(RunWithYouRewriterTest, KanaToRomajiHelper) {
  EXPECT_EQ(prediction::KanaToRomaji("すぺっく"), "supekku");
  EXPECT_EQ(prediction::KanaToRomaji("スペック"), "supekku");
  EXPECT_EQ(prediction::KanaToRomaji("きょうと"), "kyouto");
  EXPECT_EQ(prediction::KanaToRomaji("こんいん"), "konninn");
  EXPECT_EQ(prediction::KanaToRomaji("漢字"), "");
}

// ---------------------------------------------------------------------------
// Stage 4: the rewrite menu (reconversion of a selected sentence).
static ConversionRequest ReconvertRequest(const std::string& source,
                                          const std::string& exe,
                                          const config::Config& config) {
  commands::Context context;
  if (!exe.empty()) context.set_application_exe_name(exe);
  composer::Composer composer;
  composer.set_source_text(source);
  return ConversionRequestBuilder()
      .SetComposer(composer)
      .SetContext(context)
      .SetConfig(config)
      .SetRequestType(ConversionRequest::CONVERSION)
      .Build();
}

static Segments ThreeSegments() {
  Segments segments;
  const char* keys[] = {"ぶちょうが", "しりょうを", "みました"};
  const char* values[] = {"部長が", "資料を", "見ました"};
  for (int i = 0; i < 3; ++i) {
    Segment* segment = segments.push_back_segment();
    segment->set_key(keys[i]);
    converter::Candidate* c = segment->add_candidate();
    c->key = keys[i];
    c->content_key = keys[i];
    c->value = values[i];
    c->content_value = values[i];
    c->cost = 1000;
  }
  return segments;
}

TEST_F(RunWithYouRewriterTest, RewriteMenuMergesASentenceAndPutsRewritesFirst) {
  config::Config config;
  Segments segments = ThreeSegments();
  EXPECT_TRUE(rewriter_.Rewrite(
      ReconvertRequest("部長が資料を見ました。", "outlook.exe", config),
      &segments));
  ASSERT_EQ(segments.conversion_segments_size(), 1u);
  const std::vector<std::string> values = Values(segments);
  ASSERT_GE(values.size(), 3u);
  // The guessed addressee (boss, from the word in the sentence) is first.
  EXPECT_EQ(values[0], "部長が資料をご覧になりました。");
  const Segment& segment = segments.conversion_segment(0);
  EXPECT_EQ(segment.key(), "ぶちょうがしりょうをみました");
  EXPECT_NE(segment.candidate(0).description.find("おすすめ"),
            std::string::npos);
  // The original text and the converter's own result stay on the list.
  bool original = false;
  bool converter_result = false;
  for (const std::string& v : values) {
    if (v == "部長が資料を見ました。") original = true;
    if (v == "部長が資料を見ました") converter_result = true;
  }
  EXPECT_TRUE(original);
  EXPECT_TRUE(converter_result);
  // Nothing of it is learned.
  EXPECT_TRUE(segment.candidate(0).attributes &
              converter::Attribute::NO_LEARNING);
}

TEST_F(RunWithYouRewriterTest, RewriteMenuLeavesPlainReconversionAlone) {
  config::Config config;
  // A word the rules do not rewrite: the per-segment candidates stay.
  Segments segments = ThreeSegments();
  EXPECT_FALSE(rewriter_.Rewrite(
      ReconvertRequest("部長資料", "outlook.exe", config), &segments));
  EXPECT_EQ(segments.conversion_segments_size(), 3u);
  // No source text (ordinary typing): nothing.
  Segments typed = ThreeSegments();
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
      &typed);
  EXPECT_EQ(typed.conversion_segments_size(), 3u);
}

TEST_F(RunWithYouRewriterTest, RewriteMenuOffBySetting) {
  config::Config config;
  config.set_run_with_you_rewrite_menu(false);
  Segments segments = ThreeSegments();
  rewriter_.Rewrite(
      ReconvertRequest("部長が資料を見ました。", "outlook.exe", config),
      &segments);
  EXPECT_EQ(segments.conversion_segments_size(), 3u);
  config.set_run_with_you_rewrite_menu(true);
  config.set_run_with_you_continuation(false);
  Segments master_off = ThreeSegments();
  rewriter_.Rewrite(
      ReconvertRequest("部長が資料を見ました。", "outlook.exe", config),
      &master_off);
  EXPECT_EQ(master_off.conversion_segments_size(), 3u);
}

TEST_F(RunWithYouRewriterTest, RewriteMenuSingleSegmentKeepsUsualCandidates) {
  config::Config config;
  Segments segments = OneSegment("あしたはいくよ", {"明日は行くよ"});
  EXPECT_TRUE(rewriter_.Rewrite(
      ReconvertRequest("明日は行くよ", "notepad.exe", config), &segments));
  const std::vector<std::string> values = Values(segments);
  ASSERT_GE(values.size(), 2u);
  EXPECT_EQ(values[0], "明日は行きますよ");
  EXPECT_EQ(values.back(), "明日は行くよ");
}

// ---------------------------------------------------------------------------
// Stage 4: auxiliary words in hiragana.
static Segments TeMoIi() {
  Segments segments;
  auto add = [&](const char* key, std::vector<const char*> values) {
    Segment* segment = segments.push_back_segment();
    segment->set_key(key);
    for (const char* v : values) {
      converter::Candidate* c = segment->add_candidate();
      c->key = key;
      c->content_key = key;
      c->value = v;
      c->content_value = v;
      c->cost = 1000;
    }
  };
  add("たべても", {"食べても"});
  add("いい", {"良い", "好い", "いい"});
  return segments;
}

TEST_F(RunWithYouRewriterTest, KanaHelpersPutHiraganaFirst) {
  config::Config config;
  Segments segments = TeMoIi();
  EXPECT_TRUE(rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
      &segments));
  EXPECT_EQ(segments.conversion_segment(1).candidate(0).value, "いい");
  // The first segment is untouched.
  EXPECT_EQ(segments.conversion_segment(0).candidate(0).value, "食べても");
}

TEST_F(RunWithYouRewriterTest, KanaHelpersKeepTheLiveConversionResult) {
  config::Config config;
  config.set_use_live_conversion(true);
  Segments segments = TeMoIi();
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
      &segments);
  // The first candidate (what live conversion shows) is unchanged; the
  // hiragana is the second.
  EXPECT_EQ(segments.conversion_segment(1).candidate(0).value, "良い");
  EXPECT_EQ(segments.conversion_segment(1).candidate(1).value, "いい");
}

TEST_F(RunWithYouRewriterTest, KanaHelpersOffBySetting) {
  config::Config config;
  config.set_run_with_you_kana_helpers(false);
  Segments segments = TeMoIi();
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
      &segments);
  EXPECT_EQ(segments.conversion_segment(1).candidate(0).value, "良い");
}

TEST_F(RunWithYouRewriterTest, KanaHelpersYieldToWhatTheUserChoseTwice) {
  config::Config config;
  // The user wants 良い after ても here: chosen twice in this application.
  for (int i = 0; i < 2; ++i) {
    Segments committed = TeMoIi();
    rewriter_.Rewrite(
        Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
        &committed);
    Segment* second = committed.mutable_conversion_segment(1);
    for (size_t k = 0; k < second->candidates_size(); ++k) {
      if (second->candidate(k).value == "良い") {
        second->move_candidate(static_cast<int>(k), 0);
        break;
      }
    }
    rewriter_.Finish(
        Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
        committed);
  }
  Segments again = TeMoIi();
  rewriter_.Rewrite(
      Request(ConversionRequest::CONVERSION, "notepad.exe", "", "", config),
      &again);
  EXPECT_EQ(again.conversion_segment(1).candidate(0).value, "良い");
}

// "sakiyomi の機能をまとめてオフ" (run_with_you_continuation off): every
// helper of this rewriter stays out, even with its own setting on, and nothing
// is learned.
TEST_F(RunWithYouRewriterTest, MasterSwitchStopsEveryHelper) {
  RunWithYouRewriter::TakeLearnedNotice();  // left by an earlier test
  CopyHistory::Global().Add("コピーした文章", 100);
  config::Config config;
  config.set_run_with_you_continuation(false);
  const auto unchanged = [&](Segments segments, const std::string& exe,
                             const std::string& raw,
                             ConversionRequest::RequestType type) {
    const std::vector<std::string> before = Values(segments);
    rewriter_.Rewrite(Request(type, exe, "", raw, config), &segments);
    return Values(segments) == before;
  };
  EXPECT_TRUE(unchanged(OneSegment("こぴー", {"コピー"}), "", "",
                        ConversionRequest::SUGGESTION));
  EXPECT_TRUE(unchanged(OneSegment("みーてぃんぐ", {"ミーティング"}),
                        "winword.exe", "meeting",
                        ConversionRequest::CONVERSION));
  EXPECT_TRUE(unchanged(OneSegment("25000", {"25000", "25,000"}),
                        "notepad.exe", "", ConversionRequest::CONVERSION));
  EXPECT_TRUE(unchanged(OneSegment("さいよp", {"再夜p", "採用p"}),
                        "notepad.exe", "saiyop",
                        ConversionRequest::CONVERSION));
  EXPECT_TRUE(
      unchanged(TeMoIi(), "notepad.exe", "", ConversionRequest::CONVERSION));
  // A correction is not learned either.
  for (int i = 0; i < 2; ++i) {
    Segments shown = OneSegment("いとう", {"伊藤", "伊東"});
    rewriter_.Rewrite(Request(ConversionRequest::CONVERSION, "notepad.exe", "",
                              "", config),
                      &shown);
    rewriter_.Finish(Request(ConversionRequest::CONVERSION, "notepad.exe", "",
                             "", config),
                     OneSegment("いとう", {"伊東"}));
  }
  EXPECT_EQ(AppConversionMemory::Global().size(), 0);
  EXPECT_EQ(RunWithYouRewriter::TakeLearnedNotice(), "");
}

}  // namespace
}  // namespace mozc
