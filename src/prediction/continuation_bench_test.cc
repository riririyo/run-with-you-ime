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


// Run with you: the speed budget of the continuation prediction.
//
// Every zero-query display (right after a commit) runs ContinuationDecoder::
// Decode(), and every commit runs RecordCommit(). Both must stay far below
// what a person can notice. The budget is 3 ms on average per call, measured
// here with the worst realistic setup: a long text before the cursor, a
// personal table, 2000 learned rows and a long suppression list. The numbers
// are printed as "RWY_BENCH ..." lines; the CI workflow copies them to the
// run annotations.

#include <algorithm>
#include <chrono>  // NOLINT
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>

#include "absl/strings/str_cat.h"
#include "composer/composer.h"
#include "prediction/app_tone.h"
#include "prediction/continuation_data.h"
#include "prediction/continuation_test_rows.h"
#include "prediction/continuation_decoder.h"
#include "prediction/continuation_user.h"
#include "prediction/result.h"
#include "prediction/topic_memory.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace mozc::prediction {
namespace {

constexpr double kBudgetMicroseconds = 3000.0;

struct Stats {
  double average = 0.0;
  double p99 = 0.0;
  double max = 0.0;
};

Stats Summarize(std::vector<double>* micros) {
  std::sort(micros->begin(), micros->end());
  Stats stats;
  double sum = 0.0;
  for (double m : *micros) sum += m;
  stats.average = sum / static_cast<double>(micros->size());
  stats.p99 = (*micros)[micros->size() * 99 / 100];
  stats.max = micros->back();
  return stats;
}

template <typename F>
Stats Measure(int rounds, F f) {
  std::vector<double> micros;
  micros.reserve(rounds);
  for (int i = 0; i < rounds; ++i) {
    const auto start = std::chrono::steady_clock::now();
    f(i);
    const auto end = std::chrono::steady_clock::now();
    micros.push_back(
        std::chrono::duration<double, std::micro>(end - start).count());
  }
  return Summarize(&micros);
}

void Report(const char* name, const Stats& stats) {
  std::printf("RWY_BENCH %s avg_us=%.1f p99_us=%.1f max_us=%.1f\n", name,
              stats.average, stats.p99, stats.max);
  std::fflush(stdout);
}

ConversionRequest MakeRequest(const std::string& exe,
                              const std::string& history,
                              const std::string& preceding,
                              const config::Config& config,
                              const composer::Composer& composer) {
  commands::Context context;
  context.set_application_exe_name(exe);
  if (!preceding.empty()) context.set_preceding_text(preceding);
  Result history_result;
  history_result.key = history;
  history_result.value = history;
  return ConversionRequestBuilder()
      .SetComposer(composer)
      .SetContext(context)
      .SetConfig(config)
      .SetHistoryResult(history_result)
      .Build();
}

class ContinuationBenchTest
    : public ::mozc::testing::TestWithTempUserProfile {
 protected:
  void SetUp() override {
    SetBuiltInRowsForTest(kContinuationTestRows);
    ContinuationUser::ClearAll();
    // The speed of the computation, not of the disk, is measured.
    ContinuationUser::SetPersistenceEnabled(false);
    TopicMemory::Global().Clear();
  }
  void TearDown() override {
    SetBuiltInRowsForTest("");
    ContinuationUser::ClearAll();
    ContinuationUser::SetPersistenceEnabled(true);
    ClearPersonalData();
    AppTone::ClearUserData();
    TopicMemory::Global().Clear();
  }
};

TEST_F(ContinuationBenchTest, DecodeAndRecordStayWithinTheBudget) {
  // A heavy user: a personal table, learned rows, a suppression list, many
  // application rows and a lively topic memory.
  std::string personal;
  for (int i = 0; i < 300; ++i) {
    absl::StrAppend(&personal, "assoc\t小沢健二\t自分の語", i, "\t", 10 + i % 60,
                    "\n");
    absl::StrAppend(&personal, "flow\tサッカー\t自分の言い回し", i, "\t",
                    10 + i % 60, "\n");
  }
  SetPersonalData(personal);
  std::string learned = "meta\tcommits\t300\n";
  for (int i = 0; i < 2000; ++i) {
    absl::StrAppend(&learned, "learn\t文脈", i % 50, "\t語", i, "\t", i % 7 - 3,
                    "\t", i % 3, "\t", i % 4, "\n");
  }
  ContinuationUser::SetLearnedData(learned);
  std::string suppress;
  for (int i = 0; i < 1000; ++i) absl::StrAppend(&suppress, "抑制語", i, "\n");
  ContinuationUser::SetSuppressData(suppress);
  std::string app_rows = "off\tnotepad.exe\n";
  for (int i = 0; i < 200; ++i) {
    absl::StrAppend(&app_rows, "app\tapp", i, ".exe\tcasual\n");
  }
  AppTone::SetUserData(app_rows);
  for (const char* topic :
       {"サッカー", "小沢健二", "東京", "会議", "プログラム", "大学"}) {
    TopicMemory::Global().Record(topic, ContinuationDecoder::NowSeconds(),
                                 "slack.exe");
  }

  const std::string long_text =
      "サッカーの試合でゴールを決めた、そのあと小沢健二のアルバムを聴きながら"
      "東京の街を歩いて、会議の資料をまとめるためにプログラムを書いた。"
      "大学の授業のあとで、サークルのメンバーと食事に行った。";
  struct Case {
    const char* exe;
    const char* history;
    std::string preceding;
  };
  const std::vector<Case> cases = {
      {"notepad.exe", "小沢健二の", ""},
      {"slack.exe", "明日の会議の件", ""},
      {"LINE.exe", "サッカーの", ""},
      {"claude.exe", "東京の", long_text},
      {"chrome.exe", "資料を送付しました。", long_text},
      {"WINWORD.EXE", "ありがとうございます", long_text},
  };

  composer::Composer composer;
  config::Config config;
  const ContinuationDecoder decoder;
  std::vector<ConversionRequest> requests;
  for (const Case& c : cases) {
    requests.push_back(
        MakeRequest(c.exe, c.history, c.preceding, config, composer));
  }

  // Warm up (first use of the tables).
  for (const ConversionRequest& r : requests) decoder.Decode(r);

  size_t shown = 0;
  const Stats decode = Measure(3000, [&](int i) {
    shown += decoder.Decode(requests[i % requests.size()]).size();
  });
  Report("decode", decode);
  EXPECT_GT(shown, 0);

  const Stats boost = Measure(3000, [&](int i) {
    decoder.TopicBoostWeights(requests[i % requests.size()],
                              ContinuationDecoder::NowSeconds());
  });
  Report("typing_boost", boost);

  Result committed;
  committed.key = committed.value = "アルバム";
  const Stats record = Measure(3000, [&](int i) {
    // Show, then commit: the full cycle of one candidate display.
    decoder.Decode(requests[i % requests.size()]);
    decoder.RecordCommit(requests[i % requests.size()], {committed});
  });
  Report("decode_and_record", record);

  EXPECT_LT(decode.average, kBudgetMicroseconds);
  EXPECT_LT(boost.average, kBudgetMicroseconds);
  // Decode + commit together.
  EXPECT_LT(record.average, kBudgetMicroseconds);
}

}  // namespace
}  // namespace mozc::prediction
