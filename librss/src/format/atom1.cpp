#include "format/atom1.hpp"

#include "date/datetime.hpp"
#include "format/extensions.hpp"
#include "text_utils.hpp"
#include "xml/entities.hpp"

#include <format>

namespace librss::detail::format {
namespace {

[[nodiscard]] bool is_atom_ns(std::string_view uri) noexcept {
    return uri.empty() || uri == xml::ns::kAtom1 || uri == xml::ns::kAtom03;
}

[[nodiscard]] Text parse_atom_text(const xml::XmlElement& elem) {
    const auto type_attr = elem.attr("type");
    if (type_attr) {
        const auto t = trim_ascii(*type_attr);
        if (iequals_ascii(t, "xhtml") || iequals_ascii(t, "application/xhtml+xml")) {
            // Per RFC 4287 §3.1.1.3, unwrap single xhtml <div> wrapper if present
            if (elem.children.size() == 1U && elem.children.front().local_name == "div") {
                return Text{elem.children.front().serialize_inner_xml(), TextType::Xhtml};
            }
            return Text{elem.serialize_inner_xml(), TextType::Xhtml};
        }
        if (iequals_ascii(t, "html") || iequals_ascii(t, "text/html")) {
            return Text{elem.text(), TextType::Html};
        }
    }
    return Text{elem.text(), TextType::Plain};
}

[[nodiscard]] Category parse_atom_category(const xml::XmlElement& elem) {
    Category cat{};
    if (const auto term = elem.attr("term"); term) {
        cat.term = std::string{trim_ascii(*term)};
    }
    if (cat.term.empty()) {
        cat.term = elem.trimmed_text();
    }
    if (const auto scheme = elem.attr("scheme"); scheme && !trim_ascii(*scheme).empty()) {
        cat.scheme = std::string{trim_ascii(*scheme)};
    }
    if (const auto label = elem.attr("label"); label && !trim_ascii(*label).empty()) {
        cat.label = std::string{trim_ascii(*label)};
    }
    return cat;
}

class AtomWriter {
public:
    explicit AtomWriter(const SerializeOptions& opts) : opts_(opts) {}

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

    void text_elem(std::size_t depth, std::string_view tag, const Text& t) {
        line_indent(depth);
        out_.push_back('<');
        out_.append(tag);
        if (t.type == TextType::Html) {
            out_.append(" type=\"html\">");
            out_.append(xml::escape_xml_text(t.value));
        } else if (t.type == TextType::Xhtml) {
            out_.append(" type=\"xhtml\"><div xmlns=\"http://www.w3.org/1999/xhtml\">");
            out_.append(t.value);
            out_.append("</div>");
        } else {
            out_.append(">");
            out_.append(xml::escape_xml_text(t.value));
        }
        out_.append("</");
        out_.append(tag);
        out_.push_back('>');
    }

    void person_elem(std::size_t depth, std::string_view tag, const Person& p) {
        line_indent(depth);
        out_.push_back('<');
        out_.append(tag);
        out_.push_back('>');
        simple_elem(depth + 1U, "name", p.name.empty() ? p.email.value_or("Unknown") : p.name);
        if (p.email) {
            simple_elem(depth + 1U, "email", *p.email);
        }
        if (p.uri) {
            simple_elem(depth + 1U, "uri", *p.uri);
        }
        line_indent(depth);
        out_.append("</");
        out_.append(tag);
        out_.push_back('>');
    }

    void link_elem(std::size_t depth, const Link& l) {
        line_indent(depth);
        out_.append("<link href=\"");
        out_.append(xml::escape_xml_attr(l.href));
        out_.append("\" rel=\"");
        out_.append(xml::escape_xml_attr(l.rel.empty() ? "alternate" : l.rel));
        out_.push_back('"');
        if (l.type) {
            out_.append(" type=\"");
            out_.append(xml::escape_xml_attr(*l.type));
            out_.push_back('"');
        }
        if (l.title) {
            out_.append(" title=\"");
            out_.append(xml::escape_xml_attr(*l.title));
            out_.push_back('"');
        }
        if (l.length) {
            out_.append(std::format(" length=\"{}\"", *l.length));
        }
        out_.append("/>");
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

void parse_atom_feed_child(const xml::XmlElement& child,
                           FeedMetadata& meta,
                           const ParseOptions& options,
                           const DiagnosticSink& diag) {
    if (!is_atom_ns(child.namespace_uri)) {
        if (apply_feed_extension(child, meta, options, diag)) {
            return;
        }
        if (options.preserve_extensions) {
            meta.extensions.push_back(to_extension_node(child));
        }
        return;
    }

    if (child.local_name == "id") {
        const auto v = child.trimmed_text();
        if (!v.empty()) {
            meta.id = v;
        }
    } else if (child.local_name == "title") {
        meta.title = parse_atom_text(child);
    } else if (child.local_name == "subtitle" || child.local_name == "tagline") {
        meta.subtitle = parse_atom_text(child);
    } else if (child.local_name == "link") {
        Link l = parse_atom_link(child, options);
        if (!l.href.empty()) {
            if (iequals_ascii(l.rel, "self") && !meta.self_link) {
                meta.self_link = l.href;
            } else if (iequals_ascii(l.rel, "alternate") && !meta.link) {
                meta.link = l.href;
            }
            meta.links.push_back(std::move(l));
        }
    } else if (child.local_name == "updated" || child.local_name == "modified") {
        if (auto ts = parse_feed_timestamp(child.trimmed_text()); ts) {
            meta.updated = *ts;
        } else {
            diag.warn(std::format("Invalid Atom feed updated '{}'", child.trimmed_text()),
                      child.location);
        }
    } else if (child.local_name == "author") {
        Person p = parse_atom_person(child, options);
        if (!p.name.empty() || p.email || p.uri) {
            meta.authors.push_back(std::move(p));
        }
    } else if (child.local_name == "category") {
        Category cat = parse_atom_category(child);
        if (!cat.term.empty()) {
            meta.categories.push_back(std::move(cat));
        }
    } else if (child.local_name == "rights" || child.local_name == "copyright") {
        const auto r = child.trimmed_text();
        if (!r.empty()) {
            meta.rights = r;
        }
    } else if (child.local_name == "generator") {
        const auto g = child.trimmed_text();
        if (!g.empty()) {
            meta.generator = g;
        }
    } else if (child.local_name == "logo") {
        const auto u = child.trimmed_text();
        if (!u.empty()) {
            meta.image = Image{.url = resolve_href(u, child.base_url, options),
                               .title = std::nullopt,
                               .link = std::nullopt,
                               .width = std::nullopt,
                               .height = std::nullopt};
        }
    } else if (child.local_name == "icon") {
        const auto u = child.trimmed_text();
        if (!u.empty()) {
            meta.icon = resolve_href(u, child.base_url, options);
        }
    } else if (options.preserve_extensions && child.local_name != "contributor") {
        meta.extensions.push_back(to_extension_node(child));
    }
}

std::expected<Item, Error> parse_atom_entry(const xml::XmlElement& elem,
                                            const ParseOptions& options,
                                            const DiagnosticSink& diag) {
    Item item{};
    append_item_custom_attributes(elem.attributes, FeedFormat::Atom1, item, options);

    for (const auto& child : elem.children) {
        if (!is_atom_ns(child.namespace_uri)) {
            if (apply_item_extension(child, item, options, diag)) {
                continue;
            }
            if (options.preserve_extensions) {
                item.extensions.push_back(to_extension_node(child));
            }
            continue;
        }

        if (child.local_name == "id") {
            const auto v = child.trimmed_text();
            if (!v.empty()) {
                item.id = v;
                item.id_is_permalink =
                    istarts_with_ascii(v, "http://") || istarts_with_ascii(v, "https://");
            }
        } else if (child.local_name == "title") {
            item.title = parse_atom_text(child);
        } else if (child.local_name == "summary") {
            item.summary = parse_atom_text(child);
        } else if (child.local_name == "content") {
            if (const auto src = child.attr("src"); src && !trim_ascii(*src).empty()) {
                const auto resolved = resolve_href(*src, child.base_url, options);
                Link l{.href = resolved, .rel = "related"};
                if (const auto t = child.attr("type"); t && !trim_ascii(*t).empty()) {
                    l.type = std::string{trim_ascii(*t)};
                }
                item.links.push_back(l);
                item.enclosures.push_back(
                    Enclosure{.url = resolved, .mime_type = l.type, .length = std::nullopt});
            } else {
                item.content = parse_atom_text(child);
            }
        } else if (child.local_name == "link") {
            Link l = parse_atom_link(child, options);
            if (!l.href.empty()) {
                if (iequals_ascii(l.rel, "alternate") && !item.link) {
                    item.link = l.href;
                } else if (iequals_ascii(l.rel, "enclosure")) {
                    item.enclosures.push_back(
                        Enclosure{.url = l.href, .mime_type = l.type, .length = l.length});
                } else if (iequals_ascii(l.rel, "replies") && !item.comments_url) {
                    item.comments_url = l.href;
                }
                item.links.push_back(std::move(l));
            }
        } else if (child.local_name == "published" || child.local_name == "issued" ||
                   child.local_name == "created") {
            if (!item.published) {
                if (auto ts = parse_feed_timestamp(child.trimmed_text()); ts) {
                    item.published = *ts;
                } else if (options.mode == ParseMode::Strict) {
                    return std::unexpected(ts.error());
                } else {
                    diag.warn(std::format("Invalid Atom published '{}'", child.trimmed_text()),
                              child.location);
                }
            }
        } else if (child.local_name == "updated" || child.local_name == "modified") {
            if (auto ts = parse_feed_timestamp(child.trimmed_text()); ts) {
                item.updated = *ts;
            } else if (options.mode == ParseMode::Strict) {
                return std::unexpected(ts.error());
            } else {
                diag.warn(std::format("Invalid Atom updated '{}'", child.trimmed_text()),
                          child.location);
            }
        } else if (child.local_name == "author") {
            Person p = parse_atom_person(child, options);
            if (!p.name.empty() || p.email || p.uri) {
                item.authors.push_back(std::move(p));
            }
        } else if (child.local_name == "contributor") {
            Person p = parse_atom_person(child, options);
            if (!p.name.empty() || p.email || p.uri) {
                item.contributors.push_back(std::move(p));
            }
        } else if (child.local_name == "category") {
            Category cat = parse_atom_category(child);
            if (!cat.term.empty()) {
                item.categories.push_back(std::move(cat));
            }
        } else if (child.local_name == "rights") {
            const auto r = child.trimmed_text();
            if (!r.empty()) {
                item.rights = r;
            }
        } else if (child.local_name == "source") {
            std::optional<std::string> source_link;
            std::optional<std::string> source_id;
            for (const auto& sub : child.children) {
                if (sub.local_name == "title") {
                    const auto st = sub.trimmed_text();
                    if (!st.empty()) {
                        item.source_title = st;
                    }
                } else if (sub.local_name == "link") {
                    const auto l = parse_atom_link(sub, options);
                    if (!l.href.empty() && !source_link) {
                        source_link = l.href;
                    }
                } else if (sub.local_name == "id" && !source_id) {
                    const auto sid = sub.trimmed_text();
                    if (!sid.empty()) {
                        source_id = sid;
                    }
                }
            }
            if (source_link) {
                item.source_url = std::move(source_link);
            } else if (source_id) {
                item.source_url = std::move(source_id);
            }
        } else if (options.preserve_extensions) {
            item.extensions.push_back(to_extension_node(child));
        }
    }

    if (options.mode == ParseMode::Strict && (!item.id || !item.title || !item.updated)) {
        return std::unexpected(
            Error{ErrorCode::MissingRequiredField,
                  "Atom 1.0 <entry> requires <id>, <title>, and <updated>",
                  elem.location});
    }

    return item;
}

std::expected<void, Error> validate_atom1_metadata(const FeedMetadata& meta,
                                                   const ParseOptions& options,
                                                   const DiagnosticSink& diag) {
    if (!meta.id || !meta.title || !meta.updated) {
        if (options.mode == ParseMode::Strict) {
            return std::unexpected(
                Error{ErrorCode::MissingRequiredField,
                      "Atom 1.0 <feed> requires <id>, <title>, and <updated>",
                      {}});
        }
        diag.warn("Atom 1.0 <feed> is missing one or more required elements (id/title/updated)");
    }
    return {};
}

std::expected<Feed, Error> parse_atom1_document(const xml::XmlElement& root,
                                                const ParseOptions& options,
                                                const DiagnosticSink& diag) {
    Feed feed{};
    feed.format = FeedFormat::Atom1;
    append_declared_namespaces(root.declared_namespaces, feed, options);
    append_feed_custom_attributes(root.attributes, FeedFormat::Atom1, feed, options);

    for (const auto& child : root.children) {
        if (is_atom_ns(child.namespace_uri) && child.local_name == "entry") {
            if (feed.items.size() >= options.limits.max_items) {
                return std::unexpected(
                    Error{ErrorCode::LimitExceeded,
                          std::format("Item count exceeds max_items ({})", options.limits.max_items),
                          child.location});
            }
            auto entry_res = parse_atom_entry(child, options, diag);
            if (!entry_res) {
                return std::unexpected(entry_res.error());
            }
            feed.items.push_back(std::move(*entry_res));
        } else {
            parse_atom_feed_child(child, feed, options, diag);
        }
    }

    if (auto valid = validate_atom1_metadata(feed, options, diag); !valid) {
        return std::unexpected(valid.error());
    }

    return feed;
}

std::expected<std::string, Error> serialize_atom1_feed(const Feed& feed,
                                                       const SerializeOptions& options) {
    bool use_media_ns = false;
    for (const auto& item : feed.items) {
        if (!item.media.empty()) {
            use_media_ns = true;
            break;
        }
    }

    std::flat_map<std::string, std::string> fixed_root_ns;
    if (use_media_ns) {
        fixed_root_ns.insert_or_assign("media", std::string{xml::ns::kMediaHttp});
    }
    const auto custom_root_ns =
        collect_root_custom_namespaces(feed, fixed_root_ns, options.include_extensions);
    std::flat_map<std::string, std::string> active_ns = fixed_root_ns;
    for (const auto& [pfx, uri] : custom_root_ns) {
        active_ns.insert_or_assign(pfx, uri);
    }

    AtomWriter w(options);
    if (options.include_xml_declaration) {
        w.raw("<?xml version=\"1.0\" encoding=\"UTF-8\"?>");
    }

    w.line_indent(0U);
    w.raw("<feed xmlns=\"http://www.w3.org/2005/Atom\"");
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
    if (feed.language) {
        w.raw(" xml:lang=\"");
        w.raw(xml::escape_xml_attr(*feed.language));
        w.raw("\"");
    }
    if (options.include_extensions && !feed.attributes.empty()) {
        w.write_custom_attrs(feed.attributes, active_ns);
    }
    w.raw(">");

    const std::string feed_id = feed.id
                                    ? *feed.id
                                    : (feed.self_link ? *feed.self_link
                                                      : (feed.primary_link()
                                                             ? std::string{*feed.primary_link()}
                                                             : "urn:librss:feed"));
    w.simple_elem(1U, "id", feed_id);
    w.text_elem(1U, "title", feed.title.value_or(Text{"", TextType::Plain}));
    if (feed.subtitle) {
        w.text_elem(1U, "subtitle", *feed.subtitle);
    }

    Timestamp feed_updated = feed.updated.value_or(Timestamp{});
    if (!feed.updated) {
        for (const auto& item : feed.items) {
            if (const auto ts = item.latest_timestamp(); ts && *ts > feed_updated) {
                feed_updated = *ts;
            }
        }
    }
    w.simple_elem(1U, "updated", format_rfc3339_utc(feed_updated));

    // Emit feed links without duplicates
    bool emitted_self = false;
    bool emitted_alt = false;
    for (const auto& l : feed.links) {
        if (iequals_ascii(l.rel, "self")) {
            emitted_self = true;
        } else if (iequals_ascii(l.rel, "alternate")) {
            emitted_alt = true;
        }
        w.link_elem(1U, l);
    }
    if (!emitted_alt && feed.link) {
        w.link_elem(1U, Link{.href = *feed.link, .rel = "alternate"});
    }
    if (!emitted_self && feed.self_link) {
        w.link_elem(
            1U, Link{.href = *feed.self_link, .rel = "self", .type = "application/atom+xml"});
    }

    for (const auto& author : feed.authors) {
        w.person_elem(1U, "author", author);
    }
    for (const auto& cat : feed.categories) {
        w.line_indent(1U);
        w.raw("<category term=\"");
        w.raw(xml::escape_xml_attr(cat.term));
        w.raw("\"");
        if (cat.scheme) {
            w.raw(" scheme=\"");
            w.raw(xml::escape_xml_attr(*cat.scheme));
            w.raw("\"");
        }
        if (cat.label) {
            w.raw(" label=\"");
            w.raw(xml::escape_xml_attr(*cat.label));
            w.raw("\"");
        }
        w.raw("/>");
    }
    if (feed.rights) {
        w.simple_elem(1U, "rights", *feed.rights);
    }
    if (feed.generator) {
        w.simple_elem(1U, "generator", *feed.generator);
    }
    if (feed.image && !feed.image->url.empty()) {
        w.simple_elem(1U, "logo", feed.image->url);
    }
    if (feed.icon) {
        w.simple_elem(1U, "icon", *feed.icon);
    }
    if (options.include_extensions) {
        for (const auto& ext : feed.extensions) {
            w.write_extension(1U, ext, active_ns);
        }
    }

    for (std::size_t idx = 0; idx < feed.items.size(); ++idx) {
        const auto& item = feed.items[idx];
        w.line_indent(1U);
        w.raw("<entry");
        if (options.include_extensions && !item.attributes.empty()) {
            w.write_custom_attrs(item.attributes, active_ns);
        }
        w.raw(">");

        const std::string entry_id =
            item.id ? *item.id
                    : (item.primary_link() ? std::string{*item.primary_link()}
                                           : std::format("urn:librss:entry:{}", idx));
        w.simple_elem(2U, "id", entry_id);
        w.text_elem(2U, "title", item.title.value_or(Text{"", TextType::Plain}));

        const Timestamp entry_updated = item.latest_timestamp().value_or(feed_updated);
        w.simple_elem(2U, "updated", format_rfc3339_utc(entry_updated));
        if (item.published) {
            w.simple_elem(2U, "published", format_rfc3339_utc(*item.published));
        }

        bool entry_emitted_alt = false;
        for (const auto& l : item.links) {
            if (iequals_ascii(l.rel, "alternate")) {
                entry_emitted_alt = true;
            }
            w.link_elem(2U, l);
        }
        if (!entry_emitted_alt && item.link) {
            w.link_elem(2U, Link{.href = *item.link, .rel = "alternate"});
        }
        for (const auto& enc : item.enclosures) {
            bool already_linked = false;
            for (const auto& l : item.links) {
                if (iequals_ascii(l.rel, "enclosure") && l.href == enc.url) {
                    already_linked = true;
                    break;
                }
            }
            if (!already_linked) {
                w.link_elem(2U,
                            Link{.href = enc.url,
                                 .rel = "enclosure",
                                 .type = enc.mime_type,
                                 .title = std::nullopt,
                                 .length = enc.length});
            }
        }
        for (const auto& author : item.authors) {
            w.person_elem(2U, "author", author);
        }
        for (const auto& contrib : item.contributors) {
            w.person_elem(2U, "contributor", contrib);
        }
        for (const auto& cat : item.categories) {
            w.line_indent(2U);
            w.raw("<category term=\"");
            w.raw(xml::escape_xml_attr(cat.term));
            w.raw("\"");
            if (cat.scheme) {
                w.raw(" scheme=\"");
                w.raw(xml::escape_xml_attr(*cat.scheme));
                w.raw("\"");
            }
            if (cat.label) {
                w.raw(" label=\"");
                w.raw(xml::escape_xml_attr(*cat.label));
                w.raw("\"");
            }
            w.raw("/>");
        }
        if (item.summary) {
            w.text_elem(2U, "summary", *item.summary);
        }
        if (item.content) {
            w.text_elem(2U, "content", *item.content);
        }
        if (item.rights) {
            w.simple_elem(2U, "rights", *item.rights);
        }
        for (const auto& m : item.media) {
            w.line_indent(2U);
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
            w.raw("/>");
        }
        if (options.include_extensions) {
            for (const auto& ext : item.extensions) {
                w.write_extension(2U, ext, active_ns);
            }
        }

        w.line_indent(1U);
        w.raw("</entry>");
    }

    w.line_indent(0U);
    w.raw("</feed>");
    return w.finish();
}

} // namespace librss::detail::format
