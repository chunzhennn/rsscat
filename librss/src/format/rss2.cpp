#include "format/rss2.hpp"

#include "date/datetime.hpp"
#include "format/extensions.hpp"
#include "text_utils.hpp"
#include "xml/entities.hpp"

#include <format>

namespace librss::detail::format {
namespace {

[[nodiscard]] Image parse_rss_image(const xml::XmlElement& elem, const ParseOptions& options) {
    Image img{};
    for (const auto& sub : elem.children) {
        if (!sub.namespace_uri.empty()) {
            continue;
        }
        if (sub.local_name == "url") {
            img.url = resolve_href(sub.trimmed_text(), sub.base_url, options);
        } else if (sub.local_name == "title") {
            const auto t = sub.trimmed_text();
            if (!t.empty()) {
                img.title = t;
            }
        } else if (sub.local_name == "link") {
            const auto l = sub.trimmed_text();
            if (!l.empty()) {
                img.link = resolve_href(l, sub.base_url, options);
            }
        } else if (sub.local_name == "width") {
            img.width = parse_int_ascii<std::uint32_t>(sub.trimmed_text());
        } else if (sub.local_name == "height") {
            img.height = parse_int_ascii<std::uint32_t>(sub.trimmed_text());
        }
    }
    return img;
}

class XmlWriter {
public:
    explicit XmlWriter(const SerializeOptions& opts) : opts_(opts) {}

    void line_indent(std::size_t depth) {
        if (!opts_.pretty_print) {
            return;
        }
        if (!out_.empty()) {
            out_.push_back('\n');
        }
        out_.append(depth * static_cast<std::size_t>(opts_.indent_spaces), ' ');
    }

    void raw(std::string_view s) { out_.append(s); }

    void simple_elem(std::size_t depth, std::string_view tag, std::string_view text) {
        line_indent(depth);
        out_.push_back('<');
        out_.append(tag);
        out_.push_back('>');
        out_.append(xml::escape_xml_text(text));
        out_.append("</");
        out_.append(tag);
        out_.push_back('>');
    }

    void write_extension(std::size_t depth,
                         const ExtensionNode& node,
                         const std::flat_map<std::string, std::string>& active_ns) {
        const std::string qname =
            node.prefix.empty() ? node.name : std::format("{}:{}", node.prefix, node.name);
        line_indent(depth);
        out_.push_back('<');
        out_.append(qname);
        std::flat_map<std::string, std::string> child_ns;
        append_extension_opening_attrs(out_, node, active_ns, child_ns);
        if (node.text.empty() && node.children.empty()) {
            out_.append("/>");
            return;
        }
        out_.push_back('>');
        if (!node.text.empty()) {
            out_.append(xml::escape_xml_text(node.text));
        }
        if (!node.children.empty()) {
            for (const auto& ch : node.children) {
                write_extension(depth + 1U, ch, child_ns);
            }
            line_indent(depth);
        }
        out_.append("</");
        out_.append(qname);
        out_.push_back('>');
    }

    void write_custom_attrs(std::span<const ExtensionAttribute> attrs,
                            const std::flat_map<std::string, std::string>& active_ns) {
        append_element_custom_attributes(out_, attrs, active_ns);
    }

    [[nodiscard]] std::string finish() {
        if (opts_.pretty_print && !out_.empty() && out_.back() != '\n') {
            out_.push_back('\n');
        }
        return std::move(out_);
    }

private:
    SerializeOptions opts_;
    std::string out_;
};

} // namespace

void parse_rss2_channel_child(const xml::XmlElement& child,
                              FeedMetadata& meta,
                              const ParseOptions& options,
                              const DiagnosticSink& diag) {
    if (!child.namespace_uri.empty()) {
        if (apply_feed_extension(child, meta, options, diag)) {
            return;
        }
        if (options.preserve_extensions) {
            meta.extensions.push_back(to_extension_node(child));
        }
        return;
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
    } else if (child.local_name == "language") {
        const auto lang = child.trimmed_text();
        if (!lang.empty()) {
            meta.language = lang;
        }
    } else if (child.local_name == "copyright") {
        const auto cr = child.trimmed_text();
        if (!cr.empty()) {
            meta.rights = cr;
        }
    } else if (child.local_name == "managingEditor") {
        const auto ed = child.trimmed_text();
        if (!ed.empty()) {
            meta.authors.push_back(parse_rss_person(ed));
        }
    } else if (child.local_name == "generator") {
        const auto gen = child.trimmed_text();
        if (!gen.empty()) {
            meta.generator = gen;
        }
    } else if (child.local_name == "lastBuildDate") {
        if (auto ts = parse_feed_timestamp(child.trimmed_text()); ts) {
            meta.updated = *ts;
        } else {
            diag.warn(std::format("Invalid channel lastBuildDate '{}'", child.trimmed_text()),
                      child.location);
        }
    } else if (child.local_name == "pubDate") {
        if (!meta.updated) {
            if (auto ts = parse_feed_timestamp(child.trimmed_text()); ts) {
                meta.updated = *ts;
            } else {
                diag.warn(std::format("Invalid channel pubDate '{}'", child.trimmed_text()),
                          child.location);
            }
        }
    } else if (child.local_name == "ttl") {
        if (const auto mins = parse_int_ascii<std::int64_t>(child.trimmed_text());
            mins && *mins >= 0) {
            meta.ttl = std::chrono::minutes{*mins};
        } else {
            diag.warn(std::format("Invalid channel ttl '{}'", child.trimmed_text()),
                      child.location);
        }
    } else if (child.local_name == "category") {
        const auto term = child.trimmed_text();
        if (!term.empty()) {
            Category cat{.term = term, .scheme = std::nullopt, .label = std::nullopt};
            if (const auto dom = child.attr("domain"); dom && !trim_ascii(*dom).empty()) {
                cat.scheme = std::string{trim_ascii(*dom)};
            }
            meta.categories.push_back(std::move(cat));
        }
    } else if (child.local_name == "image") {
        Image img = parse_rss_image(child, options);
        if (!img.url.empty()) {
            meta.image = std::move(img);
        }
    } else if (options.preserve_extensions) {
        meta.extensions.push_back(to_extension_node(child));
    }
}

std::expected<Item, Error> parse_rss2_item(const xml::XmlElement& elem,
                                           const ParseOptions& options,
                                           const DiagnosticSink& diag) {
    Item item{};
    append_item_custom_attributes(elem.attributes, FeedFormat::Rss2, item, options);

    for (const auto& child : elem.children) {
        if (!child.namespace_uri.empty()) {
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
            // RSS <description> frequently contains escaped HTML markup
            const bool looks_html = body.contains('<') && body.contains('>');
            item.summary = Text{body, looks_html ? TextType::Html : TextType::Plain};
        } else if (child.local_name == "author") {
            const auto a = child.trimmed_text();
            if (!a.empty()) {
                item.authors.push_back(parse_rss_person(a));
            }
        } else if (child.local_name == "category") {
            const auto term = child.trimmed_text();
            if (!term.empty()) {
                Category cat{.term = term, .scheme = std::nullopt, .label = std::nullopt};
                if (const auto dom = child.attr("domain"); dom && !trim_ascii(*dom).empty()) {
                    cat.scheme = std::string{trim_ascii(*dom)};
                }
                item.categories.push_back(std::move(cat));
            }
        } else if (child.local_name == "comments") {
            const auto c = child.trimmed_text();
            if (!c.empty()) {
                item.comments_url = resolve_href(c, child.base_url, options);
            }
        } else if (child.local_name == "enclosure") {
            if (const auto url_attr = child.attr("url");
                url_attr && !trim_ascii(*url_attr).empty()) {
                Enclosure enc{};
                enc.url = resolve_href(*url_attr, child.base_url, options);
                if (const auto t = child.attr("type"); t && !trim_ascii(*t).empty()) {
                    enc.mime_type = std::string{trim_ascii(*t)};
                }
                if (const auto len = child.attr("length"); len) {
                    enc.length = parse_int_ascii<std::uint64_t>(*len);
                }
                item.enclosures.push_back(std::move(enc));
            }
        } else if (child.local_name == "guid") {
            const auto g = child.trimmed_text();
            if (!g.empty()) {
                item.id = g;
                // Per RSS 2.0 spec, isPermaLink defaults to true unless explicitly "false"
                if (const auto perm = child.attr("isPermaLink"); perm) {
                    item.id_is_permalink = !iequals_ascii(trim_ascii(*perm), "false");
                } else {
                    item.id_is_permalink = true;
                }
            }
        } else if (child.local_name == "pubDate") {
            if (auto ts = parse_feed_timestamp(child.trimmed_text()); ts) {
                item.published = *ts;
            } else {
                if (options.mode == ParseMode::Strict) {
                    return std::unexpected(ts.error());
                }
                diag.warn(std::format("Invalid item pubDate '{}'", child.trimmed_text()),
                          child.location);
            }
        } else if (child.local_name == "source") {
            const auto st = child.trimmed_text();
            if (!st.empty()) {
                item.source_title = st;
            }
            if (const auto su = child.attr("url"); su && !trim_ascii(*su).empty()) {
                item.source_url = resolve_href(*su, child.base_url, options);
            }
        } else if (options.preserve_extensions) {
            item.extensions.push_back(to_extension_node(child));
        }
    }

    if (options.mode == ParseMode::Strict && !item.title && !item.summary) {
        return std::unexpected(
            Error{ErrorCode::MissingRequiredField,
                  "RSS 2.0 <item> must contain at least <title> or <description>",
                  elem.location});
    }

    return item;
}

std::expected<void, Error> validate_rss2_metadata(const FeedMetadata& meta,
                                                  const ParseOptions& options,
                                                  const DiagnosticSink& diag) {
    if (!meta.title || !meta.link || !meta.subtitle) {
        if (options.mode == ParseMode::Strict) {
            return std::unexpected(Error{
                ErrorCode::MissingRequiredField,
                "RSS 2.0 <channel> requires <title>, <link>, and <description>",
                {}});
        }
        diag.warn("RSS 2.0 <channel> is missing one or more required elements (title/link/description)");
    }
    return {};
}

std::expected<Feed, Error> parse_rss2_document(const xml::XmlElement& root,
                                               const ParseOptions& options,
                                               const DiagnosticSink& diag) {
    const xml::XmlElement* channel = nullptr;
    for (const auto& child : root.children) {
        if (iequals_ascii(child.local_name, "channel")) {
            channel = &child;
            break;
        }
    }
    if (!channel) {
        return std::unexpected(
            Error{ErrorCode::MissingRequiredField, "Missing <channel> inside <rss>", root.location});
    }

    Feed feed{};
    feed.format = FeedFormat::Rss2;
    append_declared_namespaces(root.declared_namespaces, feed, options);
    append_feed_custom_attributes(root.attributes, FeedFormat::Rss2, feed, options);
    append_declared_namespaces(channel->declared_namespaces, feed, options);
    append_feed_custom_attributes(channel->attributes, FeedFormat::Rss2, feed, options);

    for (const auto& child : channel->children) {
        if (child.namespace_uri.empty() && iequals_ascii(child.local_name, "item")) {
            if (feed.items.size() >= options.limits.max_items) {
                return std::unexpected(
                    Error{ErrorCode::LimitExceeded,
                          std::format("Item count exceeds max_items ({})", options.limits.max_items),
                          child.location});
            }
            auto item_res = parse_rss2_item(child, options, diag);
            if (!item_res) {
                return std::unexpected(item_res.error());
            }
            feed.items.push_back(std::move(*item_res));
        } else {
            parse_rss2_channel_child(child, feed, options, diag);
        }
    }

    if (auto valid = validate_rss2_metadata(feed, options, diag); !valid) {
        return std::unexpected(valid.error());
    }

    return feed;
}

std::expected<std::string, Error> serialize_rss2_feed(const Feed& feed,
                                                      const SerializeOptions& options) {
    bool use_atom_ns = feed.self_link.has_value();
    bool use_content_ns = false;
    bool use_dc_ns = false;
    bool use_media_ns = false;

    for (const auto& item : feed.items) {
        if (item.content && !item.content->empty()) {
            use_content_ns = true;
        }
        if (!item.media.empty()) {
            use_media_ns = true;
        }
        for (const auto& a : item.authors) {
            if (!a.email) {
                use_dc_ns = true;
            }
        }
        if (item.updated) {
            use_atom_ns = true;
        }
    }

    std::flat_map<std::string, std::string> fixed_root_ns;
    if (use_atom_ns) {
        fixed_root_ns.insert_or_assign("atom", std::string{xml::ns::kAtom1});
    }
    if (use_content_ns) {
        fixed_root_ns.insert_or_assign("content", std::string{xml::ns::kContent});
    }
    if (use_dc_ns) {
        fixed_root_ns.insert_or_assign("dc", std::string{xml::ns::kDc});
    }
    if (use_media_ns) {
        fixed_root_ns.insert_or_assign("media", std::string{xml::ns::kMediaHttp});
    }
    const auto custom_root_ns =
        collect_root_custom_namespaces(feed, fixed_root_ns, options.include_extensions);
    std::flat_map<std::string, std::string> active_ns = fixed_root_ns;
    for (const auto& [pfx, uri] : custom_root_ns) {
        active_ns.insert_or_assign(pfx, uri);
    }

    XmlWriter w(options);
    if (options.include_xml_declaration) {
        w.raw("<?xml version=\"1.0\" encoding=\"UTF-8\"?>");
    }

    w.line_indent(0U);
    w.raw("<rss version=\"2.0\"");
    if (use_atom_ns) {
        w.raw(" xmlns:atom=\"http://www.w3.org/2005/Atom\"");
    }
    if (use_content_ns) {
        w.raw(" xmlns:content=\"http://purl.org/rss/1.0/modules/content/\"");
    }
    if (use_dc_ns) {
        w.raw(" xmlns:dc=\"http://purl.org/dc/elements/1.1/\"");
    }
    if (use_media_ns) {
        w.raw(" xmlns:media=\"http://search.yahoo.com/mrss/\"");
    }
    for (const auto& [pfx, uri] : custom_root_ns) {
        w.raw(" xmlns:");
        w.raw(pfx);
        w.raw("=\"");
        w.raw(xml::escape_xml_attr(uri));
        w.raw("\"");
    }
    w.raw(">");

    w.line_indent(1U);
    w.raw("<channel");
    if (options.include_extensions && !feed.attributes.empty()) {
        w.write_custom_attrs(feed.attributes, active_ns);
    }
    w.raw(">");

    w.simple_elem(2U, "title", feed.title ? feed.title->value : std::string_view{});
    const auto chan_link = feed.primary_link();
    w.simple_elem(2U, "link", chan_link ? *chan_link : std::string_view{});
    w.simple_elem(2U, "description", feed.subtitle ? feed.subtitle->value : std::string_view{});

    if (feed.self_link) {
        w.line_indent(2U);
        w.raw("<atom:link href=\"");
        w.raw(xml::escape_xml_attr(*feed.self_link));
        w.raw("\" rel=\"self\" type=\"application/rss+xml\"/>");
    }
    if (feed.language) {
        w.simple_elem(2U, "language", *feed.language);
    }
    if (feed.rights) {
        w.simple_elem(2U, "copyright", *feed.rights);
    }
    if (feed.generator) {
        w.simple_elem(2U, "generator", *feed.generator);
    }
    if (feed.updated) {
        w.simple_elem(2U, "lastBuildDate", format_rfc822_utc(*feed.updated));
    }
    if (feed.ttl) {
        w.simple_elem(2U, "ttl", std::to_string(feed.ttl->count()));
    }
    for (const auto& author : feed.authors) {
        if (author.email && !author.name.empty() && author.name != *author.email) {
            w.simple_elem(2U, "managingEditor", std::format("{} ({})", *author.email, author.name));
        } else if (author.email) {
            w.simple_elem(2U, "managingEditor", *author.email);
        } else if (!author.name.empty()) {
            w.simple_elem(2U, "managingEditor", author.name);
        }
    }
    for (const auto& cat : feed.categories) {
        w.line_indent(2U);
        w.raw("<category");
        if (cat.scheme) {
            w.raw(" domain=\"");
            w.raw(xml::escape_xml_attr(*cat.scheme));
            w.raw("\"");
        }
        w.raw(">");
        w.raw(xml::escape_xml_text(cat.term));
        w.raw("</category>");
    }
    if (feed.image && !feed.image->url.empty()) {
        w.line_indent(2U);
        w.raw("<image>");
        w.simple_elem(3U, "url", feed.image->url);
        w.simple_elem(3U, "title", feed.image->title ? *feed.image->title
                                                     : (feed.title ? feed.title->value : ""));
        w.simple_elem(3U, "link", feed.image->link ? *feed.image->link
                                                   : (chan_link ? std::string{*chan_link} : ""));
        if (feed.image->width) {
            w.simple_elem(3U, "width", std::to_string(*feed.image->width));
        }
        if (feed.image->height) {
            w.simple_elem(3U, "height", std::to_string(*feed.image->height));
        }
        w.line_indent(2U);
        w.raw("</image>");
    }
    if (options.include_extensions) {
        for (const auto& ext : feed.extensions) {
            w.write_extension(2U, ext, active_ns);
        }
    }

    for (const auto& item : feed.items) {
        w.line_indent(2U);
        w.raw("<item");
        if (options.include_extensions && !item.attributes.empty()) {
            w.write_custom_attrs(item.attributes, active_ns);
        }
        w.raw(">");

        if (item.title) {
            w.simple_elem(3U, "title", item.title->value);
        }
        if (const auto ilink = item.primary_link(); ilink) {
            w.simple_elem(3U, "link", *ilink);
        }
        if (item.summary) {
            w.simple_elem(3U, "description", item.summary->value);
        }
        if (item.content && !item.content->empty()) {
            w.simple_elem(3U, "content:encoded", item.content->value);
        }
        if (item.id) {
            w.line_indent(3U);
            w.raw("<guid isPermaLink=\"");
            w.raw(item.id_is_permalink ? "true" : "false");
            w.raw("\">");
            w.raw(xml::escape_xml_text(*item.id));
            w.raw("</guid>");
        }
        if (item.published) {
            w.simple_elem(3U, "pubDate", format_rfc822_utc(*item.published));
        }
        if (item.updated) {
            w.simple_elem(3U, "atom:updated", format_rfc3339_utc(*item.updated));
        }
        for (const auto& author : item.authors) {
            if (author.email) {
                if (!author.name.empty() && author.name != *author.email) {
                    w.simple_elem(3U, "author", std::format("{} ({})", *author.email, author.name));
                } else {
                    w.simple_elem(3U, "author", *author.email);
                }
            } else if (!author.name.empty()) {
                w.simple_elem(3U, "dc:creator", author.name);
            }
        }
        for (const auto& cat : item.categories) {
            w.line_indent(3U);
            w.raw("<category");
            if (cat.scheme) {
                w.raw(" domain=\"");
                w.raw(xml::escape_xml_attr(*cat.scheme));
                w.raw("\"");
            }
            w.raw(">");
            w.raw(xml::escape_xml_text(cat.term));
            w.raw("</category>");
        }
        if (item.comments_url) {
            w.simple_elem(3U, "comments", *item.comments_url);
        }
        for (const auto& enc : item.enclosures) {
            w.line_indent(3U);
            w.raw("<enclosure url=\"");
            w.raw(xml::escape_xml_attr(enc.url));
            w.raw("\" length=\"");
            w.raw(std::to_string(enc.length.value_or(0U)));
            w.raw("\" type=\"");
            w.raw(xml::escape_xml_attr(enc.mime_type.value_or("application/octet-stream")));
            w.raw("\"/>");
        }
        for (const auto& m : item.media) {
            w.line_indent(3U);
            w.raw("<media:content url=\"");
            w.raw(xml::escape_xml_attr(m.url));
            w.raw("\"");
            if (m.mime_type) {
                w.raw(" type=\"");
                w.raw(xml::escape_xml_attr(*m.mime_type));
                w.raw("\"");
            }
            if (m.medium) {
                w.raw(" medium=\"");
                w.raw(xml::escape_xml_attr(*m.medium));
                w.raw("\"");
            }
            if (m.file_size) {
                w.raw(std::format(" fileSize=\"{}\"", *m.file_size));
            }
            if (m.width) {
                w.raw(std::format(" width=\"{}\"", *m.width));
            }
            if (m.height) {
                w.raw(std::format(" height=\"{}\"", *m.height));
            }
            if (m.duration) {
                w.raw(std::format(" duration=\"{}\"", m.duration->count()));
            }
            if (!m.title && !m.description && m.thumbnails.empty()) {
                w.raw("/>");
            } else {
                w.raw(">");
                if (m.title) {
                    w.simple_elem(4U, "media:title", *m.title);
                }
                if (m.description) {
                    w.simple_elem(4U, "media:description", *m.description);
                }
                for (const auto& th : m.thumbnails) {
                    w.line_indent(4U);
                    w.raw("<media:thumbnail url=\"");
                    w.raw(xml::escape_xml_attr(th.url));
                    w.raw("\"");
                    if (th.width) {
                        w.raw(std::format(" width=\"{}\"", *th.width));
                    }
                    if (th.height) {
                        w.raw(std::format(" height=\"{}\"", *th.height));
                    }
                    w.raw("/>");
                }
                w.line_indent(3U);
                w.raw("</media:content>");
            }
        }
        if (item.source_title || item.source_url) {
            w.line_indent(3U);
            w.raw("<source");
            if (item.source_url) {
                w.raw(" url=\"");
                w.raw(xml::escape_xml_attr(*item.source_url));
                w.raw("\"");
            }
            w.raw(">");
            if (item.source_title) {
                w.raw(xml::escape_xml_text(*item.source_title));
            }
            w.raw("</source>");
        }
        if (options.include_extensions) {
            for (const auto& ext : item.extensions) {
                w.write_extension(3U, ext, active_ns);
            }
        }

        w.line_indent(2U);
        w.raw("</item>");
    }

    w.line_indent(1U);
    w.raw("</channel>");
    w.line_indent(0U);
    w.raw("</rss>");
    return w.finish();
}

} // namespace librss::detail::format
