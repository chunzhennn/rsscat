#include <librss/feed.hpp>

#include "text_utils.hpp"

#include <algorithm>

namespace librss {

std::optional<std::string_view> Item::primary_link() const noexcept {
    if (link && !link->empty()) {
        return std::string_view{*link};
    }
    for (const auto& l : links) {
        if (detail::iequals_ascii(l.rel, "alternate") && !l.href.empty()) {
            return std::string_view{l.href};
        }
    }
    for (const auto& l : links) {
        if (!l.href.empty()) {
            return std::string_view{l.href};
        }
    }
    if (id_is_permalink && id && !id->empty()) {
        return std::string_view{*id};
    }
    return std::nullopt;
}

std::optional<Timestamp> Item::latest_timestamp() const noexcept {
    if (updated && published) {
        return std::max(*updated, *published);
    }
    if (updated) {
        return updated;
    }
    return published;
}

std::optional<std::string_view> FeedMetadata::primary_link() const noexcept {
    if (link && !link->empty()) {
        return std::string_view{*link};
    }
    for (const auto& l : links) {
        if (detail::iequals_ascii(l.rel, "alternate") && !l.href.empty()) {
            return std::string_view{l.href};
        }
    }
    for (const auto& l : links) {
        if (!detail::iequals_ascii(l.rel, "self") && !l.href.empty()) {
            return std::string_view{l.href};
        }
    }
    return std::nullopt;
}

} // namespace librss
