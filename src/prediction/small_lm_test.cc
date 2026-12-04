// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).

#include "prediction/small_lm.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>

#include "testing/gunit.h"

namespace mozc::prediction {
namespace {

class FakeBackend : public SmallLmBackend {
 public:
  bool IsAvailable() const override { return available; }
  bool Complete(const std::string& context, uint32_t, std::string* out,
                bool* timed_out) override {
    ++calls;
    last_context = context;
    if (delay_msec > 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(delay_msec));
    }
    *timed_out = false;
    if (!ok) return false;
    *out = reply;
    return true;
  }
  std::atomic<int> calls{0};
  std::string last_context;
  std::string reply = "会議の資料を共有します。";
  bool ok = true;
  bool available = true;
  int delay_msec = 0;
};

class SmallLmTest : public ::testing::Test {
 protected:
  void SetUp() override {
    lm_ = std::make_unique<SmallLm>();
    backend_ = std::make_shared<FakeBackend>();
    lm_->SetBackend(backend_);
    lm_->SetSynchronousForTesting(true);
    lm_->Configure(true);
  }
  std::unique_ptr<SmallLm> lm_;
  std::shared_ptr<FakeBackend> backend_;
};

TEST_F(SmallLmTest, AnswerIsCachedAndCleaned) {
  backend_->reply = "\n 会議の資料を共有します。\n次の行";
  EXPECT_TRUE(lm_->IsActive());
  EXPECT_FALSE(lm_->Lookup("明日の").has_value());
  lm_->RequestAsync("明日の");
  const auto cont = lm_->Lookup("明日の");
  ASSERT_TRUE(cont.has_value());
  EXPECT_EQ(*cont, "会議の資料を共有します。");
  // Asked once only.
  lm_->RequestAsync("明日の");
  EXPECT_EQ(backend_->calls, 1);
  EXPECT_FALSE(lm_->Lookup("別の文脈").has_value());
}

TEST_F(SmallLmTest, OffMeansNoRequestsAndNoAnswers) {
  lm_->Configure(false);
  EXPECT_FALSE(lm_->IsActive());
  lm_->RequestAsync("明日の");
  EXPECT_EQ(backend_->calls, 0);
  EXPECT_FALSE(lm_->Lookup("明日の").has_value());
}

TEST_F(SmallLmTest, NotActiveWithoutTheModelFile) {
  backend_->available = false;
  EXPECT_FALSE(lm_->IsActive());
}

TEST_F(SmallLmTest, AsyncRequestNeverBlocksTheCaller) {
  lm_->SetSynchronousForTesting(false);
  backend_->delay_msec = 300;
  const auto t0 = std::chrono::steady_clock::now();
  lm_->RequestAsync("明日の");
  lm_->RequestAsync("来週の");
  const auto elapsed = std::chrono::steady_clock::now() - t0;
  EXPECT_LT(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed)
                .count(),
            100);
  // Not there yet: the key goes without.
  EXPECT_FALSE(lm_->Lookup("来週の").has_value());
  for (int i = 0; i < 100 && !lm_->Lookup("来週の").has_value(); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  EXPECT_TRUE(lm_->Lookup("来週の").has_value());
}

TEST_F(SmallLmTest, StopsByItselfWhenTooSlow) {
  // Answered once, then 20 slow ones.
  lm_->RecordLatencyForTesting(50, true, false);
  for (size_t i = 0; i < SmallLm::kWindow; ++i) {
    lm_->RecordLatencyForTesting(200, true, false);
  }
  EXPECT_TRUE(lm_->AutoStopped());
  EXPECT_FALSE(lm_->IsActive());
  EXPECT_NE(lm_->StatusText().find("stopped"), std::string::npos);
  // Switching it off and on again clears the stop.
  lm_->Configure(false);
  lm_->Configure(true);
  EXPECT_FALSE(lm_->AutoStopped());
}

TEST_F(SmallLmTest, FastModelStaysOn) {
  for (size_t i = 0; i < SmallLm::kWindow * 3; ++i) {
    lm_->RecordLatencyForTesting(60, true, false);
  }
  EXPECT_FALSE(lm_->AutoStopped());
}

TEST_F(SmallLmTest, TimeoutsCountAsSlow) {
  lm_->RecordLatencyForTesting(50, true, false);
  for (size_t i = 0; i < SmallLm::kWindow; ++i) {
    lm_->RecordLatencyForTesting(150, false, true);
  }
  EXPECT_TRUE(lm_->AutoStopped());
}

TEST_F(SmallLmTest, FailuresWhileLoadingAreNotSlowness) {
  for (int i = 0; i < 30; ++i) {
    lm_->RecordLatencyForTesting(150, false, true);
  }
  EXPECT_FALSE(lm_->AutoStopped());
  // But a model that never answers is given up on.
  for (int i = 0; i < 20; ++i) {
    lm_->RecordLatencyForTesting(150, false, true);
  }
  EXPECT_TRUE(lm_->AutoStopped());
}

TEST(SmallLmHelpersTest, CostBonusAgreesOnlyWithABeginningOfTheGuess) {
  const std::string cont = "会議の資料を共有します";
  EXPECT_GT(SmallLm::CostBonus("会議", cont, ""), 0);
  EXPECT_GT(SmallLm::CostBonus("会議の資料", cont, ""),
            SmallLm::CostBonus("会議", cont, ""));
  EXPECT_LE(SmallLm::CostBonus("会議の資料", cont, ""),
            SmallLm::kMaxCostBonus);
  EXPECT_EQ(SmallLm::CostBonus("資料", cont, ""), 0);   // not a beginning
  EXPECT_EQ(SmallLm::CostBonus("会", cont, ""), 0);     // one character
  EXPECT_EQ(SmallLm::CostBonus("", cont, ""), 0);
  EXPECT_EQ(SmallLm::CostBonus("会議", "", ""), 0);
  // Already written a moment ago: never boosted (no loops).
  EXPECT_EQ(SmallLm::CostBonus("会議", cont, "昨日の会議で"), 0);
}

TEST(SmallLmHelpersTest, ContextAndContinuationLimits) {
  std::string long_text;
  for (int i = 0; i < 300; ++i) long_text += "あ";
  EXPECT_EQ(SmallLm::NormalizeContext(long_text).size(),
            SmallLm::kContextChars * 3);
  EXPECT_EQ(SmallLm::NormalizeContext("短い"), "短い");
  EXPECT_EQ(SmallLm::CleanContinuation("  \n"), "");
  std::string cont;
  for (int i = 0; i < 40; ++i) cont += "い";
  EXPECT_EQ(SmallLm::CleanContinuation(cont).size(),
            SmallLm::kMaxContinuationChars * 3);
}

}  // namespace
}  // namespace mozc::prediction
