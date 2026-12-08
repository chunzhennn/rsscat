#include "xml/encoding.hpp"

#include "text_utils.hpp"

#include <array>
#include <cstdint>
#include <format>
#include <optional>
#include <string_view>

namespace librss::detail::xml {
namespace {

constexpr std::array<char32_t, 32> kWindows1252Extra = {
    0x20AC, 0xFFFD, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0xFFFD, 0x017D, 0xFFFD,
    0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0xFFFD, 0x017E, 0x0178,
};

void append_utf8_codepoint(std::string& out, char32_t cp) {
    if (cp <= 0x7FU) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFU) {
        out.push_back(static_cast<char>(0xC0U | (cp >> 6U)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else if (cp <= 0xFFFFU) {
        out.push_back(static_cast<char>(0xE0U | (cp >> 12U)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else if (cp <= 0x10FFFFU) {
        out.push_back(static_cast<char>(0xF0U | (cp >> 18U)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 12U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else {
        out.append("\xEF\xBF\xBD");
    }
}

[[nodiscard]] std::expected<std::string, Error>
transcode_utf16(std::span<const std::uint8_t> bytes,
                bool little_endian,
                ParseMode mode,
                std::size_t max_output_bytes,
                const DiagnosticSink& diag) {
    if ((bytes.size() % 2U) != 0U && mode == ParseMode::Strict) {
        return std::unexpected(
            Error{ErrorCode::InvalidEncoding, "Odd byte count in UTF-16 input", {}});
    }

    std::string out;
    out.reserve(bytes.size());

    auto read_unit = [&](std::size_t pos) noexcept -> std::uint16_t {
        if (little_endian) {
            return static_cast<std::uint16_t>(bytes[pos]) |
                   static_cast<std::uint16_t>(static_cast<std::uint16_t>(bytes[pos + 1U]) << 8U);
        }
        return static_cast<std::uint16_t>(static_cast<std::uint16_t>(bytes[pos]) << 8U) |
               static_cast<std::uint16_t>(bytes[pos + 1U]);
    };

    const std::size_t limit = bytes.size() - (bytes.size() % 2U);
    bool warned_invalid = false;
    for (std::size_t i = 0; i < limit; i += 2U) {
        const std::uint16_t u1 = read_unit(i);
        char32_t cp = 0;
        if (u1 >= 0xD800U && u1 <= 0xDBFFU) {
            if (i + 2U < limit) {
                const std::uint16_t u2 = read_unit(i + 2U);
                if (u2 >= 0xDC00U && u2 <= 0xDFFFU) {
                    cp = 0x10000U + ((static_cast<char32_t>(u1 - 0xD800U) << 10U) |
                                     static_cast<char32_t>(u2 - 0xDC00U));
                    i += 2U;
                } else {
                    if (mode == ParseMode::Strict) {
                        return std::unexpected(
                            Error{ErrorCode::InvalidEncoding, "Invalid UTF-16 surrogate pair", {}});
                    }
                    if (!warned_invalid) {
                        diag.warn("Replaced invalid UTF-16 surrogate pair");
                        warned_invalid = true;
                    }
                    cp = 0xFFFDU;
                }
            } else {
                if (mode == ParseMode::Strict) {
                    return std::unexpected(
                        Error{ErrorCode::InvalidEncoding, "Truncated UTF-16 surrogate pair", {}});
                }
                cp = 0xFFFDU;
            }
        } else if (u1 >= 0xDC00U && u1 <= 0xDFFFU) {
            if (mode == ParseMode::Strict) {
                return std::unexpected(
                    Error{ErrorCode::InvalidEncoding, "Unpaired low UTF-16 surrogate", {}});
            }
            if (!warned_invalid) {
                diag.warn("Replaced unpaired low UTF-16 surrogate");
                warned_invalid = true;
            }
            cp = 0xFFFDU;
        } else {
            cp = u1;
        }

        append_utf8_codepoint(out, cp);
        if (out.size() > max_output_bytes) {
            return std::unexpected(
                Error{ErrorCode::InputTooLarge, "Decoded UTF-16 output exceeds max_input_bytes", {}});
        }
    }

    return out;
}

[[nodiscard]] std::expected<std::string, Error>
transcode_single_byte(std::span<const std::uint8_t> bytes,
                      bool windows1252,
                      std::size_t max_output_bytes) {
    std::string out;
    out.reserve(bytes.size());
    for (std::uint8_t b : bytes) {
        if (b < 0x80U) {
            out.push_back(static_cast<char>(b));
        } else if (windows1252 && b <= 0x9FU) {
            append_utf8_codepoint(out, kWindows1252Extra[b - 0x80U]);
        } else {
            append_utf8_codepoint(out, static_cast<char32_t>(b));
        }
        if (out.size() > max_output_bytes) {
            return std::unexpected(
                Error{ErrorCode::InputTooLarge, "Decoded text exceeds max_input_bytes", {}});
        }
    }
    return out;
}

// Sniff <?xml ... encoding="..." ...?> from ASCII prefix of byte slice.
[[nodiscard]] std::optional<std::string> sniff_xml_encoding(std::span<const std::uint8_t> bytes) {
    const std::size_t probe_len = std::min<std::size_t>(bytes.size(), 512U);
    std::string_view prefix(reinterpret_cast<const char*>(bytes.data()), probe_len);

    // Skip leading ASCII whitespace
    while (!prefix.empty() && is_ascii_space(prefix.front())) {
        prefix.remove_prefix(1);
    }
    if (!prefix.starts_with("<?xml")) {
        return std::nullopt;
    }
    if (prefix.size() > 5U && !is_ascii_space(prefix[5U])) {
        return std::nullopt;
    }
    const auto end_pi = prefix.find("?>");
    if (end_pi == std::string_view::npos) {
        return std::nullopt;
    }
    const auto decl = prefix.substr(5U, end_pi - 5U);

    // Search for encoding=... attribute (case-insensitive key)
    std::size_t pos = 0;
    while (pos < decl.size()) {
        while (pos < decl.size() && is_ascii_space(decl[pos])) {
            ++pos;
        }
        const std::size_t name_start = pos;
        while (pos < decl.size() && !is_ascii_space(decl[pos]) && decl[pos] != '=') {
            ++pos;
        }
        const auto attr_name = decl.substr(name_start, pos - name_start);
        while (pos < decl.size() && is_ascii_space(decl[pos])) {
            ++pos;
        }
        if (pos >= decl.size() || decl[pos] != '=') {
            break;
        }
        ++pos;
        while (pos < decl.size() && is_ascii_space(decl[pos])) {
            ++pos;
        }
        if (pos >= decl.size() || (decl[pos] != '"' && decl[pos] != '\'')) {
            break;
        }
        const char quote = decl[pos++];
        const std::size_t val_start = pos;
        const auto val_end = decl.find(quote, pos);
        if (val_end == std::string_view::npos) {
            break;
        }
        const auto attr_val = decl.substr(val_start, val_end - val_start);
        pos = val_end + 1U;
        if (iequals_ascii(attr_name, "encoding")) {
            return to_lower_ascii(trim_ascii(attr_val));
        }
    }
    return std::nullopt;
}

[[nodiscard]] std::expected<std::string, Error>
validate_and_normalize_utf8(std::string_view input,
                            ParseMode mode,
                            std::size_t max_output_bytes,
                            const DiagnosticSink& diag) {
    std::string out;
    out.reserve(input.size());

    const auto* bytes = reinterpret_cast<const std::uint8_t*>(input.data());
    const std::size_t len = input.size();
    std::size_t i = 0;
    bool warned_invalid = false;

    auto handle_invalid = [&](std::size_t offset) -> std::expected<void, Error> {
        if (mode == ParseMode::Strict) {
            return std::unexpected(
                Error{ErrorCode::InvalidEncoding,
                      "Invalid UTF-8 byte sequence",
                      SourceLocation{1, 1, offset}});
        }
        if (!warned_invalid) {
            diag.warn("Replaced invalid UTF-8 byte sequence with U+FFFD",
                      SourceLocation{1, 1, offset});
            warned_invalid = true;
        }
        out.append("\xEF\xBF\xBD");
        return {};
    };

    while (i < len) {
        const std::uint8_t b0 = bytes[i];
        if (b0 < 0x80U) {
            if (b0 == '\r') {
                out.push_back('\n');
                if (i + 1U < len && bytes[i + 1U] == '\n') {
                    ++i;
                }
            } else if (b0 == 0x00U) {
                if (auto res = handle_invalid(i); !res) {
                    return std::unexpected(res.error());
                }
            } else {
                out.push_back(static_cast<char>(b0));
            }
            ++i;
        } else if ((b0 & 0xE0U) == 0xC0U) {
            if (i + 1U >= len) {
                if (auto res = handle_invalid(i); !res) {
                    return std::unexpected(res.error());
                }
                ++i;
                continue;
            }
            const std::uint8_t b1 = bytes[i + 1U];
            const char32_t cp =
                (static_cast<char32_t>(b0 & 0x1FU) << 6U) | static_cast<char32_t>(b1 & 0x3FU);
            if ((b1 & 0xC0U) != 0x80U || cp < 0x80U) {
                if (auto res = handle_invalid(i); !res) {
                    return std::unexpected(res.error());
                }
                ++i;
                continue;
            }
            out.push_back(static_cast<char>(b0));
            out.push_back(static_cast<char>(b1));
            i += 2U;
        } else if ((b0 & 0xF0U) == 0xE0U) {
            if (i + 2U >= len) {
                if (auto res = handle_invalid(i); !res) {
                    return std::unexpected(res.error());
                }
                ++i;
                continue;
            }
            const std::uint8_t b1 = bytes[i + 1U];
            const std::uint8_t b2 = bytes[i + 2U];
            const char32_t cp = (static_cast<char32_t>(b0 & 0x0FU) << 12U) |
                                (static_cast<char32_t>(b1 & 0x3FU) << 6U) |
                                static_cast<char32_t>(b2 & 0x3FU);
            if ((b1 & 0xC0U) != 0x80U || (b2 & 0xC0U) != 0x80U || cp < 0x800U ||
                (cp >= 0xD800U && cp <= 0xDFFFU)) {
                if (auto res = handle_invalid(i); !res) {
                    return std::unexpected(res.error());
                }
                ++i;
                continue;
            }
            out.push_back(static_cast<char>(b0));
            out.push_back(static_cast<char>(b1));
            out.push_back(static_cast<char>(b2));
            i += 3U;
        } else if ((b0 & 0xF8U) == 0xF0U) {
            if (i + 3U >= len) {
                if (auto res = handle_invalid(i); !res) {
                    return std::unexpected(res.error());
                }
                ++i;
                continue;
            }
            const std::uint8_t b1 = bytes[i + 1U];
            const std::uint8_t b2 = bytes[i + 2U];
            const std::uint8_t b3 = bytes[i + 3U];
            const char32_t cp = (static_cast<char32_t>(b0 & 0x07U) << 18U) |
                                (static_cast<char32_t>(b1 & 0x3FU) << 12U) |
                                (static_cast<char32_t>(b2 & 0x3FU) << 6U) |
                                static_cast<char32_t>(b3 & 0x3FU);
            if ((b1 & 0xC0U) != 0x80U || (b2 & 0xC0U) != 0x80U || (b3 & 0xC0U) != 0x80U ||
                cp < 0x10000U || cp > 0x10FFFFU) {
                if (auto res = handle_invalid(i); !res) {
                    return std::unexpected(res.error());
                }
                ++i;
                continue;
            }
            out.push_back(static_cast<char>(b0));
            out.push_back(static_cast<char>(b1));
            out.push_back(static_cast<char>(b2));
            out.push_back(static_cast<char>(b3));
            i += 4U;
        } else {
            if (auto res = handle_invalid(i); !res) {
                return std::unexpected(res.error());
            }
            ++i;
        }

        if (out.size() > max_output_bytes) {
            return std::unexpected(
                Error{ErrorCode::InputTooLarge, "Normalized input exceeds max_input_bytes", {}});
        }
    }

    return out;
}

} // namespace

std::expected<std::string, Error> decode_to_utf8(std::span<const std::byte> raw_bytes,
                                                 const ParseOptions& options,
                                                 const DiagnosticSink& diag) {
    if (raw_bytes.empty()) {
        return std::unexpected(Error{ErrorCode::EmptyInput, "Input payload is empty", {}});
    }
    if (raw_bytes.size() > options.limits.max_input_bytes) {
        return std::unexpected(
            Error{ErrorCode::InputTooLarge,
                  std::format("Input size ({} bytes) exceeds limit ({} bytes)",
                              raw_bytes.size(),
                              options.limits.max_input_bytes),
                  {}});
    }

    std::span<const std::uint8_t> bytes(
        reinterpret_cast<const std::uint8_t*>(raw_bytes.data()), raw_bytes.size());

    // Check UTF-32 BOMs first (UTF-32 LE starts with FF FE 00 00, colliding with UTF-16 LE)
    if (bytes.size() >= 4U && ((bytes[0] == 0x00U && bytes[1] == 0x00U && bytes[2] == 0xFEU &&
                                bytes[3] == 0xFFU) ||
                               (bytes[0] == 0xFFU && bytes[1] == 0xFEU && bytes[2] == 0x00U &&
                                bytes[3] == 0x00U))) {
        return std::unexpected(
            Error{ErrorCode::UnsupportedEncoding, "UTF-32 encoding is not supported", {}});
    }

    bool had_utf16_bom = false;
    std::string transcoded;

    if (bytes.size() >= 3U && bytes[0] == 0xEFU && bytes[1] == 0xBBU && bytes[2] == 0xBFU) {
        bytes = bytes.subspan(3U);
    } else if (bytes.size() >= 2U && bytes[0] == 0xFFU && bytes[1] == 0xFEU) {
        auto res = transcode_utf16(
            bytes.subspan(2U), true, options.mode, options.limits.max_input_bytes, diag);
        if (!res) {
            return std::unexpected(res.error());
        }
        transcoded = std::move(*res);
        had_utf16_bom = true;
    } else if (bytes.size() >= 2U && bytes[0] == 0xFEU && bytes[1] == 0xFFU) {
        auto res = transcode_utf16(
            bytes.subspan(2U), false, options.mode, options.limits.max_input_bytes, diag);
        if (!res) {
            return std::unexpected(res.error());
        }
        transcoded = std::move(*res);
        had_utf16_bom = true;
    }

    if (had_utf16_bom) {
        return validate_and_normalize_utf8(
            transcoded, options.mode, options.limits.max_input_bytes, diag);
    }

    if (const auto enc = sniff_xml_encoding(bytes); enc) {
        if (*enc == "utf-8" || *enc == "utf8" || *enc == "us-ascii" || *enc == "ascii") {
            // Fall through to UTF-8 validation
        } else if (*enc == "iso-8859-1" || *enc == "iso_8859-1" || *enc == "latin1" ||
                   *enc == "latin-1" || *enc == "l1") {
            auto res = transcode_single_byte(bytes, false, options.limits.max_input_bytes);
            if (!res) {
                return std::unexpected(res.error());
            }
            return validate_and_normalize_utf8(
                *res, options.mode, options.limits.max_input_bytes, diag);
        } else if (*enc == "windows-1252" || *enc == "cp1252" || *enc == "win-1252") {
            auto res = transcode_single_byte(bytes, true, options.limits.max_input_bytes);
            if (!res) {
                return std::unexpected(res.error());
            }
            return validate_and_normalize_utf8(
                *res, options.mode, options.limits.max_input_bytes, diag);
        } else {
            return std::unexpected(
                Error{ErrorCode::UnsupportedEncoding,
                      std::format("Unsupported XML character encoding: '{}'", *enc),
                      {}});
        }
    }

    const std::string_view raw_sv(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return validate_and_normalize_utf8(raw_sv, options.mode, options.limits.max_input_bytes, diag);
}

} // namespace librss::detail::xml
