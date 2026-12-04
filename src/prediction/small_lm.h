// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
//
// sakiyomi tier (b), "small AI": a small local language model (llm-jp-3-150m,
// Q4_K_M, run by a second llama-server) that guesses how the text goes on.
// It never sits on the typing path:
//   * RequestAsync(context) only stores the request and wakes a worker thread;
//   * Lookup(context) only reads a cache;
//   * if the answer is not there at the next key, that key simply goes without.
// The continuation is used to move the candidates that agree with it up while
// kana are typed (DictionaryPredictor::MaybeBoostSmallLmCandidates), which also
// improves the gray text because that is picked from the candidates.
// Off by default (setting run_with_you_small_lm); stops by itself on a slow PC.

#ifndef MOZC_PREDICTION_SMALL_LM_H_
#define MOZC_PREDICTION_SMALL_LM_H_

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "absl/strings/string_view.h"

namespace mozc::prediction {

class SmallLmBackend {
 public:
  virtual ~SmallLmBackend() = default;
  // True when the model can be used (file present, runtime found). Must be
  // cheap; it is called from the typing path.
  virtual bool IsAvailable() const = 0;
  // Blocking; called only on the worker thread (or inline in the synchronous
  // test mode). Writes the raw continuation of `context`. Returns false on any
  // failure; `*timed_out` tells a timeout apart from other failures.
  virtual bool Complete(const std::string& context, uint32_t timeout_msec,
                        std::string* continuation, bool* timed_out) = 0;
};

class SmallLm {
 public:
  // The model is asked for at most this long (the wire timeout) ...
  static constexpr uint32_t kRequestTimeoutMsec = 150;
  // ... and is switched off when the median of the last kWindow requests is
  // at least this slow.
  static constexpr uint32_t kBudgetMsec = 150;
  static constexpr size_t kWindow = 20;
  // Before the first answer (the model is still loading) failures are not
  // counted as slowness; after this many the tier gives up.
  static constexpr int kMaxFailuresBeforeFirstAnswer = 40;
  // Characters of the text before the cursor that are sent.
  static constexpr size_t kContextChars = 120;
  // Longest continuation that is kept (characters).
  static constexpr size_t kMaxContinuationChars = 16;
  static constexpr int kMaxCostBonus = 300;

  static SmallLm& Global();

  SmallLm();
  ~SmallLm();
  SmallLm(const SmallLm&) = delete;
  SmallLm& operator=(const SmallLm&) = delete;

  // Backend and factory. The factory is called (once) when the setting is on
  // and there is no backend yet.
  void SetBackend(std::shared_ptr<SmallLmBackend> backend);
  void SetBackendFactory(
      std::function<std::shared_ptr<SmallLmBackend>()> factory);

  // Called with the reason when the tier stops itself, and with "" when it is
  // switched on again (the settings dialog shows it).
  void SetStatusSink(std::function<void(const std::string&)> sink);

  // The setting. Turning it on again (off -> on) forgets an automatic stop.
  void Configure(bool enabled);
  // True when requests are made and answers are used.
  bool IsActive();
  bool AutoStopped() const;
  // One line for the settings dialog ("", "running, median 80 ms", "stopped:
  // too slow (median 210 ms)", ...).
  std::string StatusText() const;

  // Non-blocking. The latest request replaces an older one that has not been
  // started yet.
  void RequestAsync(const std::string& context);
  // Non-blocking. The cleaned continuation for exactly this context, if
  // the model has answered.
  std::optional<std::string> Lookup(const std::string& context) const;

  // Tests / the evaluation harness: requests run inline (no thread).
  void SetSynchronousForTesting(bool synchronous);
  // The evaluation harness runs the model inline on a machine of unknown
  // speed; it must not stop itself half way.
  void SetAutoStopDisabledForTesting(bool disabled);
  void ResetForTesting();
  // For tests: pretend `latency_msec` was measured (drives the self-test).
  void RecordLatencyForTesting(uint32_t latency_msec, bool ok, bool timed_out);

  struct Stats {
    int requests = 0;
    int answers = 0;
    int timeouts = 0;
    int failures = 0;
    uint32_t median_msec = 0;
  };
  Stats GetStats() const;

  // The last kContextChars characters of `preceding_text`.
  static std::string NormalizeContext(absl::string_view preceding_text);
  // Strips leading blanks / line breaks, cuts at the first line break and at
  // kMaxContinuationChars. Returns "" when nothing useful is left.
  static std::string CleanContinuation(absl::string_view raw);
  // Cost bonus (0..kMaxCostBonus) for a candidate `value` given the model's
  // `continuation`: only candidates that are a beginning of it (2+ characters)
  // get one, and not a word that is already in `recent_text`.
  static int CostBonus(absl::string_view value, absl::string_view continuation,
                       absl::string_view recent_text);

 private:
  struct Entry {
    std::string context;
    std::string continuation;
  };

  void WorkerLoop();
  void Process(const std::string& context);
  void RecordLocked(uint32_t latency_msec, bool ok, bool timed_out);
  std::shared_ptr<SmallLmBackend> BackendLocked();

  mutable std::mutex mutex_;
  std::condition_variable cv_;
  std::shared_ptr<SmallLmBackend> backend_;
  std::function<std::shared_ptr<SmallLmBackend>()> factory_;
  bool factory_tried_ = false;
  bool enabled_ = false;
  bool auto_stopped_ = false;
  std::string stop_reason_;
  bool synchronous_ = false;
  bool auto_stop_disabled_ = false;
  std::function<void(const std::string&)> status_sink_;

  std::optional<std::string> pending_;
  std::string in_flight_;
  std::deque<Entry> cache_;  // newest last
  bool stop_ = false;
  std::thread worker_;

  bool answered_once_ = false;
  int failures_before_answer_ = 0;
  std::deque<uint32_t> latencies_;  // the last kWindow, msec
  int since_check_ = 0;
  Stats stats_;
  // Throttle for IsAvailable() (a file check) on the typing path.
  int64_t availability_checked_ms_ = 0;
  bool available_ = false;
};

}  // namespace mozc::prediction

#endif  // MOZC_PREDICTION_SMALL_LM_H_
