#pragma once

#include <librss/types.hpp>

#include <chrono>
#include <flat_map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace librss {

struct Item {
    std::optional<std::string> id;
    bool id_is_permalink = false;
    std::optional<Text> title;
    std::optional<std::string> link;
    std::vector<Link> links;
    std::optional<Text> summary;
    std::optional<Text> content;
    std::optional<Timestamp> published;
    std::optional<Timestamp> updated;
    std::vector<Person> authors;
    std::vector<Person> contributors;
    std::vector<Category> categories;
    std::vector<Enclosure> enclosures;
    std::vector<MediaContent> media;
    std::optional<std::string> comments_url;
    std::optional<std::string> source_title;
    std::optional<std::string> source_url;
    std::optional<std::string> rights;
    std::vector<ExtensionNode> extensions;
    std::vector<ExtensionAttribute> attributes;

    template <class Self>
    [[nodiscard]] auto* best_content(this Self& self) noexcept {
        if (self.content && !self.content->empty()) {
            return &(*self.content);
        }
        if (self.summary && !self.summary->empty()) {
            return &(*self.summary);
        }
        return static_cast<decltype(&(*self.content))>(nullptr);
    }

    [[nodiscard]] std::optional<std::string_view> primary_link() const noexcept;
    [[nodiscard]] std::optional<Timestamp> latest_timestamp() const noexcept;

    bool operator==(const Item&) const = default;
};

struct FeedMetadata {
    FeedFormat format = FeedFormat::Unknown;
    std::optional<std::string> id;
    std::optional<Text> title;
    std::optional<Text> subtitle;
    std::optional<std::string> link;
    std::optional<std::string> self_link;
    std::vector<Link> links;
    std::optional<std::string> language;
    std::optional<std::string> rights;
    std::optional<std::string> generator;
    std::optional<Timestamp> updated;
    std::optional<std::chrono::minutes> ttl;
    std::optional<Image> image;
    std::optional<std::string> icon;
    std::vector<Person> authors;
    std::vector<Category> categories;
    std::vector<ExtensionNode> extensions;
    std::vector<ExtensionAttribute> attributes;
    std::flat_map<std::string, std::string> namespaces;

    [[nodiscard]] std::optional<std::string_view> primary_link() const noexcept;

    bool operator==(const FeedMetadata&) const = default;
};

struct Feed : FeedMetadata {
    std::vector<Item> items;

    bool operator==(const Feed&) const = default;
};

} // namespace librss
