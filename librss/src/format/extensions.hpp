#pragma once

#include <librss/feed.hpp>
#include <librss/options.hpp>
#include <librss/types.hpp>

#include "diagnostic_sink.hpp"
#include "xml/dom.hpp"

#include <chrono>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace librss::detail::format {

[[nodiscard]] std::string resolve_href(std::string_view href,
                                       std::string_view base_url,
                                       const ParseOptions& options);

[[nodiscard]] Person parse_rss_person(std::string_view raw);
[[nodiscard]] Person parse_atom_person(const xml::XmlElement& elem, const ParseOptions& options);
[[nodiscard]] Link parse_atom_link(const xml::XmlElement& elem, const ParseOptions& options);

[[nodiscard]] std::optional<std::chrono::seconds> parse_duration(std::string_view raw) noexcept;

[[nodiscard]] ExtensionAttribute to_extension_attribute(const xml::XmlAttribute& a);
[[nodiscard]] ExtensionNode to_extension_node(const xml::XmlElement& elem);

void append_declared_namespaces(std::span<const std::pair<std::string, std::string>> decls,
                                FeedMetadata& meta,
                                const ParseOptions& options);

void append_feed_custom_attributes(std::span<const xml::XmlAttribute> attrs,
                                   FeedFormat fmt,
                                   FeedMetadata& meta,
                                   const ParseOptions& options);

void append_item_custom_attributes(std::span<const xml::XmlAttribute> attrs,
                                   FeedFormat fmt,
                                   Item& item,
                                   const ParseOptions& options);

[[nodiscard]] std::flat_map<std::string, std::string>
collect_root_custom_namespaces(const Feed& feed,
                               const std::flat_map<std::string, std::string>& fixed_root_ns,
                               bool include_extensions);

void append_element_custom_attributes(std::string& out,
                                      std::span<const ExtensionAttribute> attrs,
                                      const std::flat_map<std::string, std::string>& active_ns);

void append_extension_opening_attrs(std::string& out,
                                    const ExtensionNode& node,
                                    const std::flat_map<std::string, std::string>& active_ns,
                                    std::flat_map<std::string, std::string>& child_ns_out);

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
