#pragma once

#include <librss/error.hpp>
#include <librss/types.hpp>

#include <expected>
#include <string>
#include <string_view>

namespace librss::detail {

[[nodiscard]] std::expected<Timestamp, Error> parse_feed_timestamp(std::string_view text);
[[nodiscard]] std::string format_rfc822_utc(Timestamp ts);
[[nodiscard]] std::string format_rfc3339_utc(Timestamp ts);

} // namespace librss::detail
