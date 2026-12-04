// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
//
// sakiyomi small AI: where the optional model comes from and where it lives.
// The model is NOT part of the installer; the user downloads it with a button
// (mozc_tool --mode=small_lm_download), which checks the size and SHA-256.

#ifndef MOZC_BASE_SMALL_LM_MODEL_H_
#define MOZC_BASE_SMALL_LM_MODEL_H_

#include <cstdint>
#include <string>

namespace mozc {
namespace small_lm_model {

// Release asset of this repository (llm-jp/llm-jp-3-150m, Apache-2.0, Q4_K_M).
inline constexpr char kUrl[] =
    "https://github.com/riririyo/run-with-you-ime/releases/download/"
    "small-lm-v1/llm-jp-3-150m-Q4_K_M.gguf";
inline constexpr char kSha256[] =
    "64a2504b178000bdaa39217c35c583c5fd225387da2780dc6532771771119706";
inline constexpr int64_t kBytes = 103276768;
inline constexpr char kFileName[] = "llm-jp-3-150m-Q4_K_M.gguf";

// <user profile>/small_lm
std::string Directory();
// <user profile>/small_lm/llm-jp-3-150m-Q4_K_M.gguf
std::string Path();
// The model file is there with exactly the expected size (a partial download
// is never renamed to its final name).
bool Present();

// One line written when the tier stops itself (and removed when the setting is
// turned on again), so that the settings dialog can show why. UTF-8.
std::string StatusFilePath();
void WriteStatus(const std::string& text);
std::string ReadStatus();
void ClearStatus();

}  // namespace small_lm_model
}  // namespace mozc

#endif  // MOZC_BASE_SMALL_LM_MODEL_H_
