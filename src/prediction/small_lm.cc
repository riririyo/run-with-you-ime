// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).

#include "prediction/small_lm.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "base/util.h"

namespace mozc::prediction {
namespace {

int64_t SteadyNowMsec() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

constexpr size_t kCacheSize = 4;
constexpr int64_t kAvailabilityCheckMsec = 3000;
// Windows UTF-8 is 3 bytes per Japanese character; the recent-text window for
// the repeat rule is 300 characters.
constexpr size_t kRecentWindowBytes = 900;

std::string LastChars(absl::string_view text, size_t n) {
  const size_t len = Util::CharsLen(text);
  if (len <= n) return std::string(text);
  return std::string(Util::Utf8SubString(text, len - n, n));
}

std::string FirstChars(absl::string_view text, size_t n) {
  return std::string(Util::Utf8SubString(text, 0, n));
}

}  // namespace

SmallLm& SmallLm::Global() {
  // Never destroyed: the worker thread may still be in a pipe call when the
  // process exits.
  static SmallLm* instance = new SmallLm();
  return *instance;
}

SmallLm::SmallLm() = default;

SmallLm::~SmallLm() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stop_ = true;
  }
  cv_.notify_all();
  if (worker_.joinable()) worker_.join();
}

void SmallLm::SetBackend(std::shared_ptr<SmallLmBackend> backend) {
  std::lock_guard<std::mutex> lock(mutex_);
  backend_ = std::move(backend);
  availability_checked_ms_ = 0;
}

void SmallLm::SetBackendFactory(
    std::function<std::shared_ptr<SmallLmBackend>()> factory) {
  std::lock_guard<std::mutex> lock(mutex_);
  factory_ = std::move(factory);
  factory_tried_ = false;
}

void SmallLm::SetStatusSink(std::function<void(const std::string&)> sink) {
  std::lock_guard<std::mutex> lock(mutex_);
  status_sink_ = std::move(sink);
}

void SmallLm::Configure(bool enabled) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (enabled && !enabled_) {
    // Switched on again: forget an automatic stop and the old statistics.
    auto_stopped_ = false;
    stop_reason_.clear();
    answered_once_ = false;
    failures_before_answer_ = 0;
    latencies_.clear();
    since_check_ = 0;
    stats_ = Stats();
    cache_.clear();
    if (status_sink_) status_sink_("");
  }
  enabled_ = enabled;
}

std::shared_ptr<SmallLmBackend> SmallLm::BackendLocked() {
  if (backend_ == nullptr && factory_ && !factory_tried_) {
    factory_tried_ = true;
    backend_ = factory_();
  }
  return backend_;
}

bool SmallLm::IsActive() {
  std::shared_ptr<SmallLmBackend> backend;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!enabled_ || auto_stopped_) return false;
    backend = BackendLocked();
    if (backend == nullptr) return false;
    const int64_t now = SteadyNowMsec();
    if (availability_checked_ms_ != 0 &&
        now - availability_checked_ms_ < kAvailabilityCheckMsec) {
      return available_;
    }
    availability_checked_ms_ = now;
  }
  const bool available = backend->IsAvailable();
  std::lock_guard<std::mutex> lock(mutex_);
  available_ = available;
  return available;
}

bool SmallLm::AutoStopped() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return auto_stopped_;
}

std::string SmallLm::StatusText() const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (auto_stopped_) return absl::StrCat("stopped: ", stop_reason_);
  if (!enabled_) return "";
  if (stats_.answers == 0) return "waiting for the model";
  return absl::StrCat("running, median ", stats_.median_msec, " ms");
}

void SmallLm::SetSynchronousForTesting(bool synchronous) {
  std::lock_guard<std::mutex> lock(mutex_);
  synchronous_ = synchronous;
}

void SmallLm::SetAutoStopDisabledForTesting(bool disabled) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto_stop_disabled_ = disabled;
}

void SmallLm::ResetForTesting() {
  std::lock_guard<std::mutex> lock(mutex_);
  enabled_ = false;
  auto_stopped_ = false;
  stop_reason_.clear();
  answered_once_ = false;
  failures_before_answer_ = 0;
  latencies_.clear();
  since_check_ = 0;
  stats_ = Stats();
  cache_.clear();
  pending_.reset();
  availability_checked_ms_ = 0;
  available_ = false;
  factory_tried_ = false;
}

SmallLm::Stats SmallLm::GetStats() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return stats_;
}

std::optional<std::string> SmallLm::Lookup(const std::string& context) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (auto it = cache_.rbegin(); it != cache_.rend(); ++it) {
    if (it->context == context) {
      if (it->continuation.empty()) return std::nullopt;
      return it->continuation;
    }
  }
  return std::nullopt;
}

void SmallLm::RequestAsync(const std::string& context) {
  if (context.empty()) return;
  bool run_inline = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!enabled_ || auto_stopped_) return;
    for (const Entry& e : cache_) {
      if (e.context == context) return;  // already answered
    }
    if (in_flight_ == context) return;
    if (BackendLocked() == nullptr) return;
    if (synchronous_) {
      run_inline = true;
    } else {
      pending_ = context;
      if (!worker_.joinable()) {
        worker_ = std::thread([this] { WorkerLoop(); });
      }
    }
  }
  if (run_inline) {
    Process(context);
  } else {
    cv_.notify_one();
  }
}

void SmallLm::WorkerLoop() {
  for (;;) {
    std::string context;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      cv_.wait(lock, [this] { return stop_ || pending_.has_value(); });
      if (stop_) return;
      context = std::move(*pending_);
      pending_.reset();
    }
    Process(context);
  }
}

void SmallLm::Process(const std::string& context) {
  std::shared_ptr<SmallLmBackend> backend;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!enabled_ || auto_stopped_) return;
    backend = backend_;
    in_flight_ = context;
  }
  if (backend == nullptr) return;
  std::string raw;
  bool timed_out = false;
  const int64_t start = SteadyNowMsec();
  const bool ok = backend->Complete(context, kRequestTimeoutMsec, &raw,
                                    &timed_out);
  const uint32_t latency = static_cast<uint32_t>(SteadyNowMsec() - start);
  std::lock_guard<std::mutex> lock(mutex_);
  in_flight_.clear();
  if (!enabled_ || auto_stopped_) return;
  RecordLocked(latency, ok, timed_out);
  if (ok) {
    Entry entry{context, CleanContinuation(raw)};
    cache_.push_back(std::move(entry));
    while (cache_.size() > kCacheSize) cache_.pop_front();
  }
}

void SmallLm::RecordLatencyForTesting(uint32_t latency_msec, bool ok,
                                      bool timed_out) {
  std::lock_guard<std::mutex> lock(mutex_);
  RecordLocked(latency_msec, ok, timed_out);
}

void SmallLm::RecordLocked(uint32_t latency_msec, bool ok, bool timed_out) {
  ++stats_.requests;
  if (ok) {
    ++stats_.answers;
    answered_once_ = true;
  } else if (timed_out) {
    ++stats_.timeouts;
  } else {
    ++stats_.failures;
  }
  if (!answered_once_) {
    // The model is probably still loading: do not count this as slowness.
    if (++failures_before_answer_ >= kMaxFailuresBeforeFirstAnswer &&
        !auto_stop_disabled_) {
      auto_stopped_ = true;
      stop_reason_ = "the model did not answer";
      if (status_sink_) status_sink_(absl::StrCat("stopped: ", stop_reason_));
    }
    return;
  }
  // A timeout counts as slower than the budget.
  const uint32_t counted = ok ? latency_msec
                              : std::max(latency_msec, kBudgetMsec + 1);
  latencies_.push_back(counted);
  while (latencies_.size() > kWindow) latencies_.pop_front();
  std::vector<uint32_t> sorted(latencies_.begin(), latencies_.end());
  std::sort(sorted.begin(), sorted.end());
  stats_.median_msec = sorted[sorted.size() / 2];
  if (++since_check_ >= static_cast<int>(kWindow) &&
      latencies_.size() >= kWindow) {
    since_check_ = 0;
    if (stats_.median_msec >= kBudgetMsec && !auto_stop_disabled_) {
      auto_stopped_ = true;
      stop_reason_ = absl::StrCat("too slow on this PC (median ",
                                  stats_.median_msec, " ms)");
      if (status_sink_) status_sink_(absl::StrCat("stopped: ", stop_reason_));
    }
  }
}

// static
std::string SmallLm::NormalizeContext(absl::string_view preceding_text) {
  return LastChars(preceding_text, kContextChars);
}

// static
std::string SmallLm::CleanContinuation(absl::string_view raw) {
  size_t start = 0;
  while (start < raw.size() &&
         (raw[start] == ' ' || raw[start] == '\n' || raw[start] == '\r' ||
          raw[start] == '\t')) {
    ++start;
  }
  absl::string_view text = raw.substr(start);
  const size_t newline = text.find_first_of("\r\n");
  if (newline != absl::string_view::npos) text = text.substr(0, newline);
  // The model may emit the sentence-start marker of its tokenizer.
  while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
  return FirstChars(text, kMaxContinuationChars);
}

// static
int SmallLm::CostBonus(absl::string_view value, absl::string_view continuation,
                       absl::string_view recent_text) {
  if (value.empty() || continuation.empty()) return 0;
  const size_t len = Util::CharsLen(value);
  if (len < 2) return 0;
  if (continuation.substr(0, value.size()) != value) return 0;
  // Never boost what was just written (no loops).
  absl::string_view recent = recent_text;
  if (recent.size() > kRecentWindowBytes) {
    recent = recent.substr(recent.size() - kRecentWindowBytes);
  }
  if (recent.find(value) != absl::string_view::npos) return 0;
  return std::min(kMaxCostBonus, 150 + 50 * static_cast<int>(std::min<size_t>(len, 3)));
}

}  // namespace mozc::prediction
