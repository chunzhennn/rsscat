#pragma once

#include <librss/error.hpp>
#include <librss/feed.hpp>
#include <librss/options.hpp>

#include "diagnostic_sink.hpp"
#include "xml/dom.hpp"

#include <expected>
#include <string>
#include <vector>

namespace librss::detail::format {

void parse_rdf1_channel(const xml::XmlElement& channel,
                        FeedMetadata& meta,
                        std::vector<std::string>& out_seq_order,
                        const ParseOptions& options,
                        const DiagnosticSink& diag);

void parse_rdf1_image(const xml::XmlElement& elem,
                      FeedMetadata& meta,
                      const ParseOptions& options);

[[nodiscard]] Item parse_rdf1_item(const xml::XmlElement& elem,
                                   const ParseOptions& options,
                                   const DiagnosticSink& diag);

[[nodiscard]] std::expected<Feed, Error>
parse_rdf1_document(const xml::XmlElement& root,
                    const ParseOptions& options,
                    const DiagnosticSink& diag);

} // namespace librss::detail::format
