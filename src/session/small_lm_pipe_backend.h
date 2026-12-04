// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
//
// sakiyomi small AI on Windows: the small language model is served by a second
// instance of mozc_zenz_scorer.exe (`--small-lm <model>`), reached through its
// own named pipe with the same client class and wire protocol as Zenz.
// Nothing here runs unless the user turned the setting on and downloaded the
// model.

#ifndef MOZC_SESSION_SMALL_LM_PIPE_BACKEND_H_
#define MOZC_SESSION_SMALL_LM_PIPE_BACKEND_H_

#include <cstdint>
#include <string>

#include "prediction/small_lm.h"
#include "session/zenz_named_pipe_client.h"

namespace mozc {
namespace session {

class SmallLmPipeBackend : public prediction::SmallLmBackend {
 public:
  SmallLmPipeBackend();
  bool IsAvailable() const override;
  bool Complete(const std::string& context, uint32_t timeout_msec,
                std::string* continuation, bool* timed_out) override;

 private:
  ZenzNamedPipeClient client_;
};

// Tells prediction::SmallLm how to make the backend (once, when the setting is
// on and a backend is needed). Safe to call more than once.
void RegisterSmallLmPipeBackend();

}  // namespace session
}  // namespace mozc

#endif  // MOZC_SESSION_SMALL_LM_PIPE_BACKEND_H_
