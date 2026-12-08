#include <gtest/gtest.h>
#include <librss/librss.hpp>

#include <string>

TEST(SecurityTest, ImmuneToBillionLaughsAndXxe) {
    const std::string billion_laughs = R"(<?xml version="1.0"?>
<!DOCTYPE lolz [
 <!ENTITY lol "lol">
 <!ENTITY lol1 "&lol;&lol;&lol;&lol;&lol;&lol;&lol;&lol;&lol;&lol;">
 <!ENTITY lol2 "&lol1;&lol1;&lol1;&lol1;&lol1;&lol1;&lol1;&lol1;&lol1;&lol1;">
 <!ENTITY lol3 "&lol2;&lol2;&lol2;&lol2;&lol2;&lol2;&lol2;&lol2;&lol2;&lol2;">
 <!ENTITY xxe SYSTEM "file:///etc/passwd">
]>
<rss version="2.0">
  <channel>
    <title>&lol3;&xxe;</title>
    <link>https://example.com</link>
    <description>Safe</description>
  </channel>
</rss>)";

    // Strict mode rejects unknown entities immediately
    librss::ParseOptions strict_opts{};
    strict_opts.mode = librss::ParseMode::Strict;
    auto strict_res = librss::parse(billion_laughs, strict_opts);
    ASSERT_FALSE(strict_res.has_value());
    EXPECT_EQ(strict_res.error().code, librss::ErrorCode::MalformedXml);

    // Lenient mode keeps literal text without expanding DTD entities or reading files
    auto lenient_res = librss::parse(billion_laughs);
    ASSERT_TRUE(lenient_res.has_value());
    EXPECT_EQ(lenient_res->title->value, "&lol3;&xxe;");
}

TEST(SecurityTest, EnforcesNestingDepthLimit) {
    std::string deep = "<rss version=\"2.0\"><channel><title>T</title><link>https://a</link><description>D</description>";
    for (int i = 0; i < 120; ++i) {
        deep += "<a>";
    }
    deep += "x";
    for (int i = 0; i < 120; ++i) {
        deep += "</a>";
    }
    deep += "</channel></rss>";

    librss::ParseOptions opts{};
    opts.limits.max_nesting_depth = 32;
    auto res = librss::parse(deep, opts);
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().code, librss::ErrorCode::NestingTooDeep);
}

TEST(SecurityTest, EnforcesInputSizeItemCountAttrAndTextLimits) {
    // 1. max_input_bytes
    {
        librss::ParseOptions opts{};
        opts.limits.max_input_bytes = 32;
        auto res = librss::parse(std::string(64, 'a'), opts);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().code, librss::ErrorCode::InputTooLarge);
    }

    // 2. max_items (DOM & streaming)
    {
        const std::string xml =
            "<rss version=\"2.0\"><channel><title>T</title><link>https://a</link><description>D</description>"
            "<item><title>1</title></item><item><title>2</title></item><item><title>3</title></item>"
            "</channel></rss>";
        librss::ParseOptions opts{};
        opts.limits.max_items = 2;
        auto res = librss::parse(xml, opts);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().code, librss::ErrorCode::LimitExceeded);

        auto sres = librss::parse_stream(xml, [](librss::Item&&) { return true; }, opts);
        ASSERT_FALSE(sres.has_value());
        EXPECT_EQ(sres.error().code, librss::ErrorCode::LimitExceeded);
    }

    // 3. max_attributes_per_element
    {
        std::string xml = "<rss version=\"2.0\"><channel><title";
        for (int i = 0; i < 20; ++i) {
            xml += " a" + std::to_string(i) + "=\"v\"";
        }
        xml += ">T</title></channel></rss>";
        librss::ParseOptions opts{};
        opts.limits.max_attributes_per_element = 8;
        auto res = librss::parse(xml, opts);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().code, librss::ErrorCode::LimitExceeded);
    }

    // 4. max_text_bytes
    {
        const std::string xml =
            "<rss version=\"2.0\"><channel><title>" + std::string(200, 'x') +
            "</title><link>https://a</link><description>D</description></channel></rss>";
        librss::ParseOptions opts{};
        opts.limits.max_text_bytes = 64;
        auto res = librss::parse(xml, opts);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().code, librss::ErrorCode::LimitExceeded);
    }
}

TEST(SecurityTest, NeverCrashesOnTruncatedPrefixesOrGarbage) {
    const std::string sample =
        "<?xml version=\"1.0\"?><rss version=\"2.0\"><channel>"
        "<title>T &amp; &#65;</title><link>https://x</link><description><![CDATA[hi]]></description>"
        "<item><title>One</title><guid>1</guid></item></channel></rss>";

    // Every single byte truncation prefix must terminate cleanly without crash or UB
    for (std::size_t len = 0; len <= sample.size(); ++len) {
        const auto prefix = std::string_view(sample).substr(0, len);
        (void)librss::parse(prefix);
        librss::ParseOptions strict_opts{};
        strict_opts.mode = librss::ParseMode::Strict;
        (void)librss::parse(prefix, strict_opts);
    }

    // Arbitrary garbage / non-feed XML
    const std::string html_doc = "<html><body><h1>Not a feed</h1></body></html>";
    auto non_feed = librss::parse(html_doc);
    ASSERT_FALSE(non_feed.has_value());
    EXPECT_EQ(non_feed.error().code, librss::ErrorCode::UnsupportedFormat);
}
