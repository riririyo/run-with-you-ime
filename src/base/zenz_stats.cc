// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).

#include "base/zenz_stats.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "base/file_util.h"
#include "base/system_util.h"

namespace mozc {
namespace zenz_stats {
namespace {

std::mutex& Mutex() {
  static std::mutex m;
  return m;
}

std::map<std::string, long>& Counts() {
  static std::map<std::string, long> c;
  return c;
}

std::filesystem::path ToPath(const std::string& utf8) {
  return std::filesystem::u8path(utf8);
}

// Reason codes only: letters, digits, '_' and '-'.
std::string Sanitize(const std::string& in) {
  std::string out;
  for (const char c : in) {
    if (out.size() >= 48) break;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '_' || c == '-') {
      out.push_back(c);
    } else {
      out.push_back('_');
    }
  }
  return out.empty() ? "unknown" : out;
}

}  // namespace

std::string FilePath() {
  return FileUtil::JoinPath(SystemUtil::GetUserProfileDirectory(),
                            "zenz_status.txt");
}

void Record(const std::string& reason) {
  static auto last_write = std::chrono::steady_clock::time_point();
  std::lock_guard<std::mutex> lock(Mutex());
  ++Counts()[Sanitize(reason)];
  const auto now = std::chrono::steady_clock::now();
  if (last_write != std::chrono::steady_clock::time_point() &&
      now - last_write < std::chrono::seconds(1)) {
    return;
  }
  last_write = now;
  std::ofstream out(ToPath(FilePath()), std::ios::binary | std::ios::trunc);
  if (!out) return;
  for (const auto& [k, v] : Counts()) out << k << "=" << v << "\n";
}

std::string ReadSummary() {
  std::ifstream in(ToPath(FilePath()), std::ios::binary);
  if (!in) return "";
  std::vector<std::pair<long, std::string>> rows;
  std::string line;
  while (std::getline(in, line)) {
    const size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    rows.emplace_back(std::atol(line.c_str() + eq + 1), line.substr(0, eq));
  }
  std::sort(rows.begin(), rows.end(),
            [](const auto& a, const auto& b) { return a.first > b.first; });
  std::ostringstream ss;
  for (const auto& [n, k] : rows) ss << k << "=" << n << "\n";
  return ss.str();
}

}  // namespace zenz_stats
}  // namespace mozc
