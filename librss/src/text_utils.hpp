#pragma once

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace librss::detail {

[[nodiscard]] constexpr bool is_ascii_space(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

[[nodiscard]] constexpr bool is_ascii_alpha(char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

[[nodiscard]] constexpr bool is_ascii_digit(char c) noexcept {
    return c >= '0' && c <= '9';
}

[[nodiscard]] constexpr bool is_ascii_alnum(char c) noexcept {
    return is_ascii_alpha(c) || is_ascii_digit(c);
}

[[nodiscard]] constexpr char ascii_to_lower(char c) noexcept {
    if (c >= 'A' && c <= 'Z') {
        return static_cast<char>(c - 'A' + 'a');
    }
    return c;
}

[[nodiscard]] constexpr std::string_view trim_ascii(std::string_view sv) noexcept {
    while (!sv.empty() && is_ascii_space(sv.front())) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && is_ascii_space(sv.back())) {
        sv.remove_suffix(1);
    }
    return sv;
}

[[nodiscard]] inline std::string to_lower_ascii(std::string_view sv) {
    std::string out;
    out.resize_and_overwrite(sv.size(), [sv](char* buf, std::size_t n) noexcept {
        for (std::size_t i = 0; i < n; ++i) {
            buf[i] = ascii_to_lower(sv[i]);
        }
        return n;
    });
    return out;
}

[[nodiscard]] constexpr bool iequals_ascii(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (ascii_to_lower(a[i]) != ascii_to_lower(b[i])) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] constexpr bool istarts_with_ascii(std::string_view s,
                                                std::string_view prefix) noexcept {
    if (s.size() < prefix.size()) {
        return false;
    }
    return iequals_ascii(s.substr(0, prefix.size()), prefix);
}

template <typename Int>
[[nodiscard]] inline std::optional<Int> parse_int_ascii(std::string_view sv,
                                                        int base = 10) noexcept {
    sv = trim_ascii(sv);
    if (sv.empty()) {
        return std::nullopt;
    }
    Int value{};
    const auto* begin = sv.data();
    const auto* end = sv.data() + sv.size();
    auto [ptr, ec] = std::from_chars(begin, end, value, base);
    if (ec != std::errc{} || ptr != end) {
        return std::nullopt;
    }
    return value;
}

[[nodiscard]] inline std::string collapse_whitespace(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    bool in_space = false;
    for (char c : trim_ascii(sv)) {
        if (is_ascii_space(c)) {
            if (!in_space) {
                out.push_back(' ');
                in_space = true;
            }
        } else {
            out.push_back(c);
            in_space = false;
        }
    }
    return out;
}

} // namespace librss::detail
