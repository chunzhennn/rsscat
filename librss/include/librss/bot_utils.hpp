#pragma once

#include <librss/feed.hpp>

#include <functional>
#include <string>
#include <vector>

namespace librss {

struct IdentityOptions {
    bool prefer_guid = true;
    bool strip_tracking_params = true;

    constexpr bool operator==(const IdentityOptions&) const = default;
};

[[nodiscard]] std::string
item_identity_key(const Item& item, const IdentityOptions& options = {});

[[nodiscard]] std::string item_content_hash(const Item& item);

struct UpdatedItem {
    Item previous;
    Item current;

    bool operator==(const UpdatedItem&) const = default;
};

struct FeedDiff {
    std::vector<Item> added;
    std::vector<UpdatedItem> updated;
    std::vector<Item> removed;

    [[nodiscard]] bool empty() const noexcept {
        return added.empty() && updated.empty() && removed.empty();
    }

    bool operator==(const FeedDiff&) const = default;
};

struct DiffOptions {
    bool detect_updates = true;
    bool track_removed = false;
    IdentityOptions identity{};

    constexpr bool operator==(const DiffOptions&) const = default;
};

using ItemKeyExtractor = std::function_ref<std::string(const Item&)>;

[[nodiscard]] FeedDiff
diff_feeds(const Feed& previous, const Feed& current, const DiffOptions& options = {});

[[nodiscard]] FeedDiff
diff_feeds(const Feed& previous,
           const Feed& current,
           ItemKeyExtractor key_extractor,
           const DiffOptions& options = {});

} // namespace librss
