#include <librss/parser.hpp>

#include "diagnostic_sink.hpp"
#include "format/atom1.hpp"
#include "format/extensions.hpp"
#include "format/rdf1.hpp"
#include "format/rss2.hpp"
#include "text_utils.hpp"
#include "xml/dom.hpp"
#include "xml/encoding.hpp"

#include <format>

namespace librss {
namespace {

[[nodiscard]] FeedFormat detect_format(std::string_view local_name,
                                       std::string_view namespace_uri) noexcept {
    if (detail::iequals_ascii(local_name, "rss")) {
        return FeedFormat::Rss2;
    }
    if (detail::iequals_ascii(local_name, "feed") &&
        (namespace_uri.empty() || namespace_uri == detail::xml::ns::kAtom1 ||
         namespace_uri == detail::xml::ns::kAtom03)) {
        return FeedFormat::Atom1;
    }
    if (local_name == "RDF" &&
        (namespace_uri == detail::xml::ns::kRdf || namespace_uri.empty())) {
        return FeedFormat::Rss1;
    }
    return FeedFormat::Unknown;
}

[[nodiscard]] std::expected<Feed, Error> parse_impl(std::span<const std::byte> bytes,
                                                    const ParseOptions& options,
                                                    const detail::DiagnosticSink& diag) {
    auto utf8 = detail::xml::decode_to_utf8(bytes, options, diag);
    if (!utf8) {
        return std::unexpected(utf8.error());
    }

    auto doc = detail::xml::parse_document(*utf8, options, diag);
    if (!doc) {
        return std::unexpected(doc.error());
    }

    const FeedFormat fmt = detect_format(doc->local_name, doc->namespace_uri);
    switch (fmt) {
    case FeedFormat::Rss2:
        return detail::format::parse_rss2_document(*doc, options, diag);
    case FeedFormat::Atom1:
        return detail::format::parse_atom1_document(*doc, options, diag);
    case FeedFormat::Rss1:
        return detail::format::parse_rdf1_document(*doc, options, diag);
    case FeedFormat::Unknown:
        return std::unexpected(
            Error{ErrorCode::UnsupportedFormat,
                  std::format("Unsupported root XML element '<{}>' (namespace '{}')",
                              doc->raw_name,
                              doc->namespace_uri),
                  doc->location});
    }
    return std::unexpected(Error{ErrorCode::UnsupportedFormat, "Unknown feed format", {}});
}

[[nodiscard]] std::expected<FeedMetadata, Error>
parse_stream_impl(std::span<const std::byte> bytes,
                  ItemStreamCallback on_item,
                  const ParseOptions& options,
                  const detail::DiagnosticSink& diag) {
    auto utf8 = detail::xml::decode_to_utf8(bytes, options, diag);
    if (!utf8) {
        return std::unexpected(utf8.error());
    }

    FeedMetadata meta{};
    std::vector<std::string> rdf_seq_unused;
    std::size_t item_count = 0U;
    bool stopped_early = false;

    auto on_root = [&](const detail::xml::StreamRootInfo& root) -> std::expected<bool, Error> {
        meta.format = detect_format(root.local_name, root.namespace_uri);
        if (meta.format == FeedFormat::Unknown) {
            return std::unexpected(
                Error{ErrorCode::UnsupportedFormat,
                      std::format("Unsupported root XML element '<{}>' (namespace '{}')",
                                  root.raw_name,
                                  root.namespace_uri),
                      {}});
        }
        detail::format::append_declared_namespaces(root.declared_namespaces, meta, options);
        detail::format::append_feed_custom_attributes(root.attributes, meta.format, meta, options);
        return true;
    };

    auto on_channel = [&](const detail::xml::StreamRootInfo& chan) {
        if (meta.format == FeedFormat::Rss2) {
            detail::format::append_declared_namespaces(chan.declared_namespaces, meta, options);
            detail::format::append_feed_custom_attributes(
                chan.attributes, FeedFormat::Rss2, meta, options);
        }
    };

    auto on_child = [&](detail::xml::XmlElement&& child) -> std::expected<bool, Error> {
        switch (meta.format) {
        case FeedFormat::Rss2:
            if (child.namespace_uri.empty() && detail::iequals_ascii(child.local_name, "item")) {
                if (item_count >= options.limits.max_items) {
                    return std::unexpected(Error{
                        ErrorCode::LimitExceeded,
                        std::format("Item count exceeds max_items ({})", options.limits.max_items),
                        child.location});
                }
                auto item_res = detail::format::parse_rss2_item(child, options, diag);
                if (!item_res) {
                    return std::unexpected(item_res.error());
                }
                ++item_count;
                if (!on_item(std::move(*item_res))) {
                    stopped_early = true;
                    return false;
                }
            } else {
                detail::format::parse_rss2_channel_child(child, meta, options, diag);
            }
            return true;

        case FeedFormat::Atom1: {
            const bool atom_ns = child.namespace_uri.empty() ||
                                 child.namespace_uri == detail::xml::ns::kAtom1 ||
                                 child.namespace_uri == detail::xml::ns::kAtom03;
            if (atom_ns && child.local_name == "entry") {
                if (item_count >= options.limits.max_items) {
                    return std::unexpected(Error{
                        ErrorCode::LimitExceeded,
                        std::format("Item count exceeds max_items ({})", options.limits.max_items),
                        child.location});
                }
                auto item_res = detail::format::parse_atom_entry(child, options, diag);
                if (!item_res) {
                    return std::unexpected(item_res.error());
                }
                ++item_count;
                if (!on_item(std::move(*item_res))) {
                    stopped_early = true;
                    return false;
                }
            } else {
                detail::format::parse_atom_feed_child(child, meta, options, diag);
            }
            return true;
        }

        case FeedFormat::Rss1: {
            const bool rss1_ns =
                child.namespace_uri.empty() || child.namespace_uri == detail::xml::ns::kRss1;
            if (rss1_ns && child.local_name == "channel") {
                detail::format::parse_rdf1_channel(child, meta, rdf_seq_unused, options, diag);
            } else if (rss1_ns && child.local_name == "image") {
                detail::format::parse_rdf1_image(child, meta, options);
            } else if (rss1_ns && child.local_name == "item") {
                if (item_count >= options.limits.max_items) {
                    return std::unexpected(Error{
                        ErrorCode::LimitExceeded,
                        std::format("Item count exceeds max_items ({})", options.limits.max_items),
                        child.location});
                }
                Item item = detail::format::parse_rdf1_item(child, options, diag);
                ++item_count;
                if (!on_item(std::move(item))) {
                    stopped_early = true;
                    return false;
                }
            }
            return true;
        }

        case FeedFormat::Unknown:
            return std::unexpected(Error{ErrorCode::UnsupportedFormat, "Unknown feed format", {}});
        }
        return true;
    };

    if (auto res =
            detail::xml::stream_feed_elements(*utf8, options, diag, on_root, on_child, on_channel);
        !res) {
        return std::unexpected(res.error());
    }

    if (!stopped_early) {
        if (meta.format == FeedFormat::Rss2) {
            if (auto v = detail::format::validate_rss2_metadata(meta, options, diag); !v) {
                return std::unexpected(v.error());
            }
        } else if (meta.format == FeedFormat::Atom1) {
            if (auto v = detail::format::validate_atom1_metadata(meta, options, diag); !v) {
                return std::unexpected(v.error());
            }
        }
    }

    return meta;
}

} // namespace

std::expected<Feed, Error> parse(std::string_view input, const ParseOptions& options) {
    return parse(std::as_bytes(std::span{input.data(), input.size()}), options);
}

std::expected<Feed, Error> parse(std::span<const std::byte> bytes, const ParseOptions& options) {
    detail::DiagnosticSink diag;
    return parse_impl(bytes, options, diag);
}

std::expected<Feed, Error>
parse(std::string_view input, DiagnosticCallback on_diagnostic, const ParseOptions& options) {
    return parse(std::as_bytes(std::span{input.data(), input.size()}), on_diagnostic, options);
}

std::expected<Feed, Error> parse(std::span<const std::byte> bytes,
                                 DiagnosticCallback on_diagnostic,
                                 const ParseOptions& options) {
    detail::DiagnosticSink diag(on_diagnostic);
    return parse_impl(bytes, options, diag);
}

std::expected<ParseOutput, Error> parse_with_diagnostics(std::string_view input,
                                                         const ParseOptions& options) {
    return parse_with_diagnostics(std::as_bytes(std::span{input.data(), input.size()}), options);
}

std::expected<ParseOutput, Error> parse_with_diagnostics(std::span<const std::byte> bytes,
                                                         const ParseOptions& options) {
    std::vector<Diagnostic> diagnostics;
    auto collect = [&diagnostics](const Diagnostic& d) { diagnostics.push_back(d); };
    auto feed_res = parse(bytes, collect, options);
    if (!feed_res) {
        return std::unexpected(feed_res.error());
    }
    return ParseOutput{std::move(*feed_res), std::move(diagnostics)};
}

std::expected<FeedMetadata, Error> parse_stream(std::string_view input,
                                                ItemStreamCallback on_item,
                                                const ParseOptions& options) {
    return parse_stream(std::as_bytes(std::span{input.data(), input.size()}), on_item, options);
}

std::expected<FeedMetadata, Error> parse_stream(std::span<const std::byte> bytes,
                                                ItemStreamCallback on_item,
                                                const ParseOptions& options) {
    detail::DiagnosticSink diag;
    return parse_stream_impl(bytes, on_item, options, diag);
}

std::expected<FeedMetadata, Error> parse_stream(std::string_view input,
                                                ItemStreamCallback on_item,
                                                DiagnosticCallback on_diagnostic,
                                                const ParseOptions& options) {
    detail::DiagnosticSink diag(on_diagnostic);
    return parse_stream_impl(
        std::as_bytes(std::span{input.data(), input.size()}), on_item, options, diag);
}

} // namespace librss
