#include "xml/entities.hpp"

#include "text_utils.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <optional>
#include <string_view>

namespace librss::detail::xml {
namespace {

struct NamedEntity {
    std::string_view name;
    char32_t codepoint;
};

// Sorted alphabetically by name for binary search (Lenient mode HTML named entity fallback).
constexpr std::array<NamedEntity, 96> kHtmlEntities = {{
    {"AElig", 0x00C6},   {"Aacute", 0x00C1}, {"Acirc", 0x00C2},  {"Agrave", 0x00C0},
    {"Aring", 0x00C5},   {"Atilde", 0x00C3}, {"Auml", 0x00C4},   {"Ccedil", 0x00C7},
    {"Dagger", 0x2021},  {"Eacute", 0x00C9}, {"Ecirc", 0x00CA},  {"Egrave", 0x00C8},
    {"Euml", 0x00CB},    {"Iacute", 0x00CD}, {"Icirc", 0x00CE},  {"Igrave", 0x00CC},
    {"Iuml", 0x00CF},    {"Ntilde", 0x00D1}, {"OElig", 0x0152},  {"Oacute", 0x00D3},
    {"Ocirc", 0x00D4},   {"Ograve", 0x00D2}, {"Oslash", 0x00D8}, {"Otilde", 0x00D5},
    {"Ouml", 0x00D6},    {"Uacute", 0x00DA}, {"Ucirc", 0x00DB},  {"Ugrave", 0x00D9},
    {"Uuml", 0x00DC},    {"aacute", 0x00E1}, {"acirc", 0x00E2},  {"acute", 0x00B4},
    {"aelig", 0x00E6},   {"agrave", 0x00E0}, {"aring", 0x00E5},  {"atilde", 0x00E3},
    {"auml", 0x00E4},    {"bdquo", 0x201E},  {"brvbar", 0x00A6}, {"bull", 0x2022},
    {"ccedil", 0x00E7},  {"cedil", 0x00B8},  {"cent", 0x00A2},   {"copy", 0x00A9},
    {"curren", 0x00A4},  {"dagger", 0x2020}, {"darr", 0x2193},   {"deg", 0x00B0},
    {"divide", 0x00F7},  {"eacute", 0x00E9}, {"ecirc", 0x00EA},  {"egrave", 0x00E8},
    {"emsp", 0x2003},    {"ensp", 0x2002},   {"euml", 0x00EB},   {"euro", 0x20AC},
    {"frac12", 0x00BD},  {"frac14", 0x00BC}, {"frac34", 0x00BE}, {"harr", 0x2194},
    {"hellip", 0x2026},  {"iacute", 0x00ED}, {"icirc", 0x00EE},  {"iexcl", 0x00A1},
    {"igrave", 0x00EC},  {"iquest", 0x00BF}, {"iuml", 0x00EF},   {"laquo", 0x00AB},
    {"larr", 0x2190},    {"ldquo", 0x201C},  {"lsaquo", 0x2039}, {"lsquo", 0x2018},
    {"mdash", 0x2014},   {"micro", 0x00B5},  {"middot", 0x00B7}, {"nbsp", 0x00A0},
    {"ndash", 0x2013},   {"ntilde", 0x00F1}, {"oacute", 0x00F3}, {"ocirc", 0x00F4},
    {"oelig", 0x0153},   {"ograve", 0x00F2}, {"oslash", 0x00F8}, {"otilde", 0x00F5},
    {"ouml", 0x00F6},    {"para", 0x00B6},   {"plusmn", 0x00B1}, {"pound", 0x00A3},
    {"raquo", 0x00BB},   {"rarr", 0x2192},   {"rdquo", 0x201D},  {"reg", 0x00AE},
    {"rsaquo", 0x203A},  {"rsquo", 0x2019},  {"sect", 0x00A7},   {"trade", 0x2122},
}};

static_assert(std::ranges::is_sorted(
                  kHtmlEntities,
                  [](const NamedEntity& a, const NamedEntity& b) { return a.name < b.name; }),
              "kHtmlEntities must stay sorted for binary search");

[[nodiscard]] constexpr bool is_valid_xml_char(char32_t cp) noexcept {
    return cp == 0x09U || cp == 0x0AU || cp == 0x0DU || (cp >= 0x20U && cp <= 0xD7FFU) ||
           (cp >= 0xE000U && cp <= 0xFFFDU) || (cp >= 0x10000U && cp <= 0x10FFFFU);
}

void append_utf8(std::string& out, char32_t cp) {
    if (cp <= 0x7FU) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFU) {
        out.push_back(static_cast<char>(0xC0U | (cp >> 6U)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else if (cp <= 0xFFFFU) {
        out.push_back(static_cast<char>(0xE0U | (cp >> 12U)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else {
        out.push_back(static_cast<char>(0xF0U | (cp >> 18U)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 12U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    }
}

[[nodiscard]] std::optional<char32_t> lookup_xml_entity(std::string_view name) noexcept {
    if (name == "amp") {
        return U'&';
    }
    if (name == "lt") {
        return U'<';
    }
    if (name == "gt") {
        return U'>';
    }
    if (name == "quot") {
        return U'"';
    }
    if (name == "apos") {
        return U'\'';
    }
    return std::nullopt;
}

[[nodiscard]] std::optional<char32_t> lookup_html_entity(std::string_view name) noexcept {
    // Also check extra common entities outside the sorted table
    if (name == "szlig") {
        return 0x00DF;
    }
    if (name == "thinsp") {
        return 0x2009;
    }
    if (name == "times") {
        return 0x00D7;
    }
    if (name == "uacute") {
        return 0x00FA;
    }
    if (name == "uarr") {
        return 0x2191;
    }
    if (name == "ucirc") {
        return 0x00FB;
    }
    if (name == "ugrave") {
        return 0x00F9;
    }
    if (name == "uuml") {
        return 0x00FC;
    }
    if (name == "yen") {
        return 0x00A5;
    }
    if (name == "zwj") {
        return 0x200D;
    }
    if (name == "zwnj") {
        return 0x200C;
    }
    const auto it = std::ranges::lower_bound(
        kHtmlEntities, name, {}, &NamedEntity::name);
    if (it != kHtmlEntities.end() && it->name == name) {
        return it->codepoint;
    }
    return std::nullopt;
}

} // namespace

std::expected<std::string, Error> decode_entities(std::string_view raw,
                                                  ParseMode mode,
                                                  SourceLocation location,
                                                  std::size_t max_output_bytes,
                                                  const DiagnosticSink& diag) {
    if (raw.size() > max_output_bytes) {
        return std::unexpected(
            Error{ErrorCode::LimitExceeded, "Text node exceeds max_text_bytes", location});
    }
    if (!raw.contains('&')) {
        return std::string{raw};
    }

    std::string out;
    out.reserve(raw.size());

    std::size_t i = 0;
    while (i < raw.size()) {
        const auto amp = raw.find('&', i);
        if (amp == std::string_view::npos) {
            out.append(raw.substr(i));
            break;
        }
        out.append(raw.substr(i, amp - i));

        // Look ahead up to 32 bytes for ';'
        const std::size_t max_scan = std::min(raw.size(), amp + 33U);
        std::size_t semi = std::string_view::npos;
        for (std::size_t j = amp + 1U; j < max_scan; ++j) {
            if (raw[j] == ';') {
                semi = j;
                break;
            }
            if (raw[j] == '&' || raw[j] == '<' || is_ascii_space(raw[j])) {
                break;
            }
        }

        if (semi == std::string_view::npos || semi == amp + 1U) {
            if (mode == ParseMode::Strict) {
                return std::unexpected(
                    Error{ErrorCode::MalformedXml, "Unescaped '&' in XML text", location});
            }
            diag.warn("Recovered bare unescaped '&'", location);
            out.push_back('&');
            i = amp + 1U;
            continue;
        }

        const auto entity = raw.substr(amp + 1U, semi - (amp + 1U));
        if (entity.front() == '#') {
            std::optional<std::uint32_t> cp_opt;
            if (entity.size() >= 2U && (entity[1] == 'x' || entity[1] == 'X')) {
                cp_opt = parse_int_ascii<std::uint32_t>(entity.substr(2U), 16);
            } else {
                cp_opt = parse_int_ascii<std::uint32_t>(entity.substr(1U), 10);
            }
            if (!cp_opt || !is_valid_xml_char(static_cast<char32_t>(*cp_opt))) {
                if (mode == ParseMode::Strict) {
                    return std::unexpected(Error{
                        ErrorCode::MalformedXml,
                        std::format("Invalid numeric character reference '&{};'", entity),
                        location});
                }
                diag.warn(std::format("Replaced invalid numeric entity '&{};'", entity), location);
                append_utf8(out, 0xFFFDU);
            } else {
                append_utf8(out, static_cast<char32_t>(*cp_opt));
            }
            i = semi + 1U;
        } else if (const auto xml_cp = lookup_xml_entity(entity); xml_cp) {
            append_utf8(out, *xml_cp);
            i = semi + 1U;
        } else if (mode == ParseMode::Lenient) {
            if (const auto html_cp = lookup_html_entity(entity); html_cp) {
                append_utf8(out, *html_cp);
            } else {
                diag.warn(std::format("Kept unknown entity '&{};' literally", entity), location);
                out.append(raw.substr(amp, semi - amp + 1U));
            }
            i = semi + 1U;
        } else {
            return std::unexpected(Error{
                ErrorCode::MalformedXml,
                std::format("Unknown XML entity reference '&{};'", entity),
                location});
        }

        if (out.size() > max_output_bytes) {
            return std::unexpected(
                Error{ErrorCode::LimitExceeded, "Decoded text exceeds max_text_bytes", location});
        }
    }

    return out;
}

std::string escape_xml_text(std::string_view text) {
    std::string out;
    out.reserve(text.size() + text.size() / 8U);
    for (char c : text) {
        switch (c) {
        case '&':
            out.append("&amp;");
            break;
        case '<':
            out.append("&lt;");
            break;
        case '>':
            out.append("&gt;");
            break;
        default:
            out.push_back(c);
            break;
        }
    }
    return out;
}

std::string escape_xml_attr(std::string_view text) {
    std::string out;
    out.reserve(text.size() + text.size() / 8U);
    for (char c : text) {
        switch (c) {
        case '&':
            out.append("&amp;");
            break;
        case '<':
            out.append("&lt;");
            break;
        case '>':
            out.append("&gt;");
            break;
        case '"':
            out.append("&quot;");
            break;
        case '\'':
            out.append("&apos;");
            break;
        default:
            out.push_back(c);
            break;
        }
    }
    return out;
}

} // namespace librss::detail::xml
