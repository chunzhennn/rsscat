#pragma once

#include <librss/error.hpp>
#include <librss/options.hpp>

#include "diagnostic_sink.hpp"

#include <cstddef>
#include <expected>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace librss::detail::xml {

namespace ns {
inline constexpr std::string_view kXml = "http://www.w3.org/XML/1998/namespace";
inline constexpr std::string_view kAtom1 = "http://www.w3.org/2005/Atom";
inline constexpr std::string_view kAtom03 = "http://purl.org/atom/ns#";
inline constexpr std::string_view kRdf = "http://www.w3.org/1999/02/22-rdf-syntax-ns#";
inline constexpr std::string_view kRss1 = "http://purl.org/rss/1.0/";
inline constexpr std::string_view kDc = "http://purl.org/dc/elements/1.1/";
inline constexpr std::string_view kContent = "http://purl.org/rss/1.0/modules/content/";
inline constexpr std::string_view kMediaHttp = "http://search.yahoo.com/mrss/";
inline constexpr std::string_view kMediaHttps = "https://search.yahoo.com/mrss/";
inline constexpr std::string_view kItunes = "http://www.itunes.com/dtds/podcast-1.0.dtd";
inline constexpr std::string_view kXhtml = "http://www.w3.org/1999/xhtml";
} // namespace ns

struct XmlAttribute {
    std::string raw_name;
    std::string prefix;
    std::string local_name;
    std::string namespace_uri;
    std::string value;
};

struct XmlOrderEntry {
    bool is_element = false;
    std::size_t index = 0;
};

struct XmlElement {
    std::string raw_name;
    std::string prefix;
    std::string local_name;
    std::string namespace_uri;
    std::string base_url;
    SourceLocation location;
    std::vector<XmlAttribute> attributes;
    std::vector<std::pair<std::string, std::string>> declared_namespaces;
    std::vector<std::string> text_chunks;
    std::vector<XmlElement> children;
    std::vector<XmlOrderEntry> order;
    std::size_t total_text_bytes = 0;

    [[nodiscard]] std::string text() const;
    [[nodiscard]] std::string trimmed_text() const;
    [[nodiscard]] std::optional<std::string_view> attr(std::string_view local_name) const noexcept;
    [[nodiscard]] std::optional<std::string_view>
    attr_ns(std::string_view namespace_uri, std::string_view local_name) const noexcept;
    [[nodiscard]] const XmlElement* first_child(std::string_view local_name) const noexcept;
    [[nodiscard]] const XmlElement*
    first_child_ns(std::string_view namespace_uri, std::string_view local_name) const noexcept;
    [[nodiscard]] std::string serialize_inner_xml() const;
    [[nodiscard]] std::string serialize_outer_xml() const;
};

[[nodiscard]] std::expected<XmlElement, Error>
parse_document(std::string_view utf8_xml,
               const ParseOptions& options,
               const DiagnosticSink& diag);

struct StreamRootInfo {
    std::string raw_name;
    std::string prefix;
    std::string local_name;
    std::string namespace_uri;
    std::string base_url;
    std::vector<XmlAttribute> attributes;
    std::vector<std::pair<std::string, std::string>> declared_namespaces;
};

// Streaming XML reader:
// - invokes on_root once when root element opens;
// - for RSS 2.0 (<rss>/<channel>), invokes on_channel when <channel> opens and streams each direct child of <channel>;
// - for Atom (<feed>) and RDF (<RDF>), streams each direct child of root;
// - callback returns false to stop parsing early without error.
[[nodiscard]] std::expected<void, Error>
stream_feed_elements(std::string_view utf8_xml,
                     const ParseOptions& options,
                     const DiagnosticSink& diag,
                     std::function_ref<std::expected<bool, Error>(const StreamRootInfo&)> on_root,
                     std::function_ref<std::expected<bool, Error>(XmlElement&&)> on_child,
                     std::function_ref<void(const StreamRootInfo&)> on_channel = [](const StreamRootInfo&) {});

} // namespace librss::detail::xml
