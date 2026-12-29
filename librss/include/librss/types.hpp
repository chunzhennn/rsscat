#pragma once

#include <chrono>
#include <cstdint>
#include <flat_map>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace librss {

enum class FeedFormat {
    Unknown,
    Rss2,
    Atom1,
    Rss1,
};

[[nodiscard]] constexpr std::string_view to_string(FeedFormat format) noexcept {
    switch (format) {
    case FeedFormat::Unknown:
        return "Unknown";
    case FeedFormat::Rss2:
        return "RSS 2.0";
    case FeedFormat::Atom1:
        return "Atom 1.0";
    case FeedFormat::Rss1:
        return "RSS 1.0";
    }
    return "Unknown";
}

enum class TextType {
    Plain,
    Html,
    Xhtml,
};

[[nodiscard]] constexpr std::string_view to_string(TextType type) noexcept {
    switch (type) {
    case TextType::Plain:
        return "text";
    case TextType::Html:
        return "html";
    case TextType::Xhtml:
        return "xhtml";
    }
    return "text";
}

using Timestamp = std::chrono::sys_seconds;

struct Text {
    std::string value;
    TextType type = TextType::Plain;

    [[nodiscard]] bool empty() const noexcept { return value.empty(); }
    bool operator==(const Text&) const = default;
};

struct Person {
    std::string name{};
    std::optional<std::string> email = std::nullopt;
    std::optional<std::string> uri = std::nullopt;

    bool operator==(const Person&) const = default;
};

struct Link {
    std::string href{};
    std::string rel = "alternate";
    std::optional<std::string> type = std::nullopt;
    std::optional<std::string> title = std::nullopt;
    std::optional<std::uint64_t> length = std::nullopt;

    bool operator==(const Link&) const = default;
};

struct Category {
    std::string term{};
    std::optional<std::string> scheme = std::nullopt;
    std::optional<std::string> label = std::nullopt;

    bool operator==(const Category&) const = default;
};

struct Enclosure {
    std::string url{};
    std::optional<std::string> mime_type = std::nullopt;
    std::optional<std::uint64_t> length = std::nullopt;

    bool operator==(const Enclosure&) const = default;
};

struct MediaThumbnail {
    std::string url{};
    std::optional<std::uint32_t> width = std::nullopt;
    std::optional<std::uint32_t> height = std::nullopt;

    bool operator==(const MediaThumbnail&) const = default;
};

struct MediaContent {
    std::string url{};
    std::optional<std::string> mime_type = std::nullopt;
    std::optional<std::string> medium = std::nullopt;
    std::optional<std::uint64_t> file_size = std::nullopt;
    std::optional<std::uint32_t> width = std::nullopt;
    std::optional<std::uint32_t> height = std::nullopt;
    std::optional<std::chrono::seconds> duration = std::nullopt;
    std::optional<std::string> title = std::nullopt;
    std::optional<std::string> description = std::nullopt;
    std::vector<MediaThumbnail> thumbnails{};

    bool operator==(const MediaContent&) const = default;
};

struct Image {
    std::string url{};
    std::optional<std::string> title = std::nullopt;
    std::optional<std::string> link = std::nullopt;
    std::optional<std::uint32_t> width = std::nullopt;
    std::optional<std::uint32_t> height = std::nullopt;

    bool operator==(const Image&) const = default;
};

struct ExtensionAttribute {
    std::string namespace_uri;
    std::string prefix;
    std::string name;     // XML local_name (e.g. "skip-push")
    std::string raw_name; // Qualified name as written (e.g. "rsscat:skip-push" or "skip-push")
    std::string value;

    bool operator==(const ExtensionAttribute&) const = default;
};

struct ExtensionNode {
    std::string namespace_uri;
    std::string prefix;
    std::string name;
    std::flat_map<std::string, std::string> attributes;
    std::vector<ExtensionAttribute> ns_attributes{};
    std::string text;
    std::vector<ExtensionNode> children;

    bool operator==(const ExtensionNode&) const = default;
};

} // namespace librss

template <>
struct std::formatter<librss::FeedFormat> : std::formatter<std::string_view> {
    auto format(librss::FeedFormat fmt, std::format_context& ctx) const {
        return std::formatter<std::string_view>::format(librss::to_string(fmt), ctx);
    }
};

template <>
struct std::formatter<librss::TextType> : std::formatter<std::string_view> {
    auto format(librss::TextType type, std::format_context& ctx) const {
        return std::formatter<std::string_view>::format(librss::to_string(type), ctx);
    }
};
