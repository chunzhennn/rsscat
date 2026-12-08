#pragma once

#include <librss/error.hpp>
#include <librss/feed.hpp>
#include <librss/options.hpp>

#include "diagnostic_sink.hpp"
#include "xml/dom.hpp"

#include <expected>
#include <string>

namespace librss::detail::format {

void parse_rss2_channel_child(const xml::XmlElement& child,
                              FeedMetadata& meta,
                              const ParseOptions& options,
                              const DiagnosticSink& diag);

[[nodiscard]] std::expected<Item, Error>
parse_rss2_item(const xml::XmlElement& elem,
                const ParseOptions& options,
                const DiagnosticSink& diag);

[[nodiscard]] std::expected<void, Error>
validate_rss2_metadata(const FeedMetadata& meta,
                       const ParseOptions& options,
                       const DiagnosticSink& diag);

[[nodiscard]] std::expected<Feed, Error>
parse_rss2_document(const xml::XmlElement& root,
                    const ParseOptions& options,
                    const DiagnosticSink& diag);

[[nodiscard]] std::expected<std::string, Error>
serialize_rss2_feed(const Feed& feed, const SerializeOptions& options);

} // namespace librss::detail::format
