// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).

#include "base/small_lm_model.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>

#include "base/file_util.h"
#include "base/system_util.h"

namespace mozc {
namespace small_lm_model {
namespace {

std::filesystem::path ToPath(const std::string& utf8) {
  return std::filesystem::u8path(utf8);
}

}  // namespace

std::string Directory() {
  return FileUtil::JoinPath(SystemUtil::GetUserProfileDirectory(), "small_lm");
}

std::string Path() { return FileUtil::JoinPath(Directory(), kFileName); }

bool Present() {
  std::error_code ec;
  const auto size = std::filesystem::file_size(ToPath(Path()), ec);
  return !ec && static_cast<int64_t>(size) == kBytes;
}

std::string StatusFilePath() {
  return FileUtil::JoinPath(Directory(), "status.txt");
}

void WriteStatus(const std::string& text) {
  FileUtil::CreateDirectory(Directory()).IgnoreError();
  std::ofstream out(ToPath(StatusFilePath()), std::ios::binary | std::ios::trunc);
  out << text;
}

std::string ReadStatus() {
  std::ifstream in(ToPath(StatusFilePath()), std::ios::binary);
  if (!in) return "";
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

void ClearStatus() {
  std::error_code ec;
  std::filesystem::remove(ToPath(StatusFilePath()), ec);
}

}  // namespace small_lm_model
}  // namespace mozc
