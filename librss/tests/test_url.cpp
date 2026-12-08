#include <gtest/gtest.h>
#include <librss/librss.hpp>

TEST(UrlTest, Rfc3986CanonicalExamples) {
    constexpr std::string_view base = "http://a/b/c/d;p?q";
    EXPECT_EQ(librss::resolve_url(base, "g:h"), "g:h");
    EXPECT_EQ(librss::resolve_url(base, "g"), "http://a/b/c/g");
    EXPECT_EQ(librss::resolve_url(base, "./g"), "http://a/b/c/g");
    EXPECT_EQ(librss::resolve_url(base, "g/"), "http://a/b/c/g/");
    EXPECT_EQ(librss::resolve_url(base, "/g"), "http://a/g");
    EXPECT_EQ(librss::resolve_url(base, "//g"), "http://g");
    EXPECT_EQ(librss::resolve_url(base, "?y"), "http://a/b/c/d;p?y");
    EXPECT_EQ(librss::resolve_url(base, "g?y"), "http://a/b/c/g?y");
    EXPECT_EQ(librss::resolve_url(base, "#s"), "http://a/b/c/d;p?q#s");
    EXPECT_EQ(librss::resolve_url(base, "g#s"), "http://a/b/c/g#s");
    EXPECT_EQ(librss::resolve_url(base, "."), "http://a/b/c/");
    EXPECT_EQ(librss::resolve_url(base, "./"), "http://a/b/c/");
    EXPECT_EQ(librss::resolve_url(base, ".."), "http://a/b/");
    EXPECT_EQ(librss::resolve_url(base, "../g"), "http://a/b/g");
    EXPECT_EQ(librss::resolve_url(base, "../.."), "http://a/");
    EXPECT_EQ(librss::resolve_url(base, "../../g"), "http://a/g");
    EXPECT_EQ(librss::resolve_url(base, "../../../g"), "http://a/g");
    EXPECT_EQ(librss::resolve_url(base, "/./g"), "http://a/g");
    EXPECT_EQ(librss::resolve_url(base, "/../g"), "http://a/g");
    EXPECT_EQ(librss::resolve_url(base, "mid/content=5/../6"), "http://a/b/c/mid/6");
}

TEST(UrlTest, EmptyAndAbsoluteInputs) {
    EXPECT_EQ(librss::resolve_url("", "/relative/path"), "/relative/path");
    EXPECT_EQ(librss::resolve_url("https://example.com/a/b", ""), "https://example.com/a/b");
    EXPECT_EQ(librss::resolve_url("https://example.com/a/b", "https://other.org/feed.xml"),
              "https://other.org/feed.xml");
    EXPECT_EQ(librss::resolve_url("https://example.com/a/b", "//cdn.example.com/x.png"),
              "https://cdn.example.com/x.png");
}
