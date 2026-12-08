#include <librss/discovery.hpp>

#include "diagnostic_sink.hpp"
#include "text_utils.hpp"
#include "url.hpp"
#include "xml/entities.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace librss {
namespace {

struct HtmlAttr {
    std::string name;
    std::string value;
};

[[nodiscard]] bool is_html_tag_char(char c) noexcept {
    return detail::is_ascii_alnum(c) || c == '-' || c == '_' || c == ':';
}

[[nodiscard]] std::string decode_html_attr(std::string_view raw) {
    detail::DiagnosticSink silent;
    auto decoded = detail::xml::decode_entities(
        raw, ParseMode::Lenient, SourceLocation{}, 64U * 1024U, silent);
    return decoded ? std::move(*decoded) : std::string{raw};
}

[[nodiscard]] bool rel_contains_alternate(std::string_view rel) noexcept {
    std::size_t i = 0;
    while (i < rel.size()) {
        while (i < rel.size() && detail::is_ascii_space(rel[i])) {
            ++i;
        }
        const std::size_t start = i;
        while (i < rel.size() && !detail::is_ascii_space(rel[i])) {
            ++i;
        }
        if (detail::iequals_ascii(rel.substr(start, i - start), "alternate")) {
            return true;
        }
    }
    return false;
}

struct MimeMatch {
    bool is_feed = false;
    FeedFormat format = FeedFormat::Unknown;
    int priority = 0;
    std::string normalized_mime;
};

[[nodiscard]] MimeMatch classify_feed_mime(std::string_view raw_type) {
    // Strip optional parameters like "; charset=utf-8"
    if (const auto semi = raw_type.find(';'); semi != std::string_view::npos) {
        raw_type = raw_type.substr(0, semi);
    }
    const std::string mime = detail::to_lower_ascii(detail::trim_ascii(raw_type));
    if (mime == "application/rss+xml" || mime == "text/rss+xml" ||
        mime == "application/x-rss+xml") {
        return {true, FeedFormat::Rss2, 3, mime};
    }
    if (mime == "application/atom+xml" || mime == "application/x-atom+xml") {
        return {true, FeedFormat::Atom1, 3, mime};
    }
    if (mime == "application/rdf+xml") {
        return {true, FeedFormat::Rss1, 2, mime};
    }
    if (mime == "application/xml" || mime == "text/xml") {
        return {true, FeedFormat::Unknown, 1, mime};
    }
    return {};
}

[[nodiscard]] std::size_t skip_raw_text_element(std::string_view html,
                                                std::size_t pos,
                                                std::string_view end_tag_lower) noexcept {
    while (pos < html.size()) {
        const auto lt = html.find('<', pos);
        if (lt == std::string_view::npos) {
            return html.size();
        }
        if (lt + 2U < html.size() && html[lt + 1U] == '/') {
            const std::size_t name_start = lt + 2U;
            if (name_start + end_tag_lower.size() <= html.size() &&
                detail::iequals_ascii(html.substr(name_start, end_tag_lower.size()),
                                      end_tag_lower)) {
                const auto gt = html.find('>', name_start + end_tag_lower.size());
                return (gt == std::string_view::npos) ? html.size() : (gt + 1U);
            }
        }
        pos = lt + 1U;
    }
    return html.size();
}

} // namespace

std::expected<std::vector<DiscoveredFeed>, Error> discover_feeds(std::string_view html,
                                                                 std::string_view page_url) {
    if (html.empty()) {
        return std::vector<DiscoveredFeed>{};
    }

    std::string effective_base = std::string{detail::trim_ascii(page_url)};
    bool base_seen = false;

    struct Candidate {
        DiscoveredFeed feed;
        int priority = 0;
        std::size_t order = 0;
    };
    std::vector<Candidate> candidates;
    std::unordered_set<std::string> seen_urls;

    std::size_t pos = 0;
    while (pos < html.size()) {
        const auto lt = html.find('<', pos);
        if (lt == std::string_view::npos) {
            break;
        }
        pos = lt + 1U;
        if (pos >= html.size()) {
            break;
        }

        // Skip HTML comments <!-- ... -->
        if (html.substr(pos).starts_with("!--")) {
            const auto end_comment = html.find("-->", pos + 3U);
            if (end_comment == std::string_view::npos) {
                break;
            }
            pos = end_comment + 3U;
            continue;
        }

        // Skip <!DOCTYPE ...> or <?...?>
        if (html[pos] == '!' || html[pos] == '?') {
            const auto gt = html.find('>', pos);
            if (gt == std::string_view::npos) {
                break;
            }
            pos = gt + 1U;
            continue;
        }

        const bool is_end_tag = (html[pos] == '/');
        if (is_end_tag) {
            ++pos;
        }

        const std::size_t tag_start = pos;
        while (pos < html.size() && is_html_tag_char(html[pos])) {
            ++pos;
        }
        const auto tag_name = html.substr(tag_start, pos - tag_start);
        if (tag_name.empty()) {
            continue;
        }

        if (is_end_tag) {
            if (detail::iequals_ascii(tag_name, "head")) {
                break; // Feed discovery <link> tags live in <head>
            }
            const auto gt = html.find('>', pos);
            if (gt == std::string_view::npos) {
                break;
            }
            pos = gt + 1U;
            continue;
        }

        // Stop if we entered <body> directly (implicit </head>)
        if (detail::iequals_ascii(tag_name, "body")) {
            break;
        }

        const bool is_link = detail::iequals_ascii(tag_name, "link");
        const bool is_base = detail::iequals_ascii(tag_name, "base");
        const bool is_script = detail::iequals_ascii(tag_name, "script");
        const bool is_style = detail::iequals_ascii(tag_name, "style");

        // Parse tag attributes while advancing to '>'
        std::vector<HtmlAttr> attrs;
        bool tag_closed = false;
        while (pos < html.size()) {
            while (pos < html.size() && detail::is_ascii_space(html[pos])) {
                ++pos;
            }
            if (pos >= html.size()) {
                break;
            }
            if (html[pos] == '>') {
                ++pos;
                tag_closed = true;
                break;
            }
            if (html[pos] == '/' && pos + 1U < html.size() && html[pos + 1U] == '>') {
                pos += 2U;
                tag_closed = true;
                break;
            }

            const std::size_t an_start = pos;
            while (pos < html.size() && !detail::is_ascii_space(html[pos]) && html[pos] != '=' &&
                   html[pos] != '>' && html[pos] != '/') {
                ++pos;
            }
            const auto an = html.substr(an_start, pos - an_start);
            if (an.empty()) {
                ++pos;
                continue;
            }

            while (pos < html.size() && detail::is_ascii_space(html[pos])) {
                ++pos;
            }

            std::string_view av;
            if (pos < html.size() && html[pos] == '=') {
                ++pos;
                while (pos < html.size() && detail::is_ascii_space(html[pos])) {
                    ++pos;
                }
                if (pos < html.size() && (html[pos] == '"' || html[pos] == '\'')) {
                    const char q = html[pos++];
                    const std::size_t av_start = pos;
                    const auto av_end = html.find(q, pos);
                    if (av_end == std::string_view::npos) {
                        av = html.substr(av_start);
                        pos = html.size();
                    } else {
                        av = html.substr(av_start, av_end - av_start);
                        pos = av_end + 1U;
                    }
                } else {
                    const std::size_t av_start = pos;
                    while (pos < html.size() && !detail::is_ascii_space(html[pos]) &&
                           html[pos] != '>') {
                        ++pos;
                    }
                    av = html.substr(av_start, pos - av_start);
                }
            }

            if (is_link || is_base) {
                attrs.push_back(HtmlAttr{detail::to_lower_ascii(an), decode_html_attr(av)});
            }
        }

        if (!tag_closed) {
            break;
        }

        if (is_script) {
            pos = skip_raw_text_element(html, pos, "script");
            continue;
        }
        if (is_style) {
            pos = skip_raw_text_element(html, pos, "style");
            continue;
        }

        if (is_base && !base_seen) {
            for (const auto& a : attrs) {
                if (a.name == "href" && !detail::trim_ascii(a.value).empty()) {
                    effective_base = detail::resolve_relative_url(effective_base, a.value);
                    base_seen = true;
                    break;
                }
            }
            continue;
        }

        if (is_link) {
            std::string_view rel;
            std::string_view type;
            std::string_view href;
            std::optional<std::string> title;
            for (const auto& a : attrs) {
                if (a.name == "rel") {
                    rel = a.value;
                } else if (a.name == "type") {
                    type = a.value;
                } else if (a.name == "href") {
                    href = a.value;
                } else if (a.name == "title" && !detail::trim_ascii(a.value).empty()) {
                    title = std::string{detail::trim_ascii(a.value)};
                }
            }

            if (href.empty() || !rel_contains_alternate(rel)) {
                continue;
            }
            const auto mime = classify_feed_mime(type);
            if (!mime.is_feed) {
                continue;
            }

            const std::string resolved_url = detail::resolve_relative_url(effective_base, href);
            if (resolved_url.empty() || !seen_urls.insert(resolved_url).second) {
                continue;
            }

            candidates.push_back(Candidate{
                DiscoveredFeed{
                    .url = resolved_url,
                    .format_hint = mime.format,
                    .mime_type = mime.normalized_mime,
                    .title = std::move(title),
                },
                mime.priority,
                candidates.size(),
            });
        }
    }

    // Prioritize explicit RSS/Atom feeds ahead of generic text/xml while preserving document order
    std::ranges::stable_sort(candidates, [](const Candidate& a, const Candidate& b) {
        if (a.priority != b.priority) {
            return a.priority > b.priority;
        }
        return a.order < b.order;
    });

    std::vector<DiscoveredFeed> result;
    result.reserve(candidates.size());
    for (auto& c : candidates) {
        result.push_back(std::move(c.feed));
    }
    return result;
}

} // namespace librss
