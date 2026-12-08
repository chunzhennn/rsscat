#include <gtest/gtest.h>
#include <librss/librss.hpp>

TEST(DiscoveryTest, ExtractsFeedsRespectingBaseAndIgnoringNoise) {
    const std::string html = R"(<!DOCTYPE html>
<html>
<head>
  <meta charset="utf-8">
  <base href="/blog/">
  <!-- <link rel="alternate" type="application/rss+xml" href="/commented-out.xml"> -->
  <script>
    const fake = '<link rel="alternate" type="application/rss+xml" href="/in-script.xml">';
  </script>
  <link rel="stylesheet" type="text/css" href="style.css">
  <link rel="alternate" type="text/xml" href="legacy.xml" title="Generic XML">
  <link rel="alternate nofollow" type="application/atom+xml; charset=utf-8" href="atom.xml?v=1&amp;lang=en" title="Atom &amp; News">
  <link rel='alternate' type='application/rss+xml' href=/rss.xml title="Main RSS">
  <link rel="alternate" type="application/rss+xml" href="/rss.xml" title="Duplicate">
</head>
<body>
  <link rel="alternate" type="application/rss+xml" href="/in-body.xml">
</body>
</html>)";

    auto res = librss::discover_feeds(html, "https://example.com/index.html");
    ASSERT_TRUE(res.has_value());
    ASSERT_EQ(res->size(), 3U);

    // Explicit Atom & RSS prioritized ahead of generic text/xml, preserving relative order
    EXPECT_EQ((*res)[0].url, "https://example.com/blog/atom.xml?v=1&lang=en");
    EXPECT_EQ((*res)[0].format_hint, librss::FeedFormat::Atom1);
    EXPECT_EQ((*res)[0].mime_type, "application/atom+xml");
    EXPECT_EQ((*res)[0].title.value(), "Atom & News");

    EXPECT_EQ((*res)[1].url, "https://example.com/rss.xml");
    EXPECT_EQ((*res)[1].format_hint, librss::FeedFormat::Rss2);
    EXPECT_EQ((*res)[1].title.value(), "Main RSS");

    EXPECT_EQ((*res)[2].url, "https://example.com/blog/legacy.xml");
    EXPECT_EQ((*res)[2].format_hint, librss::FeedFormat::Unknown);
    EXPECT_EQ((*res)[2].mime_type, "text/xml");
}

TEST(DiscoveryTest, EmptyHtmlReturnsEmptyList) {
    auto res = librss::discover_feeds("", "https://example.com");
    ASSERT_TRUE(res.has_value());
    EXPECT_TRUE(res->empty());
}
