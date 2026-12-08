#pragma once

#include <chrono>
#include <cstdint>
#include <ctime>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace rsscat::time_util {

[[nodiscard]] inline std::int64_t now_epoch_sec() noexcept {
  return std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

[[nodiscard]] inline std::int64_t now_epoch_ms() noexcept {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

[[nodiscard]] inline std::string format_iso8601_utc(std::int64_t epoch_sec) {
  std::time_t t = static_cast<std::time_t>(epoch_sec);
  std::tm utc{};
  gmtime_r(&t, &utc);
  return std::format("{:04d}-{:02d}-{:02d}T{:02d}:{:02d}:{:02d}Z",
                     utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday,
                     utc.tm_hour, utc.tm_min, utc.tm_sec);
}

[[nodiscard]] inline std::string now_iso8601_utc() {
  return format_iso8601_utc(now_epoch_sec());
}

}  // namespace rsscat::time_util
