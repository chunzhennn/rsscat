#pragma once

#include <librss/error.hpp>
#include <librss/types.hpp>

#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace librss {

struct DiscoveredFeed {
    std::string url{};
    FeedFormat format_hint = FeedFormat::Unknown;
    std::string mime_type{};
    std::optional<std::string> title = std::nullopt;

    bool operator==(const DiscoveredFeed&) const = default;
};

[[nodiscard]] std::expected<std::vector<DiscoveredFeed>, Error>
discover_feeds(std::string_view html, std::string_view page_url = {});

[[nodiscard]] std::string resolve_url(std::string_view base_url, std::string_view relative_url);

} // namespace librss
