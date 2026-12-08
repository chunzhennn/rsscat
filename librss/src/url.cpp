#include "url.hpp"

#include <librss/discovery.hpp>

#include "text_utils.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace librss {

namespace detail {
namespace {

struct ParsedUri {
    std::optional<std::string_view> scheme;
    std::optional<std::string_view> authority;
    std::string_view path;
    std::optional<std::string_view> query;
    std::optional<std::string_view> fragment;
};

[[nodiscard]] bool is_valid_scheme(std::string_view s) noexcept {
    if (s.empty() || !is_ascii_alpha(s.front())) {
        return false;
    }
    for (char c : s.substr(1)) {
        if (!is_ascii_alnum(c) && c != '+' && c != '-' && c != '.') {
            return false;
        }
    }
    return true;
}

[[nodiscard]] ParsedUri parse_uri(std::string_view uri) noexcept {
    ParsedUri result{};

    // Extract fragment (#...)
    if (const auto hash_pos = uri.find('#'); hash_pos != std::string_view::npos) {
        result.fragment = uri.substr(hash_pos + 1);
        uri = uri.substr(0, hash_pos);
    }

    // Extract query (?...)
    if (const auto q_pos = uri.find('?'); q_pos != std::string_view::npos) {
        result.query = uri.substr(q_pos + 1);
        uri = uri.substr(0, q_pos);
    }

    // Extract scheme (scheme:...) before any '/', '?', '#'
    if (const auto colon_pos = uri.find(':'); colon_pos != std::string_view::npos) {
        const auto slash_pos = uri.find('/');
        if (slash_pos == std::string_view::npos || colon_pos < slash_pos) {
            const auto candidate = uri.substr(0, colon_pos);
            if (is_valid_scheme(candidate)) {
                result.scheme = candidate;
                uri = uri.substr(colon_pos + 1);
            }
        }
    }

    // Extract authority (//...)
    if (uri.starts_with("//")) {
        uri.remove_prefix(2);
        const auto slash_pos = uri.find('/');
        if (slash_pos == std::string_view::npos) {
            result.authority = uri;
            uri = {};
        } else {
            result.authority = uri.substr(0, slash_pos);
            uri = uri.substr(slash_pos);
        }
    }

    result.path = uri;
    return result;
}

// RFC 3986 Section 5.2.4: Remove Dot Segments
[[nodiscard]] std::string remove_dot_segments(std::string_view input) {
    std::string out;
    out.reserve(input.size());

    while (!input.empty()) {
        if (input.starts_with("../")) {
            input.remove_prefix(3);
        } else if (input.starts_with("./")) {
            input.remove_prefix(2);
        } else if (input.starts_with("/./")) {
            input.remove_prefix(2); // replace "/./" with "/"
        } else if (input == "/.") {
            out.push_back('/');
            break;
        } else if (input.starts_with("/../")) {
            input.remove_prefix(3); // replace "/../" with "/"
            const auto last_slash = out.rfind('/');
            if (last_slash == std::string::npos) {
                out.clear();
            } else {
                out.erase(last_slash);
            }
        } else if (input == "/..") {
            const auto last_slash = out.rfind('/');
            if (last_slash == std::string::npos) {
                out.clear();
            } else {
                out.erase(last_slash);
            }
            out.push_back('/');
            break;
        } else if (input == "." || input == "..") {
            input = {};
        } else {
            std::size_t seg_end = std::string_view::npos;
            if (input.front() == '/') {
                seg_end = input.find('/', 1);
            } else {
                seg_end = input.find('/');
            }
            if (seg_end == std::string_view::npos) {
                out.append(input);
                input = {};
            } else {
                out.append(input.substr(0, seg_end));
                input.remove_prefix(seg_end);
            }
        }
    }

    return out;
}

[[nodiscard]] std::string merge_paths(const ParsedUri& base, std::string_view rel_path) {
    if (base.authority && base.path.empty()) {
        std::string merged = "/";
        merged.append(rel_path);
        return merged;
    }
    const auto last_slash = base.path.rfind('/');
    if (last_slash == std::string_view::npos) {
        return std::string{rel_path};
    }
    std::string merged;
    merged.reserve(last_slash + 1 + rel_path.size());
    merged.append(base.path.substr(0, last_slash + 1));
    merged.append(rel_path);
    return merged;
}

[[nodiscard]] std::string recompose_uri(std::optional<std::string_view> scheme,
                                        std::optional<std::string_view> authority,
                                        std::string_view path,
                                        std::optional<std::string_view> query,
                                        std::optional<std::string_view> fragment) {
    std::string result;
    if (scheme) {
        result.append(*scheme);
        result.push_back(':');
    }
    if (authority) {
        result.append("//");
        result.append(*authority);
    }
    result.append(path);
    if (query) {
        result.push_back('?');
        result.append(*query);
    }
    if (fragment) {
        result.push_back('#');
        result.append(*fragment);
    }
    return result;
}

[[nodiscard]] bool is_tracking_param(std::string_view key) noexcept {
    if (istarts_with_ascii(key, "utm_")) {
        return true;
    }
    constexpr std::array<std::string_view, 14> kTrackingKeys = {
        "fbclid", "gclid",   "dclid",   "msclkid", "mc_cid", "mc_eid", "yclid",
        "_hsenc", "_hsmi",   "igshid",  "si",      "spm",    "ref_src", "ref_url",
    };
    return std::ranges::any_of(
        kTrackingKeys, [key](std::string_view k) { return iequals_ascii(key, k); });
}

} // namespace

std::string resolve_relative_url(std::string_view base_url, std::string_view relative_url) {
    base_url = trim_ascii(base_url);
    relative_url = trim_ascii(relative_url);

    if (relative_url.empty()) {
        return std::string{base_url};
    }
    if (base_url.empty()) {
        return std::string{relative_url};
    }

    const ParsedUri r = parse_uri(relative_url);
    const ParsedUri b = parse_uri(base_url);

    if (!b.scheme) {
        return std::string{relative_url};
    }

    std::optional<std::string_view> t_scheme;
    std::optional<std::string_view> t_authority;
    std::string t_path;
    std::optional<std::string_view> t_query;
    const std::optional<std::string_view> t_fragment = r.fragment;

    if (r.scheme) {
        t_scheme = r.scheme;
        t_authority = r.authority;
        t_path = remove_dot_segments(r.path);
        t_query = r.query;
    } else {
        if (r.authority) {
            t_authority = r.authority;
            t_path = remove_dot_segments(r.path);
            t_query = r.query;
        } else {
            if (r.path.empty()) {
                t_path = std::string{b.path};
                t_query = r.query ? r.query : b.query;
            } else {
                if (r.path.front() == '/') {
                    t_path = remove_dot_segments(r.path);
                } else {
                    const auto merged = merge_paths(b, r.path);
                    t_path = remove_dot_segments(merged);
                }
                t_query = r.query;
            }
            t_authority = b.authority;
        }
        t_scheme = b.scheme;
    }

    return recompose_uri(t_scheme, t_authority, t_path, t_query, t_fragment);
}

std::string normalize_url_for_identity(std::string_view url, bool strip_tracking_params) {
    url = trim_ascii(url);
    if (url.empty()) {
        return {};
    }

    const ParsedUri u = parse_uri(url);
    if (!u.scheme) {
        return std::string{url};
    }

    const std::string scheme = to_lower_ascii(*u.scheme);
    std::optional<std::string> authority;

    if (u.authority) {
        std::string auth = std::string{*u.authority};
        // Separate optional userinfo@host:port
        std::string userinfo;
        std::string hostport = auth;
        if (const auto at_pos = auth.rfind('@'); at_pos != std::string::npos) {
            userinfo = auth.substr(0, at_pos + 1);
            hostport = auth.substr(at_pos + 1);
        }

        std::string host;
        std::string port;
        if (!hostport.empty() && hostport.front() == '[') {
            // IPv6 literal
            const auto close_br = hostport.find(']');
            if (close_br != std::string::npos) {
                host = to_lower_ascii(std::string_view{hostport}.substr(0, close_br + 1));
                if (close_br + 1 < hostport.size() && hostport[close_br + 1] == ':') {
                    port = hostport.substr(close_br + 2);
                }
            } else {
                host = to_lower_ascii(hostport);
            }
        } else if (const auto colon = hostport.rfind(':'); colon != std::string::npos) {
            host = to_lower_ascii(std::string_view{hostport}.substr(0, colon));
            port = hostport.substr(colon + 1);
        } else {
            host = to_lower_ascii(hostport);
        }

        const bool is_default_port =
            (scheme == "http" && port == "80") || (scheme == "https" && port == "443");
        if (port.empty() || is_default_port) {
            authority = userinfo + host;
        } else {
            authority = userinfo + host + ":" + port;
        }
    }

    std::string path = remove_dot_segments(u.path);
    if (path.empty() && authority) {
        path = "/";
    }

    std::optional<std::string> query;
    if (u.query) {
        std::vector<std::string_view> kept_params;
        std::string_view rem = *u.query;
        while (!rem.empty()) {
            const auto amp = rem.find('&');
            const auto part = (amp == std::string_view::npos) ? rem : rem.substr(0, amp);
            if (!part.empty()) {
                const auto eq = part.find('=');
                const auto key = (eq == std::string_view::npos) ? part : part.substr(0, eq);
                if (!strip_tracking_params || !is_tracking_param(key)) {
                    kept_params.push_back(part);
                }
            }
            if (amp == std::string_view::npos) {
                break;
            }
            rem.remove_prefix(amp + 1);
        }

        if (!kept_params.empty()) {
            std::ranges::sort(kept_params);
            std::string q;
            for (std::size_t i = 0; i < kept_params.size(); ++i) {
                if (i > 0) {
                    q.push_back('&');
                }
                q.append(kept_params[i]);
            }
            query = std::move(q);
        }
    }

    // Fragment is intentionally omitted for identity comparison.
    return recompose_uri(scheme,
                         authority ? std::optional<std::string_view>{*authority} : std::nullopt,
                         path,
                         query ? std::optional<std::string_view>{*query} : std::nullopt,
                         std::nullopt);
}

} // namespace detail

std::string resolve_url(std::string_view base_url, std::string_view relative_url) {
    return detail::resolve_relative_url(base_url, relative_url);
}

} // namespace librss
