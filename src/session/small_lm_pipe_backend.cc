// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).

#include "session/small_lm_pipe_backend.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

#include "absl/time/clock.h"
#include "absl/time/time.h"
#include "base/small_lm_model.h"
#include "prediction/small_lm.h"
#include "session/zenz_live_corrector.h"
#include "session/zenz_named_pipe_client.h"

#if defined(_WIN32)
#include <windows.h>
#endif  // _WIN32

namespace mozc {
namespace session {
namespace {

constexpr char kSmallLmPipeName[] = "\\\\.\\pipe\\mozc_zenz_scorer_smalllm";
constexpr uint32_t kMaxContinuationTokens = 8;

#if defined(_WIN32)
std::wstring ToWide(const std::string& utf8) {
  const int size = ::MultiByteToWideChar(
      CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
  if (size <= 0) return L"";
  std::wstring out(size, L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(),
                        static_cast<int>(utf8.size()), out.data(), size);
  return out;
}
#endif  // _WIN32

}  // namespace

SmallLmPipeBackend::SmallLmPipeBackend() {
#if defined(_WIN32)
  client_.SetScorerLaunchArguments(L"--small-lm \"" + ToWide(small_lm_model::Path()) +
                                   L"\"");
#endif  // _WIN32
}

bool SmallLmPipeBackend::IsAvailable() const {
#if defined(_WIN32)
  return small_lm_model::Present();
#else
  return false;
#endif  // _WIN32
}

bool SmallLmPipeBackend::Complete(const std::string& context,
                                  uint32_t timeout_msec,
                                  std::string* continuation, bool* timed_out) {
  ZenzLiveRequest request;
  request.generation = 1;
  request.key = "small_lm";
  request.prompt = context;
  request.pipe_name = kSmallLmPipeName;
  request.timeout_msec = timeout_msec;
  request.max_output_chars = kMaxContinuationTokens;
  request.issued_at = absl::Now();
  const ZenzLiveResponse response = client_.Convert(request);
  *timed_out = response.timeout;
  if (!response.ok) return false;
  *continuation = response.value;
  return true;
}

void RegisterSmallLmPipeBackend() {
  static std::once_flag once;
  std::call_once(once, [] {
    prediction::SmallLm::Global().SetStatusSink([](const std::string& text) {
      if (text.empty()) {
        small_lm_model::ClearStatus();
      } else {
        small_lm_model::WriteStatus(text);
      }
    });
    prediction::SmallLm::Global().SetBackendFactory(
        []() -> std::shared_ptr<prediction::SmallLmBackend> {
          return std::make_shared<SmallLmPipeBackend>();
        });
  });
}

}  // namespace session
}  // namespace mozc
