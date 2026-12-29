#include "format/extensions.hpp"

#include "date/datetime.hpp"
#include "text_utils.hpp"
#include "url.hpp"
#include "xml/entities.hpp"

#include <format>

namespace librss::detail::format {
namespace {

[[nodiscard]] std::optional<MediaThumbnail>
parse_media_thumbnail(const xml::XmlElement& elem, const ParseOptions& options) {
    const auto url_attr = elem.attr("url");
    if (!url_attr || trim_ascii(*url_attr).empty()) {
        return std::nullopt;
    }
    MediaThumbnail thumb{};
    thumb.url = resolve_href(*url_attr, elem.base_url, options);
    if (const auto w = elem.attr("width"); w) {
        thumb.width = parse_int_ascii<std::uint32_t>(*w);
    }
    if (const auto h = elem.attr("height"); h) {
        thumb.height = parse_int_ascii<std::uint32_t>(*h);
    }
    return thumb;
}

[[nodiscard]] std::optional<MediaContent>
parse_media_content_elem(const xml::XmlElement& elem, const ParseOptions& options) {
    const auto url_attr = elem.attr("url");
    if (!url_attr || trim_ascii(*url_attr).empty()) {
        return std::nullopt;
    }

    MediaContent media{};
    media.url = resolve_href(*url_attr, elem.base_url, options);
    if (const auto t = elem.attr("type"); t && !trim_ascii(*t).empty()) {
        media.mime_type = std::string{trim_ascii(*t)};
    }
    if (const auto m = elem.attr("medium"); m && !trim_ascii(*m).empty()) {
        media.medium = std::string{trim_ascii(*m)};
    }
    if (const auto sz = elem.attr("fileSize"); sz) {
        media.file_size = parse_int_ascii<std::uint64_t>(*sz);
    }
    if (const auto w = elem.attr("width"); w) {
        media.width = parse_int_ascii<std::uint32_t>(*w);
    }
    if (const auto h = elem.attr("height"); h) {
        media.height = parse_int_ascii<std::uint32_t>(*h);
    }
    if (const auto dur = elem.attr("duration"); dur) {
        media.duration = parse_duration(*dur);
    }

    for (const auto& sub : elem.children) {
        if (!is_media_ns(sub.namespace_uri)) {
            continue;
        }
        if (sub.local_name == "title") {
            const auto t = sub.trimmed_text();
            if (!t.empty()) {
                media.title = t;
            }
        } else if (sub.local_name == "description") {
            const auto d = sub.trimmed_text();
            if (!d.empty()) {
                media.description = d;
            }
        } else if (sub.local_name == "thumbnail") {
            if (auto th = parse_media_thumbnail(sub, options); th) {
                media.thumbnails.push_back(std::move(*th));
            }
        }
    }

    return media;
}

void parse_itunes_category(const xml::XmlElement& elem,
                           std::vector<Category>& categories,
                           std::string_view parent_prefix = {}) {
    const auto text_attr = elem.attr("text");
    if (!text_attr || trim_ascii(*text_attr).empty()) {
        return;
    }
    std::string term;
    if (parent_prefix.empty()) {
        term = std::string{trim_ascii(*text_attr)};
    } else {
        term = std::format("{}/{}", parent_prefix, trim_ascii(*text_attr));
    }
    categories.push_back(Category{.term = term, .scheme = std::string{xml::ns::kItunes}, .label = std::nullopt});

    for (const auto& sub : elem.children) {
        if (sub.namespace_uri == xml::ns::kItunes && sub.local_name == "category") {
            parse_itunes_category(sub, categories, term);
        }
    }
}

} // namespace

bool is_media_ns(std::string_view uri) noexcept {
    return uri == xml::ns::kMediaHttp || uri == xml::ns::kMediaHttps;
}

std::string resolve_href(std::string_view href,
                         std::string_view base_url,
                         const ParseOptions& options) {
    const auto trimmed = trim_ascii(href);
    if (trimmed.empty()) {
        return {};
    }
    if (options.resolve_relative_urls && !base_url.empty()) {
        return resolve_relative_url(base_url, trimmed);
    }
    return std::string{trimmed};
}

Person parse_rss_person(std::string_view raw) {
    raw = trim_ascii(raw);
    Person person{};
    if (raw.empty()) {
        return person;
    }

    // Form 1: "email@example.com (Display Name)"
    const auto open_p = raw.find('(');
    const auto close_p = raw.rfind(')');
    if (open_p != std::string_view::npos && close_p != std::string_view::npos &&
        close_p > open_p) {
        const auto before = trim_ascii(raw.substr(0, open_p));
        const auto inside = trim_ascii(raw.substr(open_p + 1U, close_p - open_p - 1U));
        if (!inside.empty()) {
            person.name = std::string{inside};
        }
        if (!before.empty()) {
            if (before.contains('@')) {
                person.email = std::string{before};
                if (person.name.empty()) {
                    person.name = std::string{before};
                }
            } else if (person.name.empty()) {
                person.name = std::string{before};
            }
        }
        return person;
    }

    // Form 2: "Display Name <email@example.com>"
    const auto open_a = raw.find('<');
    const auto close_a = raw.rfind('>');
    if (open_a != std::string_view::npos && close_a != std::string_view::npos &&
        close_a > open_a) {
        const auto before = trim_ascii(raw.substr(0, open_a));
        const auto inside = trim_ascii(raw.substr(open_a + 1U, close_a - open_a - 1U));
        if (!before.empty()) {
            person.name = std::string{before};
        }
        if (!inside.empty()) {
            if (inside.contains('@')) {
                person.email = std::string{inside};
            } else {
                person.uri = std::string{inside};
            }
            if (person.name.empty()) {
                person.name = std::string{inside};
            }
        }
        return person;
    }

    // Form 3: Plain email or plain name
    person.name = std::string{raw};
    if (raw.contains('@') && !raw.contains(' ')) {
        person.email = std::string{raw};
    }
    return person;
}

Person parse_atom_person(const xml::XmlElement& elem, const ParseOptions& options) {
    Person person{};
    for (const auto& child : elem.children) {
        if (child.local_name == "name") {
            person.name = child.trimmed_text();
        } else if (child.local_name == "email") {
            const auto e = child.trimmed_text();
            if (!e.empty()) {
                person.email = e;
            }
        } else if (child.local_name == "uri" || child.local_name == "url") {
            const auto u = child.trimmed_text();
            if (!u.empty()) {
                person.uri = resolve_href(u, child.base_url, options);
            }
        }
    }
    if (person.name.empty()) {
        const auto fallback = elem.trimmed_text();
        if (!fallback.empty()) {
            return parse_rss_person(fallback);
        }
    }
    return person;
}

Link parse_atom_link(const xml::XmlElement& elem, const ParseOptions& options) {
    Link link{};
    if (const auto href = elem.attr("href"); href) {
        link.href = resolve_href(*href, elem.base_url, options);
    } else {
        const auto txt = elem.trimmed_text();
        if (!txt.empty()) {
            link.href = resolve_href(txt, elem.base_url, options);
        }
    }
    if (const auto rel = elem.attr("rel"); rel && !trim_ascii(*rel).empty()) {
        link.rel = std::string{trim_ascii(*rel)};
    } else {
        link.rel = "alternate";
    }
    if (const auto t = elem.attr("type"); t && !trim_ascii(*t).empty()) {
        link.type = std::string{trim_ascii(*t)};
    }
    if (const auto title = elem.attr("title"); title && !trim_ascii(*title).empty()) {
        link.title = std::string{trim_ascii(*title)};
    }
    if (const auto len = elem.attr("length"); len) {
        link.length = parse_int_ascii<std::uint64_t>(*len);
    }
    return link;
}

std::optional<std::chrono::seconds> parse_duration(std::string_view raw) noexcept {
    raw = trim_ascii(raw);
    if (raw.empty()) {
        return std::nullopt;
    }

    if (!raw.contains(':')) {
        // Might be decimal seconds e.g. "123.4"
        if (const auto dot = raw.find('.'); dot != std::string_view::npos) {
            raw = raw.substr(0, dot);
        }
        if (const auto sec = parse_int_ascii<std::int64_t>(raw); sec && *sec >= 0) {
            return std::chrono::seconds{*sec};
        }
        return std::nullopt;
    }

    // Parse MM:SS or HH:MM:SS
    std::int64_t parts[3] = {0, 0, 0};
    std::size_t count = 0;
    std::string_view rem = raw;
    while (!rem.empty() && count < 3U) {
        const auto colon = rem.find(':');
        auto seg = (colon == std::string_view::npos) ? rem : rem.substr(0, colon);
        if (colon == std::string_view::npos) {
            if (const auto dot = seg.find('.'); dot != std::string_view::npos) {
                seg = seg.substr(0, dot);
            }
        }
        const auto val = parse_int_ascii<std::int64_t>(seg);
        if (!val || *val < 0) {
            return std::nullopt;
        }
        parts[count++] = *val;
        if (colon == std::string_view::npos) {
            break;
        }
        rem.remove_prefix(colon + 1U);
    }

    if (count == 2U) {
        return std::chrono::seconds{parts[0] * 60 + parts[1]};
    }
    if (count == 3U) {
        return std::chrono::seconds{parts[0] * 3600 + parts[1] * 60 + parts[2]};
    }
    return std::nullopt;
}

ExtensionNode to_extension_node(const xml::XmlElement& elem) {
    ExtensionNode node{};
    node.namespace_uri = elem.namespace_uri;
    node.prefix = elem.prefix;
    node.name = elem.local_name;
    node.text = elem.text();
    node.ns_attributes.reserve(elem.attributes.size());
    for (const auto& a : elem.attributes) {
        node.attributes.insert_or_assign(a.raw_name, a.value);
        node.ns_attributes.push_back(to_extension_attribute(a));
    }
    node.children.reserve(elem.children.size());
    for (const auto& child : elem.children) {
        node.children.push_back(to_extension_node(child));
    }
    return node;
}

ExtensionAttribute to_extension_attribute(const xml::XmlAttribute& a) {
    return ExtensionAttribute{
        .namespace_uri = a.namespace_uri,
        .prefix = a.prefix,
        .name = a.local_name,
        .raw_name = a.raw_name,
        .value = a.value,
    };
}

void append_declared_namespaces(std::span<const std::pair<std::string, std::string>> decls,
                                FeedMetadata& meta,
                                const ParseOptions& options) {
    if (!options.preserve_extensions) {
        return;
    }
    for (const auto& [prefix, uri] : decls) {
        if (!prefix.empty()) {
            meta.namespaces.insert_or_assign(prefix, uri);
        }
    }
}

void append_feed_custom_attributes(std::span<const xml::XmlAttribute> attrs,
                                   FeedFormat fmt,
                                   FeedMetadata& meta,
                                   const ParseOptions& options) {
    for (const auto& a : attrs) {
        if (a.namespace_uri == xml::ns::kXml && a.local_name == "lang") {
            const auto trimmed = trim_ascii(a.value);
            if (!meta.language && !trimmed.empty()) {
                meta.language = std::string{trimmed};
            }
            continue;
        }
        if ((a.namespace_uri == xml::ns::kXml && a.local_name == "base") ||
            a.raw_name == "xml:base") {
            continue;
        }
        if ((fmt == FeedFormat::Rss2 || fmt == FeedFormat::Atom1) && a.prefix.empty() &&
            iequals_ascii(a.local_name, "version")) {
            continue;
        }
        if (fmt == FeedFormat::Rss1 && a.namespace_uri == xml::ns::kRdf &&
            a.local_name == "about") {
            continue;
        }
        if (!options.preserve_extensions) {
            continue;
        }
        ExtensionAttribute ext_attr = to_extension_attribute(a);
        bool replaced = false;
        for (auto& existing : meta.attributes) {
            if (existing.raw_name == ext_attr.raw_name) {
                existing = std::move(ext_attr);
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            meta.attributes.push_back(std::move(ext_attr));
        }
    }
}

void append_item_custom_attributes(std::span<const xml::XmlAttribute> attrs,
                                   FeedFormat fmt,
                                   Item& item,
                                   const ParseOptions& options) {
    if (!options.preserve_extensions) {
        return;
    }
    for (const auto& a : attrs) {
        if ((a.namespace_uri == xml::ns::kXml && a.local_name == "base") ||
            a.raw_name == "xml:base") {
            continue;
        }
        if (fmt == FeedFormat::Rss1 && a.namespace_uri == xml::ns::kRdf &&
            a.local_name == "about") {
            continue;
        }
        item.attributes.push_back(to_extension_attribute(a));
    }
}

namespace {

void record_ns_candidate(std::string_view prefix,
                         std::string_view uri,
                         const std::flat_map<std::string, std::string>& fixed_root_ns,
                         std::flat_map<std::string, std::string>& candidates) {
    if (prefix.empty() || prefix == "xml" || prefix == "xmlns" || uri.empty()) {
        return;
    }
    const std::string pfx_key{prefix};
    if (fixed_root_ns.contains(pfx_key)) {
        return;
    }
    if (const auto it = candidates.find(pfx_key); it != candidates.end()) {
        if (!it->second.empty() && it->second != uri) {
            it->second.clear(); // conflict: emit locally instead of hoisting to root
        }
    } else {
        candidates.insert_or_assign(pfx_key, std::string{uri});
    }
}

void collect_ext_ns_candidates(const ExtensionNode& node,
                               const std::flat_map<std::string, std::string>& fixed_root_ns,
                               std::flat_map<std::string, std::string>& candidates) {
    record_ns_candidate(node.prefix, node.namespace_uri, fixed_root_ns, candidates);
    for (const auto& a : node.ns_attributes) {
        record_ns_candidate(a.prefix, a.namespace_uri, fixed_root_ns, candidates);
    }
    for (const auto& ch : node.children) {
        collect_ext_ns_candidates(ch, fixed_root_ns, candidates);
    }
}

void emit_attr_pair(std::string& out, std::string_view name, std::string_view value) {
    out.push_back(' ');
    out.append(name);
    out.append("=\"");
    out.append(xml::escape_xml_attr(value));
    out.push_back('"');
}

} // namespace

std::flat_map<std::string, std::string>
collect_root_custom_namespaces(const Feed& feed,
                               const std::flat_map<std::string, std::string>& fixed_root_ns,
                               bool include_extensions) {
    std::flat_map<std::string, std::string> candidates;
    if (!include_extensions) {
        return candidates;
    }
    for (const auto& [pfx, uri] : feed.namespaces) {
        record_ns_candidate(pfx, uri, fixed_root_ns, candidates);
    }
    for (const auto& a : feed.attributes) {
        record_ns_candidate(a.prefix, a.namespace_uri, fixed_root_ns, candidates);
    }
    for (const auto& ext : feed.extensions) {
        collect_ext_ns_candidates(ext, fixed_root_ns, candidates);
    }
    for (const auto& item : feed.items) {
        for (const auto& a : item.attributes) {
            record_ns_candidate(a.prefix, a.namespace_uri, fixed_root_ns, candidates);
        }
        for (const auto& ext : item.extensions) {
            collect_ext_ns_candidates(ext, fixed_root_ns, candidates);
        }
    }
    std::flat_map<std::string, std::string> result;
    for (const auto& [pfx, uri] : candidates) {
        if (!uri.empty()) {
            result.insert_or_assign(pfx, uri);
        }
    }
    return result;
}

void append_element_custom_attributes(std::string& out,
                                      std::span<const ExtensionAttribute> attrs,
                                      const std::flat_map<std::string, std::string>& active_ns) {
    std::flat_map<std::string, std::string> local_ns;
    for (const auto& a : attrs) {
        if (!a.prefix.empty() && a.prefix != "xml" && a.prefix != "xmlns" &&
            !a.namespace_uri.empty()) {
            const auto in_active = active_ns.find(a.prefix);
            const auto in_local = local_ns.find(a.prefix);
            const bool active_matches =
                in_active != active_ns.end() && in_active->second == a.namespace_uri;
            const bool local_matches =
                in_local != local_ns.end() && in_local->second == a.namespace_uri;
            if (!active_matches && !local_matches && in_local == local_ns.end()) {
                emit_attr_pair(out, std::format("xmlns:{}", a.prefix), a.namespace_uri);
                local_ns.insert_or_assign(a.prefix, a.namespace_uri);
            }
        }
        const std::string qname =
            !a.raw_name.empty()
                ? a.raw_name
                : (a.prefix.empty() ? a.name : std::format("{}:{}", a.prefix, a.name));
        if (!qname.empty()) {
            emit_attr_pair(out, qname, a.value);
        }
    }
}

void append_extension_opening_attrs(std::string& out,
                                    const ExtensionNode& node,
                                    const std::flat_map<std::string, std::string>& active_ns,
                                    std::flat_map<std::string, std::string>& child_ns_out) {
    child_ns_out = active_ns;
    std::flat_map<std::string, std::string> emitted_xmlns;

    for (const auto& [k, v] : node.attributes) {
        if (k == "xmlns") {
            emitted_xmlns.insert_or_assign("", v);
        } else if (k.starts_with("xmlns:") && k.size() > 6U) {
            const std::string pfx = k.substr(6U);
            emitted_xmlns.insert_or_assign(pfx, v);
            child_ns_out.insert_or_assign(pfx, v);
        }
    }

    auto maybe_emit_xmlns = [&](std::string_view pfx, std::string_view uri) {
        if (uri.empty() || pfx == "xml" || pfx == "xmlns") {
            return;
        }
        const std::string pfx_key{pfx};
        if (emitted_xmlns.contains(pfx_key)) {
            return;
        }
        if (!pfx_key.empty()) {
            if (const auto it = child_ns_out.find(pfx_key);
                it != child_ns_out.end() && it->second == uri) {
                return;
            }
            emit_attr_pair(out, std::format("xmlns:{}", pfx_key), uri);
            emitted_xmlns.insert_or_assign(pfx_key, std::string{uri});
            child_ns_out.insert_or_assign(pfx_key, std::string{uri});
        } else {
            emit_attr_pair(out, "xmlns", uri);
            emitted_xmlns.insert_or_assign("", std::string{uri});
        }
    };

    if (!node.namespace_uri.empty()) {
        maybe_emit_xmlns(node.prefix, node.namespace_uri);
    }

    if (node.ns_attributes.empty()) {
        for (const auto& [k, v] : node.attributes) {
            emit_attr_pair(out, k, v);
        }
        return;
    }

    std::flat_map<std::string, unsigned char> seen_raw_keys;
    for (const auto& a : node.ns_attributes) {
        if (!a.prefix.empty()) {
            maybe_emit_xmlns(a.prefix, a.namespace_uri);
        }
        const std::string qname =
            !a.raw_name.empty()
                ? a.raw_name
                : (a.prefix.empty() ? a.name : std::format("{}:{}", a.prefix, a.name));
        if (!qname.empty()) {
            emit_attr_pair(out, qname, a.value);
            seen_raw_keys.insert_or_assign(qname, static_cast<unsigned char>(1));
        }
    }
    for (const auto& [k, v] : node.attributes) {
        if (!seen_raw_keys.contains(k)) {
            emit_attr_pair(out, k, v);
        }
    }
}

bool apply_feed_extension(const xml::XmlElement& child,
                          FeedMetadata& meta,
                          const ParseOptions& options,
                          const DiagnosticSink& diag) {
    if (child.namespace_uri == xml::ns::kDc) {
        if (child.local_name == "creator") {
            const auto t = child.trimmed_text();
            if (!t.empty()) {
                meta.authors.push_back(parse_rss_person(t));
            }
            return true;
        }
        if (child.local_name == "rights") {
            const auto t = child.trimmed_text();
            if (!t.empty() && !meta.rights) {
                meta.rights = t;
            }
            return true;
        }
        if (child.local_name == "language") {
            const auto t = child.trimmed_text();
            if (!t.empty() && !meta.language) {
                meta.language = t;
            }
            return true;
        }
        if (child.local_name == "date") {
            if (!meta.updated) {
                if (auto ts = parse_feed_timestamp(child.trimmed_text()); ts) {
                    meta.updated = *ts;
                } else {
                    diag.warn(std::format("Invalid dc:date '{}'", child.trimmed_text()),
                              child.location);
                }
            }
            return true;
        }
        if (child.local_name == "subject") {
            const auto t = child.trimmed_text();
            if (!t.empty()) {
                meta.categories.push_back(Category{.term = t, .scheme = std::nullopt, .label = std::nullopt});
            }
            return true;
        }
        return false;
    }

    if (child.namespace_uri == xml::ns::kAtom1 || child.namespace_uri == xml::ns::kAtom03) {
        if (child.local_name == "link") {
            Link l = parse_atom_link(child, options);
            if (!l.href.empty()) {
                if (iequals_ascii(l.rel, "self") && !meta.self_link) {
                    meta.self_link = l.href;
                } else if (iequals_ascii(l.rel, "alternate") && !meta.link) {
                    meta.link = l.href;
                }
                meta.links.push_back(std::move(l));
            }
            return true;
        }
        if (child.local_name == "author") {
            Person p = parse_atom_person(child, options);
            if (!p.name.empty() || p.email || p.uri) {
                meta.authors.push_back(std::move(p));
            }
            return true;
        }
        if (child.local_name == "updated") {
            if (auto ts = parse_feed_timestamp(child.trimmed_text()); ts) {
                meta.updated = *ts;
            }
            return true;
        }
        return false;
    }

    if (child.namespace_uri == xml::ns::kItunes) {
        if (child.local_name == "author") {
            const auto t = child.trimmed_text();
            if (!t.empty()) {
                meta.authors.push_back(parse_rss_person(t));
            }
            return true;
        }
        if (child.local_name == "summary" || child.local_name == "subtitle") {
            const auto t = child.trimmed_text();
            if (!t.empty() && !meta.subtitle) {
                meta.subtitle = Text{t, TextType::Plain};
            }
            return true;
        }
        if (child.local_name == "image") {
            if (const auto href = child.attr("href"); href && !trim_ascii(*href).empty()) {
                if (!meta.image) {
                    meta.image = Image{.url = resolve_href(*href, child.base_url, options),
                                       .title = std::nullopt,
                                       .link = std::nullopt,
                                       .width = std::nullopt,
                                       .height = std::nullopt};
                }
            }
            return true;
        }
        if (child.local_name == "category") {
            parse_itunes_category(child, meta.categories);
            return true;
        }
        return false;
    }

    return false;
}

bool apply_item_extension(const xml::XmlElement& child,
                          Item& item,
                          const ParseOptions& options,
                          const DiagnosticSink& diag) {
    if (child.namespace_uri == xml::ns::kContent) {
        if (child.local_name == "encoded") {
            const auto body = child.text();
            if (!trim_ascii(body).empty()) {
                item.content = Text{body, TextType::Html};
            }
            return true;
        }
        return false;
    }

    if (child.namespace_uri == xml::ns::kDc) {
        if (child.local_name == "creator") {
            const auto t = child.trimmed_text();
            if (!t.empty()) {
                item.authors.push_back(parse_rss_person(t));
            }
            return true;
        }
        if (child.local_name == "date") {
            if (!item.published) {
                if (auto ts = parse_feed_timestamp(child.trimmed_text()); ts) {
                    item.published = *ts;
                } else {
                    diag.warn(std::format("Invalid dc:date '{}'", child.trimmed_text()),
                              child.location);
                }
            }
            return true;
        }
        if (child.local_name == "subject") {
            const auto t = child.trimmed_text();
            if (!t.empty()) {
                item.categories.push_back(Category{.term = t, .scheme = std::nullopt, .label = std::nullopt});
            }
            return true;
        }
        if (child.local_name == "rights") {
            const auto t = child.trimmed_text();
            if (!t.empty() && !item.rights) {
                item.rights = t;
            }
            return true;
        }
        return false;
    }

    if (child.namespace_uri == xml::ns::kAtom1 || child.namespace_uri == xml::ns::kAtom03) {
        if (child.local_name == "link") {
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
            return true;
        }
        if (child.local_name == "author") {
            Person p = parse_atom_person(child, options);
            if (!p.name.empty() || p.email || p.uri) {
                item.authors.push_back(std::move(p));
            }
            return true;
        }
        if (child.local_name == "updated") {
            if (auto ts = parse_feed_timestamp(child.trimmed_text()); ts) {
                item.updated = *ts;
            } else {
                diag.warn(std::format("Invalid atom:updated '{}'", child.trimmed_text()),
                          child.location);
            }
            return true;
        }
        if (child.local_name == "published") {
            if (!item.published) {
                if (auto ts = parse_feed_timestamp(child.trimmed_text()); ts) {
                    item.published = *ts;
                } else {
                    diag.warn(std::format("Invalid atom:published '{}'", child.trimmed_text()),
                              child.location);
                }
            }
            return true;
        }
        if (child.local_name == "summary") {
            const auto t = child.text();
            if (!trim_ascii(t).empty() && !item.summary) {
                item.summary = Text{t, TextType::Plain};
            }
            return true;
        }
        return false;
    }

    if (is_media_ns(child.namespace_uri)) {
        if (child.local_name == "content") {
            if (auto m = parse_media_content_elem(child, options); m) {
                item.media.push_back(std::move(*m));
            }
            return true;
        }
        if (child.local_name == "thumbnail") {
            if (auto th = parse_media_thumbnail(child, options); th) {
                if (!item.media.empty()) {
                    item.media.back().thumbnails.push_back(std::move(*th));
                } else {
                    MediaContent mc{};
                    mc.url = th->url;
                    mc.medium = "image";
                    mc.width = th->width;
                    mc.height = th->height;
                    mc.thumbnails.push_back(std::move(*th));
                    item.media.push_back(std::move(mc));
                }
            }
            return true;
        }
        if (child.local_name == "group") {
            std::optional<std::string> group_title;
            std::optional<std::string> group_desc;
            std::vector<MediaThumbnail> group_thumbs;
            std::vector<MediaContent> group_contents;

            for (const auto& sub : child.children) {
                if (!is_media_ns(sub.namespace_uri)) {
                    continue;
                }
                if (sub.local_name == "content") {
                    if (auto m = parse_media_content_elem(sub, options); m) {
                        group_contents.push_back(std::move(*m));
                    }
                } else if (sub.local_name == "title") {
                    const auto t = sub.trimmed_text();
                    if (!t.empty()) {
                        group_title = t;
                    }
                } else if (sub.local_name == "description") {
                    const auto d = sub.trimmed_text();
                    if (!d.empty()) {
                        group_desc = d;
                    }
                } else if (sub.local_name == "thumbnail") {
                    if (auto th = parse_media_thumbnail(sub, options); th) {
                        group_thumbs.push_back(std::move(*th));
                    }
                }
            }

            if (group_contents.empty() && !group_thumbs.empty()) {
                MediaContent mc{};
                mc.url = group_thumbs.front().url;
                mc.medium = "image";
                mc.width = group_thumbs.front().width;
                mc.height = group_thumbs.front().height;
                mc.title = group_title;
                mc.description = group_desc;
                mc.thumbnails = std::move(group_thumbs);
                item.media.push_back(std::move(mc));
            } else {
                for (auto& mc : group_contents) {
                    if (!mc.title && group_title) {
                        mc.title = group_title;
                    }
                    if (!mc.description && group_desc) {
                        mc.description = group_desc;
                    }
                    if (mc.thumbnails.empty() && !group_thumbs.empty()) {
                        mc.thumbnails = group_thumbs;
                    }
                    item.media.push_back(std::move(mc));
                }
            }
            return true;
        }
        if (child.local_name == "description") {
            const auto d = child.trimmed_text();
            if (!d.empty() && !item.summary) {
                item.summary = Text{d, TextType::Plain};
            }
            return true;
        }
        return false;
    }

    if (child.namespace_uri == xml::ns::kItunes) {
        if (child.local_name == "author") {
            const auto t = child.trimmed_text();
            if (!t.empty()) {
                item.authors.push_back(parse_rss_person(t));
            }
            return true;
        }
        if (child.local_name == "summary" || child.local_name == "subtitle") {
            const auto t = child.trimmed_text();
            if (!t.empty() && !item.summary) {
                item.summary = Text{t, TextType::Plain};
            }
            return true;
        }
        if (child.local_name == "duration") {
            if (const auto dur = parse_duration(child.trimmed_text()); dur) {
                if (!item.media.empty() && !item.media.back().duration) {
                    item.media.back().duration = *dur;
                } else if (!item.enclosures.empty()) {
                    MediaContent mc{};
                    mc.url = item.enclosures.front().url;
                    mc.mime_type = item.enclosures.front().mime_type;
                    mc.file_size = item.enclosures.front().length;
                    mc.duration = *dur;
                    item.media.push_back(std::move(mc));
                }
            }
            return true;
        }
        if (child.local_name == "image") {
            if (const auto href = child.attr("href"); href && !trim_ascii(*href).empty()) {
                const auto resolved = resolve_href(*href, child.base_url, options);
                MediaThumbnail th{.url = resolved, .width = std::nullopt, .height = std::nullopt};
                if (!item.media.empty()) {
                    item.media.back().thumbnails.push_back(std::move(th));
                } else {
                    MediaContent mc{};
                    mc.url = resolved;
                    mc.medium = "image";
                    mc.thumbnails.push_back(std::move(th));
                    item.media.push_back(std::move(mc));
                }
            }
            return true;
        }
        return false;
    }

    return false;
}

} // namespace librss::detail::format
