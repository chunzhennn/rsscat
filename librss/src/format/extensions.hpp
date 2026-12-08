#pragma once

#include <librss/feed.hpp>
#include <librss/options.hpp>
#include <librss/types.hpp>

#include "diagnostic_sink.hpp"
#include "xml/dom.hpp"

#include <chrono>
#include <optional>
#include <string>
#include <string_view>

namespace librss::detail::format {

[[nodiscard]] std::string resolve_href(std::string_view href,
                                       std::string_view base_url,
                                       const ParseOptions& options);

[[nodiscard]] Person parse_rss_person(std::string_view raw);
[[nodiscard]] Person parse_atom_person(const xml::XmlElement& elem, const ParseOptions& options);
[[nodiscard]] Link parse_atom_link(const xml::XmlElement& elem, const ParseOptions& options);

[[nodiscard]] std::optional<std::chrono::seconds> parse_duration(std::string_view raw) noexcept;

[[nodiscard]] ExtensionNode to_extension_node(const xml::XmlElement& elem);

[[nodiscard]] bool is_media_ns(std::string_view uri) noexcept;

// Returns true if the element was recognized and consumed by a known feed extension.
[[nodiscard]] bool apply_feed_extension(const xml::XmlElement& child,
                                        FeedMetadata& meta,
                                        const ParseOptions& options,
                                        const DiagnosticSink& diag);

// Returns true if the element was recognized and consumed by a known item extension.
[[nodiscard]] bool apply_item_extension(const xml::XmlElement& child,
                                        Item& item,
                                        const ParseOptions& options,
                                        const DiagnosticSink& diag);

} // namespace librss::detail::format
