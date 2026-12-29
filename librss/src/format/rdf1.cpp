#include "format/rdf1.hpp"

#include "format/extensions.hpp"
#include "text_utils.hpp"

#include <algorithm>
#include <format>
#include <unordered_map>

namespace librss::detail::format {
namespace {

[[nodiscard]] bool is_rss1_ns(std::string_view uri) noexcept {
    return uri.empty() || uri == xml::ns::kRss1;
}

} // namespace

void parse_rdf1_channel(const xml::XmlElement& channel,
                        FeedMetadata& meta,
                        std::vector<std::string>& out_seq_order,
                        const ParseOptions& options,
                        const DiagnosticSink& diag) {
    append_declared_namespaces(channel.declared_namespaces, meta, options);
    append_feed_custom_attributes(channel.attributes, FeedFormat::Rss1, meta, options);

    if (const auto about = channel.attr_ns(xml::ns::kRdf, "about");
        about && !trim_ascii(*about).empty()) {
        meta.id = resolve_href(*about, channel.base_url, options);
    }

    for (const auto& child : channel.children) {
        if (!is_rss1_ns(child.namespace_uri)) {
            if (apply_feed_extension(child, meta, options, diag)) {
                continue;
            }
            if (options.preserve_extensions) {
                meta.extensions.push_back(to_extension_node(child));
            }
            continue;
        }

        if (child.local_name == "title") {
            meta.title = Text{child.trimmed_text(), TextType::Plain};
        } else if (child.local_name == "link") {
            const auto resolved = resolve_href(child.trimmed_text(), child.base_url, options);
            if (!resolved.empty()) {
                meta.link = resolved;
                meta.links.push_back(Link{.href = resolved, .rel = "alternate"});
            }
        } else if (child.local_name == "description") {
            meta.subtitle = Text{child.trimmed_text(), TextType::Plain};
        } else if (child.local_name == "items") {
            // Walk <rdf:Seq><rdf:li rdf:resource="..."/></rdf:Seq>
            for (const auto& seq : child.children) {
                if (seq.local_name == "Seq") {
                    for (const auto& li : seq.children) {
                        if (li.local_name == "li") {
                            if (const auto res = li.attr_ns(xml::ns::kRdf, "resource");
                                res && !trim_ascii(*res).empty()) {
                                out_seq_order.push_back(
                                    resolve_href(*res, li.base_url, options));
                            }
                        }
                    }
                }
            }
        } else if (child.local_name == "image") {
            if (const auto res = child.attr_ns(xml::ns::kRdf, "resource");
                res && !trim_ascii(*res).empty() && !meta.image) {
                meta.image = Image{.url = resolve_href(*res, child.base_url, options),
                                   .title = std::nullopt,
                                   .link = std::nullopt,
                                   .width = std::nullopt,
                                   .height = std::nullopt};
            }
        } else if (options.preserve_extensions) {
            meta.extensions.push_back(to_extension_node(child));
        }
    }
}

void parse_rdf1_image(const xml::XmlElement& elem,
                      FeedMetadata& meta,
                      const ParseOptions& options) {
    Image img{};
    if (const auto about = elem.attr_ns(xml::ns::kRdf, "about");
        about && !trim_ascii(*about).empty()) {
        img.url = resolve_href(*about, elem.base_url, options);
    }
    for (const auto& child : elem.children) {
        if (child.local_name == "url") {
            img.url = resolve_href(child.trimmed_text(), child.base_url, options);
        } else if (child.local_name == "title") {
            const auto t = child.trimmed_text();
            if (!t.empty()) {
                img.title = t;
            }
        } else if (child.local_name == "link") {
            const auto l = child.trimmed_text();
            if (!l.empty()) {
                img.link = resolve_href(l, child.base_url, options);
            }
        }
    }
    if (!img.url.empty()) {
        meta.image = std::move(img);
    }
}

Item parse_rdf1_item(const xml::XmlElement& elem,
                     const ParseOptions& options,
                     const DiagnosticSink& diag) {
    Item item{};
    append_item_custom_attributes(elem.attributes, FeedFormat::Rss1, item, options);
    if (const auto about = elem.attr_ns(xml::ns::kRdf, "about");
        about && !trim_ascii(*about).empty()) {
        const auto resolved = resolve_href(*about, elem.base_url, options);
        item.id = resolved;
        item.id_is_permalink =
            istarts_with_ascii(resolved, "http://") || istarts_with_ascii(resolved, "https://");
    }

    for (const auto& child : elem.children) {
        if (!is_rss1_ns(child.namespace_uri)) {
            if (apply_item_extension(child, item, options, diag)) {
                continue;
            }
            if (options.preserve_extensions) {
                item.extensions.push_back(to_extension_node(child));
            }
            continue;
        }

        if (child.local_name == "title") {
            item.title = Text{child.trimmed_text(), TextType::Plain};
        } else if (child.local_name == "link") {
            const auto resolved = resolve_href(child.trimmed_text(), child.base_url, options);
            if (!resolved.empty()) {
                item.link = resolved;
                item.links.push_back(Link{.href = resolved, .rel = "alternate"});
            }
        } else if (child.local_name == "description") {
            const auto body = child.text();
            const bool looks_html = body.contains('<') && body.contains('>');
            item.summary = Text{body, looks_html ? TextType::Html : TextType::Plain};
        } else if (options.preserve_extensions) {
            item.extensions.push_back(to_extension_node(child));
        }
    }

    return item;
}

std::expected<Feed, Error> parse_rdf1_document(const xml::XmlElement& root,
                                               const ParseOptions& options,
                                               const DiagnosticSink& diag) {
    Feed feed{};
    feed.format = FeedFormat::Rss1;
    append_declared_namespaces(root.declared_namespaces, feed, options);
    append_feed_custom_attributes(root.attributes, FeedFormat::Rss1, feed, options);
    std::vector<std::string> seq_order;
    bool found_channel = false;

    for (const auto& child : root.children) {
        if (is_rss1_ns(child.namespace_uri) && child.local_name == "channel") {
            found_channel = true;
            parse_rdf1_channel(child, feed, seq_order, options, diag);
        } else if (is_rss1_ns(child.namespace_uri) && child.local_name == "image") {
            parse_rdf1_image(child, feed, options);
        } else if (is_rss1_ns(child.namespace_uri) && child.local_name == "item") {
            if (feed.items.size() >= options.limits.max_items) {
                return std::unexpected(
                    Error{ErrorCode::LimitExceeded,
                          std::format("Item count exceeds max_items ({})", options.limits.max_items),
                          child.location});
            }
            feed.items.push_back(parse_rdf1_item(child, options, diag));
        }
    }

    if (!found_channel && options.mode == ParseMode::Strict) {
        return std::unexpected(Error{
            ErrorCode::MissingRequiredField, "Missing <channel> inside RSS 1.0 <rdf:RDF>", root.location});
    }

    // Reorder items according to <rdf:Seq> if provided
    if (!seq_order.empty() && feed.items.size() > 1U) {
        std::unordered_map<std::string, std::size_t> rank;
        rank.reserve(seq_order.size());
        for (std::size_t i = 0; i < seq_order.size(); ++i) {
            rank.try_emplace(seq_order[i], i);
        }
        std::ranges::stable_sort(feed.items, [&rank](const Item& a, const Item& b) {
            const auto find_rank = [&rank](const Item& it) -> std::size_t {
                if (it.id) {
                    if (const auto r = rank.find(*it.id); r != rank.end()) {
                        return r->second;
                    }
                }
                if (it.link) {
                    if (const auto r = rank.find(*it.link); r != rank.end()) {
                        return r->second;
                    }
                }
                return std::size_t(-1);
            };
            return find_rank(a) < find_rank(b);
        });
    }

    return feed;
}

} // namespace librss::detail::format
