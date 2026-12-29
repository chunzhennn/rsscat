#include "xml/dom.hpp"

#include "text_utils.hpp"
#include "url.hpp"
#include "xml/entities.hpp"
#include "xml/tokenizer.hpp"

#include <array>
#include <format>
#include <utility>

namespace librss::detail::xml {
namespace {

struct NsFrame {
    std::optional<std::string> default_ns;
    std::vector<std::pair<std::string, std::string>> prefixes;
    std::string base_url;
};

class NamespaceStack {
public:
    explicit NamespaceStack(std::string root_base_url) {
        NsFrame root{};
        root.prefixes.emplace_back("xml", std::string{ns::kXml});
        root.base_url = std::move(root_base_url);
        frames_.push_back(std::move(root));
    }

    [[nodiscard]] std::string_view current_default_ns() const noexcept {
        for (auto it = frames_.rbegin(); it != frames_.rend(); ++it) {
            if (it->default_ns) {
                return *it->default_ns;
            }
        }
        return {};
    }

    [[nodiscard]] std::optional<std::string_view>
    resolve_prefix(std::string_view prefix) const noexcept {
        for (auto it = frames_.rbegin(); it != frames_.rend(); ++it) {
            for (const auto& [p, uri] : it->prefixes) {
                if (p == prefix) {
                    return std::string_view{uri};
                }
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::string_view current_base_url() const noexcept {
        return frames_.back().base_url;
    }

    [[nodiscard]] std::expected<XmlElement, Error>
    begin_element(const Token& tok,
                  const ParseOptions& options,
                  const DiagnosticSink& diag) {
        NsFrame frame{};
        frame.base_url = frames_.back().base_url;

        // First pass: collect xmlns declarations and xml:base
        std::optional<std::string_view> xml_base_attr;
        std::vector<std::pair<std::string, std::string>> declared_ns;
        for (const auto& raw_attr : tok.attributes) {
            if (raw_attr.name == "xmlns") {
                frame.default_ns = raw_attr.value;
            } else if (raw_attr.name.starts_with("xmlns:")) {
                const auto prefix = raw_attr.name.substr(6U);
                if (!prefix.empty()) {
                    frame.prefixes.emplace_back(std::string{prefix}, raw_attr.value);
                    declared_ns.emplace_back(std::string{prefix}, raw_attr.value);
                }
            } else if (raw_attr.name == "xml:base") {
                xml_base_attr = raw_attr.value;
            }
        }

        if (xml_base_attr && !xml_base_attr->empty()) {
            if (options.resolve_relative_urls && !frame.base_url.empty()) {
                frame.base_url = resolve_relative_url(frame.base_url, *xml_base_attr);
            } else {
                frame.base_url = std::string{*xml_base_attr};
            }
        }

        frames_.push_back(std::move(frame));

        XmlElement elem{};
        elem.raw_name = std::string{tok.name};
        elem.base_url = frames_.back().base_url;
        elem.location = tok.location;
        elem.declared_namespaces = std::move(declared_ns);

        if (auto res = split_and_resolve_name(tok.name,
                                              true,
                                              tok.location,
                                              options.mode,
                                              diag,
                                              elem.prefix,
                                              elem.local_name,
                                              elem.namespace_uri);
            !res) {
            frames_.pop_back();
            return std::unexpected(res.error());
        }

        // Second pass: resolve non-xmlns attributes
        elem.attributes.reserve(tok.attributes.size());
        for (const auto& raw_attr : tok.attributes) {
            if (raw_attr.name == "xmlns" || raw_attr.name.starts_with("xmlns:")) {
                continue;
            }
            XmlAttribute attr{};
            attr.raw_name = std::string{raw_attr.name};
            attr.value = raw_attr.value;
            if (auto res = split_and_resolve_name(raw_attr.name,
                                                  false,
                                                  raw_attr.location,
                                                  options.mode,
                                                  diag,
                                                  attr.prefix,
                                                  attr.local_name,
                                                  attr.namespace_uri);
                !res) {
                frames_.pop_back();
                return std::unexpected(res.error());
            }
            elem.attributes.push_back(std::move(attr));
        }

        return elem;
    }

    void end_element() noexcept {
        if (frames_.size() > 1U) {
            frames_.pop_back();
        }
    }

private:
    [[nodiscard]] static std::optional<std::string_view>
    well_known_prefix_uri(std::string_view prefix) noexcept {
        constexpr std::array<std::pair<std::string_view, std::string_view>, 8> kKnown = {{
            {"dc", ns::kDc},
            {"content", ns::kContent},
            {"media", ns::kMediaHttp},
            {"atom", ns::kAtom1},
            {"itunes", ns::kItunes},
            {"rdf", ns::kRdf},
            {"rss", ns::kRss1},
            {"xhtml", ns::kXhtml},
        }};
        for (const auto& [p, uri] : kKnown) {
            if (iequals_ascii(prefix, p)) {
                return uri;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::expected<void, Error>
    split_and_resolve_name(std::string_view qname,
                           bool is_element,
                           SourceLocation loc,
                           ParseMode mode,
                           const DiagnosticSink& diag,
                           std::string& out_prefix,
                           std::string& out_local,
                           std::string& out_ns) const {
        const auto colon = qname.find(':');
        if (colon == std::string_view::npos) {
            out_prefix.clear();
            out_local = std::string{qname};
            out_ns = is_element ? std::string{current_default_ns()} : std::string{};
            return {};
        }

        const auto prefix = qname.substr(0, colon);
        const auto local = qname.substr(colon + 1U);
        if (prefix.empty() || local.empty() || local.contains(':')) {
            if (mode == ParseMode::Strict) {
                return std::unexpected(
                    Error{ErrorCode::MalformedXml,
                          std::format("Invalid qualified XML name '{}'", qname),
                          loc});
            }
            out_prefix.clear();
            out_local = std::string{qname};
            out_ns.clear();
            return {};
        }

        out_prefix = std::string{prefix};
        out_local = std::string{local};
        if (const auto resolved = resolve_prefix(prefix); resolved) {
            out_ns = std::string{*resolved};
            return {};
        }

        if (mode == ParseMode::Lenient) {
            if (const auto fallback = well_known_prefix_uri(prefix); fallback) {
                diag.warn(std::format("Resolved undeclared namespace prefix '{}:'", prefix), loc);
                out_ns = std::string{*fallback};
                return {};
            }
            diag.warn(std::format("Undeclared namespace prefix '{}:' on '{}'", prefix, qname), loc);
            out_ns.clear();
            return {};
        }

        return std::unexpected(
            Error{ErrorCode::MalformedXml,
                  std::format("Undeclared namespace prefix '{}' in '{}'", prefix, qname),
                  loc});
    }

    std::vector<NsFrame> frames_;
};

[[nodiscard]] std::expected<void, Error> append_text(XmlElement& elem,
                                                     std::string text,
                                                     std::size_t max_text_bytes,
                                                     SourceLocation loc) {
    if (text.empty()) {
        return {};
    }
    if (elem.total_text_bytes + text.size() > max_text_bytes) {
        return std::unexpected(
            Error{ErrorCode::LimitExceeded, "Element text exceeds max_text_bytes", loc});
    }
    elem.total_text_bytes += text.size();
    const std::size_t idx = elem.text_chunks.size();
    elem.text_chunks.push_back(std::move(text));
    elem.order.push_back(XmlOrderEntry{false, idx});
    return {};
}

void attach_child(XmlElement& parent, XmlElement&& child) {
    const std::size_t idx = parent.children.size();
    parent.children.push_back(std::move(child));
    parent.order.push_back(XmlOrderEntry{true, idx});
}

void serialize_element_impl(const XmlElement& elem, std::string& out) {
    out.push_back('<');
    out.append(elem.raw_name);
    for (const auto& attr : elem.attributes) {
        out.push_back(' ');
        out.append(attr.raw_name);
        out.append("=\"");
        out.append(escape_xml_attr(attr.value));
        out.push_back('"');
    }
    if (elem.order.empty()) {
        out.append("/>");
        return;
    }
    out.push_back('>');
    for (const auto& entry : elem.order) {
        if (entry.is_element) {
            serialize_element_impl(elem.children[entry.index], out);
        } else {
            out.append(escape_xml_text(elem.text_chunks[entry.index]));
        }
    }
    out.append("</");
    out.append(elem.raw_name);
    out.push_back('>');
}

// Read tokens until the matching end tag closes the subtree starting with `root_elem` (already begun
// on `ns_stack`, unless `self_closing`).
[[nodiscard]] std::expected<XmlElement, Error>
read_subtree(Tokenizer& tokenizer,
             NamespaceStack& ns_stack,
             XmlElement root_elem,
             bool self_closing,
             std::size_t base_depth,
             const ParseOptions& options,
             const DiagnosticSink& diag) {
    if (self_closing) {
        ns_stack.end_element();
        return root_elem;
    }

    std::vector<XmlElement> stack;
    stack.push_back(std::move(root_elem));

    while (!stack.empty()) {
        auto tok_res = tokenizer.next();
        if (!tok_res) {
            return std::unexpected(tok_res.error());
        }
        auto& tok = *tok_res;

        switch (tok.kind) {
        case TokenKind::ProcessingInstruction:
            break;

        case TokenKind::Text: {
            auto decoded = decode_entities(
                tok.raw_text, options.mode, tok.location, options.limits.max_text_bytes, diag);
            if (!decoded) {
                return std::unexpected(decoded.error());
            }
            if (auto res = append_text(
                    stack.back(), std::move(*decoded), options.limits.max_text_bytes, tok.location);
                !res) {
                return std::unexpected(res.error());
            }
            break;
        }

        case TokenKind::CData: {
            if (auto res = append_text(stack.back(),
                                       std::string{tok.raw_text},
                                       options.limits.max_text_bytes,
                                       tok.location);
                !res) {
                return std::unexpected(res.error());
            }
            break;
        }

        case TokenKind::StartTag: {
            if (base_depth + stack.size() >= options.limits.max_nesting_depth) {
                return std::unexpected(Error{
                    ErrorCode::NestingTooDeep,
                    std::format("XML nesting depth exceeds limit ({})",
                                options.limits.max_nesting_depth),
                    tok.location});
            }
            auto elem_res = ns_stack.begin_element(tok, options, diag);
            if (!elem_res) {
                return std::unexpected(elem_res.error());
            }
            if (tok.self_closing) {
                ns_stack.end_element();
                attach_child(stack.back(), std::move(*elem_res));
            } else {
                stack.push_back(std::move(*elem_res));
            }
            break;
        }

        case TokenKind::EndTag: {
            if (stack.back().raw_name == tok.name) {
                XmlElement completed = std::move(stack.back());
                stack.pop_back();
                ns_stack.end_element();
                if (stack.empty()) {
                    return completed;
                }
                attach_child(stack.back(), std::move(completed));
            } else if (options.mode == ParseMode::Lenient) {
                // Check if closing tag matches an open ancestor inside this subtree
                std::optional<std::size_t> match_idx;
                for (std::size_t idx = stack.size(); idx-- > 0;) {
                    if (stack[idx].raw_name == tok.name) {
                        match_idx = idx;
                        break;
                    }
                }
                if (match_idx) {
                    diag.warn(std::format("Auto-closed unclosed tag '<{}>' before '</{}>'",
                                          stack.back().raw_name,
                                          tok.name),
                              tok.location);
                    while (stack.size() - 1U > *match_idx) {
                        XmlElement unclosed = std::move(stack.back());
                        stack.pop_back();
                        ns_stack.end_element();
                        attach_child(stack.back(), std::move(unclosed));
                    }
                    XmlElement completed = std::move(stack.back());
                    stack.pop_back();
                    ns_stack.end_element();
                    if (stack.empty()) {
                        return completed;
                    }
                    attach_child(stack.back(), std::move(completed));
                } else {
                    diag.warn(std::format("Ignored stray closing tag '</{}>'", tok.name),
                              tok.location);
                }
            } else {
                return std::unexpected(Error{
                    ErrorCode::MalformedXml,
                    std::format("Mismatched closing tag '</{}>', expected '</{}>'",
                                tok.name,
                                stack.back().raw_name),
                    tok.location});
            }
            break;
        }

        case TokenKind::EndOfInput: {
            if (options.mode == ParseMode::Strict) {
                return std::unexpected(Error{
                    ErrorCode::MalformedXml,
                    std::format("Unexpected end of input; unclosed tag '<{}>'",
                                stack.back().raw_name),
                    tok.location});
            }
            diag.warn(std::format("Auto-closed {} unclosed tag(s) at end of input", stack.size()),
                      tok.location);
            while (stack.size() > 1U) {
                XmlElement unclosed = std::move(stack.back());
                stack.pop_back();
                ns_stack.end_element();
                attach_child(stack.back(), std::move(unclosed));
            }
            XmlElement root = std::move(stack.back());
            stack.pop_back();
            ns_stack.end_element();
            return root;
        }
        }
    }

    return std::unexpected(Error{ErrorCode::MalformedXml, "Unexpected XML parser state", {}});
}

} // namespace

std::string XmlElement::text() const {
    if (text_chunks.empty()) {
        return {};
    }
    if (text_chunks.size() == 1U) {
        return text_chunks.front();
    }
    std::string out;
    out.reserve(total_text_bytes);
    for (const auto& chunk : text_chunks) {
        out.append(chunk);
    }
    return out;
}

std::string XmlElement::trimmed_text() const {
    const auto full = text();
    return std::string{trim_ascii(full)};
}

std::optional<std::string_view> XmlElement::attr(std::string_view name) const noexcept {
    for (const auto& a : attributes) {
        if (a.prefix.empty() && a.local_name == name) {
            return std::string_view{a.value};
        }
    }
    for (const auto& a : attributes) {
        if (a.raw_name == name) {
            return std::string_view{a.value};
        }
    }
    return std::nullopt;
}

std::optional<std::string_view>
XmlElement::attr_ns(std::string_view uri, std::string_view name) const noexcept {
    for (const auto& a : attributes) {
        if (a.namespace_uri == uri && a.local_name == name) {
            return std::string_view{a.value};
        }
    }
    return std::nullopt;
}

const XmlElement* XmlElement::first_child(std::string_view name) const noexcept {
    for (const auto& child : children) {
        if (child.local_name == name) {
            return &child;
        }
    }
    return nullptr;
}

const XmlElement* XmlElement::first_child_ns(std::string_view uri,
                                             std::string_view name) const noexcept {
    for (const auto& child : children) {
        if (child.namespace_uri == uri && child.local_name == name) {
            return &child;
        }
    }
    return nullptr;
}

std::string XmlElement::serialize_inner_xml() const {
    std::string out;
    out.reserve(total_text_bytes + children.size() * 16U);
    for (const auto& entry : order) {
        if (entry.is_element) {
            serialize_element_impl(children[entry.index], out);
        } else {
            out.append(escape_xml_text(text_chunks[entry.index]));
        }
    }
    return out;
}

std::string XmlElement::serialize_outer_xml() const {
    std::string out;
    out.reserve(total_text_bytes + children.size() * 16U + 32U);
    serialize_element_impl(*this, out);
    return out;
}

std::expected<XmlElement, Error> parse_document(std::string_view utf8_xml,
                                                const ParseOptions& options,
                                                const DiagnosticSink& diag) {
    Tokenizer tokenizer(utf8_xml, options, diag);
    NamespaceStack ns_stack(options.base_url);

    // Find root start tag
    while (true) {
        auto tok_res = tokenizer.next();
        if (!tok_res) {
            return std::unexpected(tok_res.error());
        }
        auto& tok = *tok_res;

        if (tok.kind == TokenKind::ProcessingInstruction) {
            continue;
        }
        if (tok.kind == TokenKind::Text) {
            if (trim_ascii(tok.raw_text).empty()) {
                continue;
            }
            return std::unexpected(
                Error{ErrorCode::MalformedXml, "Unexpected text before XML root element", tok.location});
        }
        if (tok.kind == TokenKind::StartTag) {
            if (options.limits.max_nesting_depth == 0U) {
                return std::unexpected(
                    Error{ErrorCode::NestingTooDeep, "XML nesting depth limit is 0", tok.location});
            }
            auto root_elem = ns_stack.begin_element(tok, options, diag);
            if (!root_elem) {
                return std::unexpected(root_elem.error());
            }
            auto doc_res = read_subtree(
                tokenizer, ns_stack, std::move(*root_elem), tok.self_closing, 0U, options, diag);
            if (!doc_res) {
                return std::unexpected(doc_res.error());
            }

            // In Strict mode, ensure no trailing non-whitespace tokens after root
            if (options.mode == ParseMode::Strict) {
                while (true) {
                    auto trail = tokenizer.next();
                    if (!trail) {
                        return std::unexpected(trail.error());
                    }
                    if (trail->kind == TokenKind::EndOfInput) {
                        break;
                    }
                    if (trail->kind == TokenKind::ProcessingInstruction) {
                        continue;
                    }
                    if (trail->kind == TokenKind::Text && trim_ascii(trail->raw_text).empty()) {
                        continue;
                    }
                    return std::unexpected(Error{
                        ErrorCode::MalformedXml,
                        "Unexpected content after root XML element",
                        trail->location});
                }
            }
            return doc_res;
        }
        if (tok.kind == TokenKind::EndOfInput) {
            return std::unexpected(
                Error{ErrorCode::EmptyInput, "No root XML element found in input", tok.location});
        }
        return std::unexpected(
            Error{ErrorCode::MalformedXml, "Unexpected token before root XML element", tok.location});
    }
}

std::expected<void, Error>
stream_feed_elements(std::string_view utf8_xml,
                     const ParseOptions& options,
                     const DiagnosticSink& diag,
                     std::function_ref<std::expected<bool, Error>(const StreamRootInfo&)> on_root,
                     std::function_ref<std::expected<bool, Error>(XmlElement&&)> on_child,
                     std::function_ref<void(const StreamRootInfo&)> on_channel) {
    Tokenizer tokenizer(utf8_xml, options, diag);
    NamespaceStack ns_stack(options.base_url);

    // 1. Locate root start tag
    Token root_tok{};
    while (true) {
        auto tok_res = tokenizer.next();
        if (!tok_res) {
            return std::unexpected(tok_res.error());
        }
        if (tok_res->kind == TokenKind::ProcessingInstruction) {
            continue;
        }
        if (tok_res->kind == TokenKind::Text && trim_ascii(tok_res->raw_text).empty()) {
            continue;
        }
        if (tok_res->kind == TokenKind::StartTag) {
            root_tok = std::move(*tok_res);
            break;
        }
        if (tok_res->kind == TokenKind::EndOfInput) {
            return std::unexpected(
                Error{ErrorCode::EmptyInput, "No root XML element found in input", tok_res->location});
        }
        return std::unexpected(Error{
            ErrorCode::MalformedXml, "Unexpected token before root XML element", tok_res->location});
    }

    if (options.limits.max_nesting_depth == 0U) {
        return std::unexpected(
            Error{ErrorCode::NestingTooDeep, "XML nesting depth limit is 0", root_tok.location});
    }

    auto root_elem_res = ns_stack.begin_element(root_tok, options, diag);
    if (!root_elem_res) {
        return std::unexpected(root_elem_res.error());
    }
    const StreamRootInfo root_info{
        .raw_name = root_elem_res->raw_name,
        .prefix = root_elem_res->prefix,
        .local_name = root_elem_res->local_name,
        .namespace_uri = root_elem_res->namespace_uri,
        .base_url = root_elem_res->base_url,
        .attributes = root_elem_res->attributes,
        .declared_namespaces = root_elem_res->declared_namespaces,
    };

    auto keep_going = on_root(root_info);
    if (!keep_going) {
        return std::unexpected(keep_going.error());
    }
    if (!*keep_going || root_tok.self_closing) {
        ns_stack.end_element();
        return {};
    }

    const bool is_rss_wrapper =
        iequals_ascii(root_info.local_name, "rss") && root_info.namespace_uri.empty();

    if (is_rss_wrapper) {
        // Enter <channel> and stream its direct children one by one
        bool entered_channel = false;
        std::string channel_raw_name;
        while (true) {
            auto tok_res = tokenizer.next();
            if (!tok_res) {
                return std::unexpected(tok_res.error());
            }
            auto& tok = *tok_res;
            if (tok.kind == TokenKind::ProcessingInstruction || tok.kind == TokenKind::Text ||
                tok.kind == TokenKind::CData) {
                continue;
            }
            if (tok.kind == TokenKind::EndTag) {
                if (entered_channel && tok.name == channel_raw_name) {
                    ns_stack.end_element();
                    entered_channel = false;
                    continue;
                }
                if (tok.name == root_info.raw_name) {
                    ns_stack.end_element();
                    return {};
                }
                if (options.mode == ParseMode::Strict) {
                    return std::unexpected(Error{
                        ErrorCode::MalformedXml,
                        std::format("Mismatched closing tag '</{}>'", tok.name),
                        tok.location});
                }
                continue;
            }
            if (tok.kind == TokenKind::EndOfInput) {
                if (options.mode == ParseMode::Strict) {
                    return std::unexpected(
                        Error{ErrorCode::MalformedXml, "Unexpected end of input in <rss>", tok.location});
                }
                return {};
            }
            if (tok.kind == TokenKind::StartTag) {
                if (!entered_channel) {
                    if (options.limits.max_nesting_depth < 2U) {
                        return std::unexpected(Error{
                            ErrorCode::NestingTooDeep, "XML nesting depth exceeded", tok.location});
                    }
                    auto chan_elem = ns_stack.begin_element(tok, options, diag);
                    if (!chan_elem) {
                        return std::unexpected(chan_elem.error());
                    }
                    if (iequals_ascii(chan_elem->local_name, "channel")) {
                        const StreamRootInfo chan_info{
                            .raw_name = chan_elem->raw_name,
                            .prefix = chan_elem->prefix,
                            .local_name = chan_elem->local_name,
                            .namespace_uri = chan_elem->namespace_uri,
                            .base_url = chan_elem->base_url,
                            .attributes = chan_elem->attributes,
                            .declared_namespaces = chan_elem->declared_namespaces,
                        };
                        on_channel(chan_info);
                        if (tok.self_closing) {
                            ns_stack.end_element();
                            return {};
                        }
                        channel_raw_name = chan_elem->raw_name;
                        entered_channel = true;
                    } else {
                        // Skip unknown sibling of <channel>
                        auto skip = read_subtree(
                            tokenizer, ns_stack, std::move(*chan_elem), tok.self_closing, 1U, options, diag);
                        if (!skip) {
                            return std::unexpected(skip.error());
                        }
                    }
                } else {
                    if (options.limits.max_nesting_depth < 3U) {
                        return std::unexpected(Error{
                            ErrorCode::NestingTooDeep, "XML nesting depth exceeded", tok.location});
                    }
                    auto child_elem = ns_stack.begin_element(tok, options, diag);
                    if (!child_elem) {
                        return std::unexpected(child_elem.error());
                    }
                    auto subtree = read_subtree(
                        tokenizer, ns_stack, std::move(*child_elem), tok.self_closing, 2U, options, diag);
                    if (!subtree) {
                        return std::unexpected(subtree.error());
                    }
                    auto cont = on_child(std::move(*subtree));
                    if (!cont) {
                        return std::unexpected(cont.error());
                    }
                    if (!*cont) {
                        return {};
                    }
                }
            }
        }
    }

    // Direct child streaming for Atom <feed> and RSS 1.0 <rdf:RDF>
    while (true) {
        auto tok_res = tokenizer.next();
        if (!tok_res) {
            return std::unexpected(tok_res.error());
        }
        auto& tok = *tok_res;
        if (tok.kind == TokenKind::ProcessingInstruction || tok.kind == TokenKind::Text ||
            tok.kind == TokenKind::CData) {
            continue;
        }
        if (tok.kind == TokenKind::EndTag) {
            if (tok.name == root_info.raw_name) {
                ns_stack.end_element();
                return {};
            }
            if (options.mode == ParseMode::Strict) {
                return std::unexpected(Error{
                    ErrorCode::MalformedXml,
                    std::format("Mismatched closing tag '</{}>'", tok.name),
                    tok.location});
            }
            continue;
        }
        if (tok.kind == TokenKind::EndOfInput) {
            if (options.mode == ParseMode::Strict) {
                return std::unexpected(
                    Error{ErrorCode::MalformedXml, "Unexpected end of input", tok.location});
            }
            return {};
        }
        if (tok.kind == TokenKind::StartTag) {
            if (options.limits.max_nesting_depth < 2U) {
                return std::unexpected(
                    Error{ErrorCode::NestingTooDeep, "XML nesting depth exceeded", tok.location});
            }
            auto child_elem = ns_stack.begin_element(tok, options, diag);
            if (!child_elem) {
                return std::unexpected(child_elem.error());
            }
            auto subtree = read_subtree(
                tokenizer, ns_stack, std::move(*child_elem), tok.self_closing, 1U, options, diag);
            if (!subtree) {
                return std::unexpected(subtree.error());
            }
            auto cont = on_child(std::move(*subtree));
            if (!cont) {
                return std::unexpected(cont.error());
            }
            if (!*cont) {
                return {};
            }
        }
    }
}

} // namespace librss::detail::xml
