// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
//
// A tiny outcome counter for the Zenz correction, kept only as counts of
// reason codes ("applied", "zenz_async_timeout", "same_as_mozc", ...) in a
// small text file in the user profile. No typed text is ever stored. The
// About dialog reads it so that the owner can see why Zenz does not change a
// conversion.

#ifndef MOZC_BASE_ZENZ_STATS_H_
#define MOZC_BASE_ZENZ_STATS_H_

#include <string>

namespace mozc {
namespace zenz_stats {

// Counts one outcome (thread safe, cheap; the file is rewritten at most once
// per second, plus the first outcome of a process).
void Record(const std::string& reason);

std::string FilePath();

// "reason=count" lines, most frequent first (for the About dialog).
std::string ReadSummary();

}  // namespace zenz_stats
}  // namespace mozc

#endif  // MOZC_BASE_ZENZ_STATS_H_
