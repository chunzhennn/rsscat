#include <librss/bot_utils.hpp>

#include "crypto/sha256.hpp"
#include "text_utils.hpp"
#include "url.hpp"

#include <string>
#include <unordered_map>
#include <unordered_set>

namespace librss {

std::string item_identity_key(const Item& item, const IdentityOptions& options) {
    auto try_guid = [&]() -> std::optional<std::string> {
        if (!item.id) {
            return std::nullopt;
        }
        const auto trimmed = detail::trim_ascii(*item.id);
        if (trimmed.empty()) {
            return std::nullopt;
        }
        if (item.id_is_permalink && (detail::istarts_with_ascii(trimmed, "http://") ||
                                     detail::istarts_with_ascii(trimmed, "https://"))) {
            return "guid:" +
                   detail::normalize_url_for_identity(trimmed, options.strip_tracking_params);
        }
        return "guid:" + std::string{trimmed};
    };

    auto try_link = [&]() -> std::optional<std::string> {
        const auto link = item.primary_link();
        if (!link) {
            return std::nullopt;
        }
        const auto trimmed = detail::trim_ascii(*link);
        if (trimmed.empty()) {
            return std::nullopt;
        }
        return "link:" +
               detail::normalize_url_for_identity(trimmed, options.strip_tracking_params);
    };

    if (options.prefer_guid) {
        if (auto g = try_guid(); g) {
            return *g;
        }
        if (auto l = try_link(); l) {
            return *l;
        }
    } else {
        if (auto l = try_link(); l) {
            return *l;
        }
        if (auto g = try_guid(); g) {
            return *g;
        }
    }

    // Fallback deterministic SHA-256 fingerprint for guid-less, link-less items
    detail::Sha256 hasher;
    hasher.update_length_prefixed(item.title ? detail::collapse_whitespace(item.title->value)
                                             : std::string{});
    if (const auto ts = item.published; ts) {
        hasher.update_length_prefixed(std::to_string(ts->time_since_epoch().count()));
    } else {
        hasher.update_length_prefixed({});
    }
    if (const auto* body = item.best_content(); body) {
        hasher.update_length_prefixed(detail::trim_ascii(body->value));
    } else {
        hasher.update_length_prefixed({});
    }
    if (!item.enclosures.empty()) {
        hasher.update_length_prefixed(detail::normalize_url_for_identity(
            item.enclosures.front().url, options.strip_tracking_params));
    } else {
        hasher.update_length_prefixed({});
    }

    return "hash:" + hasher.finalize_hex();
}

std::string item_content_hash(const Item& item) {
    detail::Sha256 hasher;

    hasher.update_length_prefixed(item.title ? detail::trim_ascii(item.title->value)
                                             : std::string_view{});

    if (const auto link = item.primary_link(); link) {
        hasher.update_length_prefixed(detail::normalize_url_for_identity(*link, true));
    } else {
        hasher.update_length_prefixed({});
    }

    if (const auto* body = item.best_content(); body) {
        hasher.update_length_prefixed(detail::trim_ascii(body->value));
    } else {
        hasher.update_length_prefixed({});
    }

    if (item.updated) {
        hasher.update_length_prefixed(std::to_string(item.updated->time_since_epoch().count()));
    } else {
        hasher.update_length_prefixed({});
    }

    if (item.published) {
        hasher.update_length_prefixed(std::to_string(item.published->time_since_epoch().count()));
    } else {
        hasher.update_length_prefixed({});
    }

    hasher.update_length_prefixed(std::to_string(item.authors.size()));
    for (const auto& author : item.authors) {
        hasher.update_length_prefixed(detail::trim_ascii(author.name));
        hasher.update_length_prefixed(author.email ? detail::trim_ascii(*author.email)
                                                   : std::string_view{});
    }

    hasher.update_length_prefixed(std::to_string(item.enclosures.size()));
    for (const auto& enc : item.enclosures) {
        hasher.update_length_prefixed(detail::normalize_url_for_identity(enc.url, true));
        hasher.update_length_prefixed(enc.mime_type ? detail::trim_ascii(*enc.mime_type)
                                                    : std::string_view{});
        hasher.update_length_prefixed(enc.length ? std::to_string(*enc.length) : std::string{});
    }

    hasher.update_length_prefixed(std::to_string(item.media.size()));
    for (const auto& m : item.media) {
        hasher.update_length_prefixed(detail::normalize_url_for_identity(m.url, true));
        hasher.update_length_prefixed(m.mime_type ? detail::trim_ascii(*m.mime_type)
                                                  : std::string_view{});
    }

    hasher.update_length_prefixed(std::to_string(item.attributes.size()));
    for (const auto& attr_item : item.attributes) {
        hasher.update_length_prefixed(attr_item.namespace_uri);
        hasher.update_length_prefixed(attr_item.prefix);
        hasher.update_length_prefixed(attr_item.name);
        hasher.update_length_prefixed(detail::trim_ascii(attr_item.value));
    }

    auto hash_ext_node = [&](this auto&& self, const ExtensionNode& ext) -> void {
        hasher.update_length_prefixed(ext.namespace_uri);
        hasher.update_length_prefixed(ext.prefix);
        hasher.update_length_prefixed(ext.name);
        hasher.update_length_prefixed(detail::trim_ascii(ext.text));
        hasher.update_length_prefixed(std::to_string(ext.attributes.size()));
        for (const auto& [k, v] : ext.attributes) {
            hasher.update_length_prefixed(k);
            hasher.update_length_prefixed(detail::trim_ascii(v));
        }
        hasher.update_length_prefixed(std::to_string(ext.ns_attributes.size()));
        for (const auto& attr_item : ext.ns_attributes) {
            hasher.update_length_prefixed(attr_item.namespace_uri);
            hasher.update_length_prefixed(attr_item.prefix);
            hasher.update_length_prefixed(attr_item.name);
            hasher.update_length_prefixed(detail::trim_ascii(attr_item.value));
        }
        hasher.update_length_prefixed(std::to_string(ext.children.size()));
        for (const auto& ch : ext.children) {
            self(ch);
        }
    };
    hasher.update_length_prefixed(std::to_string(item.extensions.size()));
    for (const auto& ext : item.extensions) {
        hash_ext_node(ext);
    }

    return hasher.finalize_hex();
}

FeedDiff diff_feeds(const Feed& previous, const Feed& current, const DiffOptions& options) {
    auto default_key = [&options](const Item& item) {
        return item_identity_key(item, options.identity);
    };
    return diff_feeds(previous, current, default_key, options);
}

FeedDiff diff_feeds(const Feed& previous,
                    const Feed& current,
                    ItemKeyExtractor key_extractor,
                    const DiffOptions& options) {
    FeedDiff diff{};

    std::unordered_map<std::string, std::size_t> prev_index;
    prev_index.reserve(previous.items.size());
    std::vector<std::string> prev_keys;
    prev_keys.reserve(previous.items.size());

    for (std::size_t i = 0; i < previous.items.size(); ++i) {
        std::string key = key_extractor(previous.items[i]);
        prev_index.try_emplace(key, i);
        prev_keys.push_back(std::move(key));
    }

    std::unordered_set<std::string> seen_in_current;
    seen_in_current.reserve(current.items.size());

    for (const auto& curr_item : current.items) {
        std::string key = key_extractor(curr_item);
        if (!seen_in_current.insert(key).second) {
            continue; // Ignore duplicate keys within the same snapshot
        }

        const auto it = prev_index.find(key);
        if (it == prev_index.end()) {
            diff.added.push_back(curr_item);
        } else if (options.detect_updates) {
            const auto& prev_item = previous.items[it->second];
            if (item_content_hash(prev_item) != item_content_hash(curr_item)) {
                diff.updated.push_back(UpdatedItem{prev_item, curr_item});
            }
        }
    }

    if (options.track_removed) {
        std::unordered_set<std::string> reported_removed;
        for (std::size_t i = 0; i < previous.items.size(); ++i) {
            const auto& key = prev_keys[i];
            if (!seen_in_current.contains(key) && reported_removed.insert(key).second) {
                diff.removed.push_back(previous.items[i]);
            }
        }
    }

    return diff;
}

} // namespace librss
