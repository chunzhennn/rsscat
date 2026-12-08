#include "date/datetime.hpp"

#include <librss/parser.hpp>
#include <librss/serializer.hpp>

#include "text_utils.hpp"

#include <array>
#include <chrono>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace librss {

namespace detail {
namespace {

constexpr std::array<std::string_view, 12> kMonthShort = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
};

constexpr std::array<std::string_view, 12> kMonthFull = {
    "January", "February", "March",     "April",   "May",      "June",
    "July",    "August",   "September", "October", "November", "December",
};

constexpr std::array<std::string_view, 7> kWeekdayShort = {
    "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat",
};

[[nodiscard]] std::optional<unsigned> parse_month_name(std::string_view token) noexcept {
    // Strip optional trailing period (e.g. "Sept.")
    if (!token.empty() && token.back() == '.') {
        token.remove_suffix(1);
    }
    if (iequals_ascii(token, "Sept")) {
        return 9U;
    }
    for (std::size_t i = 0; i < 12; ++i) {
        if (iequals_ascii(token, kMonthShort[i]) || iequals_ascii(token, kMonthFull[i])) {
            return static_cast<unsigned>(i + 1U);
        }
    }
    return std::nullopt;
}

[[nodiscard]] std::optional<int> parse_tz_offset_minutes(std::string_view tz) noexcept {
    tz = trim_ascii(tz);
    if (tz.empty()) {
        return 0;
    }
    // Strip optional parenthesized comment e.g. "+0800 (CST)" -> already split by whitespace usually
    if (tz.size() == 1) {
        const char u = static_cast<char>(tz[0] >= 'a' && tz[0] <= 'z' ? tz[0] - 'a' + 'A' : tz[0]);
        if (u == 'Z') {
            return 0;
        }
        // RFC 822 military time zones
        if (u >= 'A' && u <= 'I') {
            return -60 * static_cast<int>(u - 'A' + 1);
        }
        if (u >= 'K' && u <= 'M') {
            return -60 * static_cast<int>(u - 'A');
        }
        if (u >= 'N' && u <= 'Y') {
            return 60 * static_cast<int>(u - 'N' + 1);
        }
        return std::nullopt;
    }

    if (tz.front() == '+' || tz.front() == '-') {
        const int sign = (tz.front() == '+') ? 1 : -1;
        const auto rest = tz.substr(1);
        std::optional<int> hours;
        std::optional<int> mins;
        if (rest.size() == 4 && is_ascii_digit(rest[0]) && is_ascii_digit(rest[1]) &&
            is_ascii_digit(rest[2]) && is_ascii_digit(rest[3])) {
            hours = parse_int_ascii<int>(rest.substr(0, 2));
            mins = parse_int_ascii<int>(rest.substr(2, 2));
        } else if (rest.size() == 5 && rest[2] == ':' && is_ascii_digit(rest[0]) &&
                   is_ascii_digit(rest[1]) && is_ascii_digit(rest[3]) && is_ascii_digit(rest[4])) {
            hours = parse_int_ascii<int>(rest.substr(0, 2));
            mins = parse_int_ascii<int>(rest.substr(3, 2));
        } else if (rest.size() == 2 && is_ascii_digit(rest[0]) && is_ascii_digit(rest[1])) {
            hours = parse_int_ascii<int>(rest);
            mins = 0;
        }
        if (!hours || !mins || *hours < 0 || *hours > 23 || *mins < 0 || *mins > 59) {
            return std::nullopt;
        }
        return sign * (*hours * 60 + *mins);
    }

    // Handle "GMT+08:00" or "UTC-5"
    if (istarts_with_ascii(tz, "GMT") || istarts_with_ascii(tz, "UTC")) {
        const auto suffix = tz.substr(3);
        if (suffix.empty()) {
            return 0;
        }
        return parse_tz_offset_minutes(suffix);
    }

    struct NamedTz {
        std::string_view name;
        int offset_min;
    };
    constexpr std::array<NamedTz, 20> kNamedZones = {{
        {"UT", 0},       {"UTC", 0},      {"GMT", 0},      {"EST", -300},  {"EDT", -240},
        {"CST", -360},   {"CDT", -300},   {"MST", -420},   {"MDT", -360},  {"PST", -480},
        {"PDT", -420},   {"CET", 60},     {"CEST", 120},   {"BST", 60},    {"EET", 120},
        {"EEST", 180},   {"IST", 330},    {"JST", 540},    {"KST", 540},   {"AEST", 600},
    }};
    for (const auto& entry : kNamedZones) {
        if (iequals_ascii(tz, entry.name)) {
            return entry.offset_min;
        }
    }
    return std::nullopt;
}

[[nodiscard]] std::optional<Timestamp> make_timestamp(int year,
                                                      unsigned month,
                                                      unsigned day,
                                                      int hour,
                                                      int minute,
                                                      int second,
                                                      int tz_offset_minutes) noexcept {
    if (year < 1 || year > 9999 || month < 1 || month > 12 || day < 1 || day > 31) {
        return std::nullopt;
    }
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 60) {
        return std::nullopt;
    }
    if (second == 60) {
        second = 59; // Clamp RFC 3339 leap second
    }

    const std::chrono::year_month_day ymd{
        std::chrono::year{year}, std::chrono::month{month}, std::chrono::day{day}};
    if (!ymd.ok()) {
        return std::nullopt;
    }

    const auto days = std::chrono::sys_days{ymd};
    const auto local_sec =
        days + std::chrono::hours{hour} + std::chrono::minutes{minute} + std::chrono::seconds{second};
    return local_sec - std::chrono::minutes{tz_offset_minutes};
}

[[nodiscard]] bool parse_hms(std::string_view sv, int& hour, int& minute, int& second) noexcept {
    const auto c1 = sv.find(':');
    if (c1 == std::string_view::npos) {
        return false;
    }
    const auto h = parse_int_ascii<int>(sv.substr(0, c1));
    if (!h) {
        return false;
    }
    const auto rest = sv.substr(c1 + 1);
    const auto c2 = rest.find(':');
    if (c2 == std::string_view::npos) {
        const auto m = parse_int_ascii<int>(rest);
        if (!m) {
            return false;
        }
        hour = *h;
        minute = *m;
        second = 0;
        return true;
    }
    const auto m = parse_int_ascii<int>(rest.substr(0, c2));
    auto sec_sv = rest.substr(c2 + 1);
    // Strip optional fractional seconds (.123 or ,123)
    if (const auto dot = sec_sv.find_first_of(".,"); dot != std::string_view::npos) {
        const auto frac = sec_sv.substr(dot + 1);
        if (frac.empty()) {
            return false;
        }
        for (char c : frac) {
            if (!is_ascii_digit(c)) {
                return false;
            }
        }
        sec_sv = sec_sv.substr(0, dot);
    }
    const auto s = parse_int_ascii<int>(sec_sv);
    if (!m || !s) {
        return false;
    }
    hour = *h;
    minute = *m;
    second = *s;
    return true;
}

// Parse RFC 3339 / ISO 8601: YYYY-MM-DD[T|t| HH:MM[:SS[.fff]][Z|z|+HH:MM|-HH:MM|+HHMM|-HHMM]]
[[nodiscard]] std::optional<Timestamp> try_parse_iso8601(std::string_view sv) noexcept {
    if (sv.size() < 10 || sv[4] != '-' || sv[7] != '-') {
        return std::nullopt;
    }
    const auto year = parse_int_ascii<int>(sv.substr(0, 4));
    const auto month = parse_int_ascii<unsigned>(sv.substr(5, 2));
    const auto day = parse_int_ascii<unsigned>(sv.substr(8, 2));
    if (!year || !month || !day) {
        return std::nullopt;
    }

    auto rest = trim_ascii(sv.substr(10));
    if (rest.empty()) {
        return make_timestamp(*year, *month, *day, 0, 0, 0, 0);
    }

    if (rest.front() == 'T' || rest.front() == 't') {
        rest.remove_prefix(1);
    } else if (sv[10] != ' ') {
        return std::nullopt;
    }

    // Separate time part from timezone suffix
    std::string_view time_part = rest;
    std::string_view tz_part;
    if (const auto tz_pos = rest.find_first_of("Zz+- "); tz_pos != std::string_view::npos) {
        time_part = rest.substr(0, tz_pos);
        tz_part = trim_ascii(rest.substr(tz_pos));
    }

    int hour = 0;
    int minute = 0;
    int second = 0;
    if (!parse_hms(time_part, hour, minute, second)) {
        return std::nullopt;
    }

    int tz_min = 0;
    if (!tz_part.empty()) {
        const auto parsed_tz = parse_tz_offset_minutes(tz_part);
        if (!parsed_tz) {
            return std::nullopt;
        }
        tz_min = *parsed_tz;
    }

    return make_timestamp(*year, *month, *day, hour, minute, second, tz_min);
}

[[nodiscard]] std::vector<std::string_view> split_tokens(std::string_view sv) {
    std::vector<std::string_view> tokens;
    std::size_t i = 0;
    while (i < sv.size()) {
        while (i < sv.size() && (is_ascii_space(sv[i]) || sv[i] == ',')) {
            ++i;
        }
        if (i >= sv.size()) {
            break;
        }
        // Skip parenthesized RFC 822 comments like "(UTC)" or "(PST)"
        if (sv[i] == '(') {
            int depth = 1;
            ++i;
            while (i < sv.size() && depth > 0) {
                if (sv[i] == '(') {
                    ++depth;
                } else if (sv[i] == ')') {
                    --depth;
                }
                ++i;
            }
            continue;
        }
        const std::size_t start = i;
        while (i < sv.size() && !is_ascii_space(sv[i]) && sv[i] != ',' && sv[i] != '(') {
            ++i;
        }
        tokens.push_back(sv.substr(start, i - start));
    }
    return tokens;
}

[[nodiscard]] int normalize_two_digit_year(int year) noexcept {
    if (year >= 0 && year < 50) {
        return 2000 + year;
    }
    if (year >= 50 && year < 100) {
        return 1900 + year;
    }
    return year;
}

[[nodiscard]] bool is_weekday_token(std::string_view tok) noexcept {
    constexpr std::array<std::string_view, 14> kDays = {
        "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat",
        "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday",
    };
    return std::ranges::any_of(kDays, [tok](std::string_view d) { return iequals_ascii(tok, d); });
}

// Parse RFC 822 / 2822 / 5322 & common asctime/JS variants
[[nodiscard]] std::optional<Timestamp> try_parse_rfc822(std::string_view sv) {
    auto tokens = split_tokens(sv);
    if (tokens.size() < 3) {
        return std::nullopt;
    }

    std::size_t idx = 0;
    if (is_weekday_token(tokens[idx])) {
        ++idx;
    }
    if (tokens.size() - idx < 3) {
        return std::nullopt;
    }

    // Form 1: DD Mon YYYY [HH:MM[:SS]] [TZ]
    if (const auto day_opt = parse_int_ascii<unsigned>(tokens[idx]); day_opt) {
        const auto month_opt = parse_month_name(tokens[idx + 1]);
        const auto year_opt = parse_int_ascii<int>(tokens[idx + 2]);
        if (month_opt && year_opt) {
            const int year = (tokens[idx + 2].size() <= 2) ? normalize_two_digit_year(*year_opt)
                                                           : *year_opt;
            int hour = 0;
            int minute = 0;
            int second = 0;
            int tz_min = 0;
            std::size_t next = idx + 3;
            if (next < tokens.size() && tokens[next].contains(':')) {
                if (!parse_hms(tokens[next], hour, minute, second)) {
                    return std::nullopt;
                }
                ++next;
            }
            if (next < tokens.size()) {
                const auto tz_opt = parse_tz_offset_minutes(tokens[next]);
                if (!tz_opt) {
                    return std::nullopt;
                }
                tz_min = *tz_opt;
            }
            return make_timestamp(year, *month_opt, *day_opt, hour, minute, second, tz_min);
        }
    }

    // Form 2: Mon DD HH:MM:SS [TZ] YYYY  OR  Mon DD YYYY [HH:MM:SS] [TZ]
    if (const auto month_opt = parse_month_name(tokens[idx]); month_opt) {
        const auto day_opt = parse_int_ascii<unsigned>(tokens[idx + 1]);
        if (!day_opt) {
            return std::nullopt;
        }
        std::size_t next = idx + 2;
        int hour = 0;
        int minute = 0;
        int second = 0;
        int tz_min = 0;
        std::optional<int> year_opt;

        if (next < tokens.size() && tokens[next].contains(':')) {
            if (!parse_hms(tokens[next], hour, minute, second)) {
                return std::nullopt;
            }
            ++next;
            if (next < tokens.size()) {
                if (const auto y = parse_int_ascii<int>(tokens[next]);
                    y && tokens[next].size() == 4) {
                    year_opt = *y;
                    ++next;
                } else if (const auto tz = parse_tz_offset_minutes(tokens[next]); tz) {
                    tz_min = *tz;
                    ++next;
                    if (next < tokens.size()) {
                        year_opt = parse_int_ascii<int>(tokens[next]);
                    }
                }
            }
        } else if (next < tokens.size()) {
            year_opt = parse_int_ascii<int>(tokens[next]);
            ++next;
            if (next < tokens.size() && tokens[next].contains(':')) {
                if (!parse_hms(tokens[next], hour, minute, second)) {
                    return std::nullopt;
                }
                ++next;
            }
            if (next < tokens.size()) {
                if (const auto tz = parse_tz_offset_minutes(tokens[next]); tz) {
                    tz_min = *tz;
                } else {
                    return std::nullopt;
                }
            }
        }

        if (year_opt) {
            return make_timestamp(*year_opt, *month_opt, *day_opt, hour, minute, second, tz_min);
        }
    }

    return std::nullopt;
}

} // namespace

std::expected<Timestamp, Error> parse_feed_timestamp(std::string_view text) {
    const auto trimmed = trim_ascii(text);
    if (trimmed.empty()) {
        return std::unexpected(Error{ErrorCode::InvalidTimestamp, "Empty timestamp string", {}});
    }

    if (const auto iso = try_parse_iso8601(trimmed); iso) {
        return *iso;
    }
    if (const auto rfc = try_parse_rfc822(trimmed); rfc) {
        return *rfc;
    }

    return std::unexpected(
        Error{ErrorCode::InvalidTimestamp, std::format("Unrecognized timestamp: '{}'", trimmed), {}});
}

std::string format_rfc822_utc(Timestamp ts) {
    const auto dp = std::chrono::floor<std::chrono::days>(ts);
    const std::chrono::year_month_day ymd{dp};
    const std::chrono::weekday wd{dp};
    const std::chrono::hh_mm_ss hms{ts - dp};

    const unsigned wd_idx = wd.c_encoding(); // 0=Sun .. 6=Sat
    const unsigned month_idx = static_cast<unsigned>(ymd.month()) - 1U;
    return std::format("{}, {:02} {} {:04} {:02}:{:02}:{:02} GMT",
                       kWeekdayShort[wd_idx % 7U],
                       static_cast<unsigned>(ymd.day()),
                       kMonthShort[month_idx % 12U],
                       static_cast<int>(ymd.year()),
                       hms.hours().count(),
                       hms.minutes().count(),
                       hms.seconds().count());
}

std::string format_rfc3339_utc(Timestamp ts) {
    const auto dp = std::chrono::floor<std::chrono::days>(ts);
    const std::chrono::year_month_day ymd{dp};
    const std::chrono::hh_mm_ss hms{ts - dp};

    return std::format("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}Z",
                       static_cast<int>(ymd.year()),
                       static_cast<unsigned>(ymd.month()),
                       static_cast<unsigned>(ymd.day()),
                       hms.hours().count(),
                       hms.minutes().count(),
                       hms.seconds().count());
}

} // namespace detail

std::expected<Timestamp, Error> parse_timestamp(std::string_view text) {
    return detail::parse_feed_timestamp(text);
}

std::string format_timestamp_rfc822(Timestamp ts) {
    return detail::format_rfc822_utc(ts);
}

std::string format_timestamp_rfc3339(Timestamp ts) {
    return detail::format_rfc3339_utc(ts);
}

} // namespace librss
