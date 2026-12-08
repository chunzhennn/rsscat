#pragma once

#include <librss/error.hpp>
#include <librss/feed.hpp>
#include <librss/options.hpp>

#include <expected>
#include <string>

namespace librss {

[[nodiscard]] std::expected<std::string, Error>
serialize_rss2(const Feed& feed, const SerializeOptions& options = {});

[[nodiscard]] std::expected<std::string, Error>
serialize_atom1(const Feed& feed, const SerializeOptions& options = {});

[[nodiscard]] std::expected<std::string, Error>
serialize(const Feed& feed, FeedFormat target_format, const SerializeOptions& options = {});

[[nodiscard]] std::string format_timestamp_rfc822(Timestamp ts);
[[nodiscard]] std::string format_timestamp_rfc3339(Timestamp ts);

} // namespace librss
