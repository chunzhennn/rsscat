#include <gtest/gtest.h>
#include <librss/librss.hpp>

#include <chrono>

namespace {

librss::Timestamp make_utc(int y, unsigned m, unsigned d, int hh, int mm, int ss) {
    const std::chrono::year_month_day ymd{
        std::chrono::year{y}, std::chrono::month{m}, std::chrono::day{d}};
    return std::chrono::sys_days{ymd} + std::chrono::hours{hh} + std::chrono::minutes{mm} +
           std::chrono::seconds{ss};
}

} // namespace

TEST(DateTimeTest, Rfc3339Variants) {
    auto t1 = librss::parse_timestamp("2026-12-02T15:04:05Z");
    ASSERT_TRUE(t1.has_value());
    EXPECT_EQ(*t1, make_utc(2026, 12, 2, 15, 4, 5));

    auto t2 = librss::parse_timestamp("2026-12-02T23:04:05+08:00");
    ASSERT_TRUE(t2.has_value());
    EXPECT_EQ(*t2, make_utc(2026, 12, 2, 15, 4, 5));

    auto t3 = librss::parse_timestamp("2026-12-02t10:04:05.987-0500");
    ASSERT_TRUE(t3.has_value());
    EXPECT_EQ(*t3, make_utc(2026, 12, 2, 15, 4, 5));

    auto t4 = librss::parse_timestamp("2026-12-02 15:04:05Z");
    ASSERT_TRUE(t4.has_value());
    EXPECT_EQ(*t4, make_utc(2026, 12, 2, 15, 4, 5));

    auto t5 = librss::parse_timestamp("2026-12-02");
    ASSERT_TRUE(t5.has_value());
    EXPECT_EQ(*t5, make_utc(2026, 12, 2, 0, 0, 0));

    // Leap second clamping
    auto t6 = librss::parse_timestamp("2016-12-31T23:59:60Z");
    ASSERT_TRUE(t6.has_value());
    EXPECT_EQ(*t6, make_utc(2016, 12, 31, 23, 59, 59));
}

TEST(DateTimeTest, Rfc822Variants) {
    auto t1 = librss::parse_timestamp("Wed, 02 Dec 2026 15:04:05 GMT");
    ASSERT_TRUE(t1.has_value());
    EXPECT_EQ(*t1, make_utc(2026, 12, 2, 15, 4, 5));

    auto t2 = librss::parse_timestamp("Wed, 02 Dec 2026 23:04:05 +0800 (CST)");
    ASSERT_TRUE(t2.has_value());
    EXPECT_EQ(*t2, make_utc(2026, 12, 2, 15, 4, 5));

    auto t3 = librss::parse_timestamp("02 Dec 26 10:04 EST");
    ASSERT_TRUE(t3.has_value());
    EXPECT_EQ(*t3, make_utc(2026, 12, 2, 15, 4, 0));

    auto t4 = librss::parse_timestamp("Mon, 15 September 99 12:00:00 PST");
    ASSERT_TRUE(t4.has_value());
    EXPECT_EQ(*t4, make_utc(1999, 9, 15, 20, 0, 0));

    // Asctime / JS Date style
    auto t5 = librss::parse_timestamp("Wed Dec 02 15:04:05 UTC 2026");
    ASSERT_TRUE(t5.has_value());
    EXPECT_EQ(*t5, make_utc(2026, 12, 2, 15, 4, 5));
}

TEST(DateTimeTest, RejectsInvalidCalendarDates) {
    EXPECT_FALSE(librss::parse_timestamp("").has_value());
    EXPECT_FALSE(librss::parse_timestamp("not a date").has_value());
    EXPECT_FALSE(librss::parse_timestamp("2025-02-29T00:00:00Z").has_value()); // non-leap year
    EXPECT_TRUE(librss::parse_timestamp("2024-02-29T00:00:00Z").has_value());  // leap year
    EXPECT_FALSE(librss::parse_timestamp("2026-04-31T12:00:00Z").has_value());
    EXPECT_FALSE(librss::parse_timestamp("2026-13-01T12:00:00Z").has_value());
    EXPECT_FALSE(librss::parse_timestamp("2026-12-02T25:00:00Z").has_value());
    EXPECT_FALSE(librss::parse_timestamp("Wed, 32 Dec 2026 15:04:05 GMT").has_value());
}

TEST(DateTimeTest, FormattingRoundTrip) {
    const auto ts = make_utc(2026, 12, 2, 15, 4, 5);
    const auto rfc822 = librss::format_timestamp_rfc822(ts);
    const auto rfc3339 = librss::format_timestamp_rfc3339(ts);

    EXPECT_EQ(rfc822, "Wed, 02 Dec 2026 15:04:05 GMT");
    EXPECT_EQ(rfc3339, "2026-12-02T15:04:05Z");

    EXPECT_EQ(librss::parse_timestamp(rfc822).value(), ts);
    EXPECT_EQ(librss::parse_timestamp(rfc3339).value(), ts);
}
