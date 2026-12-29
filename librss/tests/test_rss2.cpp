#include <gtest/gtest.h>
#include <librss/librss.hpp>

#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

std::string load_fixture(const char* name) {
    const std::string path = std::string(LIBRSS_FIXTURES_DIR) + "/" + name;
    std::ifstream file(path, std::ios::binary);
    EXPECT_TRUE(file.is_open()) << "Cannot open fixture: " << path;
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

} // namespace

TEST(Rss2Test, ParsesRichFixtureWithExtensions) {
    const auto xml = load_fixture("rss2_rich.xml");
    librss::ParseOptions opts{};
    opts.base_url = "https://cpp.example.com/feed.xml";

    auto res = librss::parse_with_diagnostics(xml, opts);
    ASSERT_TRUE(res.has_value()) << librss::format_error(res.error());
    EXPECT_TRUE(res->diagnostics.empty());

    const auto& feed = res->feed;
    EXPECT_EQ(feed.format, librss::FeedFormat::Rss2);
    EXPECT_EQ(feed.title->value, "Modern C++ Weekly");
    EXPECT_EQ(feed.link.value(), "https://cpp.example.com/");
    EXPECT_EQ(feed.subtitle->value, "News & insights on C++26");
    EXPECT_EQ(feed.self_link.value(), "https://cpp.example.com/feed.xml");
    EXPECT_EQ(feed.language.value(), "en-us");
    EXPECT_EQ(feed.rights.value(), "Copyright 2026 Cpp Example");
    EXPECT_EQ(feed.generator.value(), "librss-test-gen");
    ASSERT_TRUE(feed.ttl.has_value());
    EXPECT_EQ(*feed.ttl, std::chrono::minutes{30});
    ASSERT_TRUE(feed.updated.has_value());
    EXPECT_EQ(librss::format_timestamp_rfc3339(*feed.updated), "2026-12-02T12:00:00Z");

    ASSERT_EQ(feed.authors.size(), 1U);
    EXPECT_EQ(feed.authors[0].name, "Jane Editor");
    EXPECT_EQ(feed.authors[0].email.value(), "editor@example.com");

    ASSERT_TRUE(feed.image.has_value());
    EXPECT_EQ(feed.image->url, "https://cpp.example.com/assets/logo.png");
    EXPECT_EQ(feed.image->width.value(), 128U);
    EXPECT_EQ(feed.image->height.value(), 64U);

    // Custom extension preserved
    ASSERT_EQ(feed.extensions.size(), 1U);
    EXPECT_EQ(feed.extensions[0].name, "tier");
    EXPECT_EQ(feed.extensions[0].text, "featured");
    EXPECT_EQ(feed.extensions[0].attributes.at("priority"), "high");

    ASSERT_EQ(feed.items.size(), 2U);

    const auto& i0 = feed.items[0];
    EXPECT_EQ(i0.title->value, "GCC 16 & C++26 Highlights");
    EXPECT_EQ(i0.link.value(), "https://cpp.example.com/posts/gcc16-cpp26");
    EXPECT_EQ(i0.summary->type, librss::TextType::Html);
    ASSERT_TRUE(i0.content.has_value());
    EXPECT_EQ(i0.content->value, "<article><h1>Full Post</h1><p>Raw < & > inside CDATA</p></article>");
    ASSERT_NE(i0.best_content(), nullptr);
    EXPECT_EQ(i0.best_content()->value, i0.content->value);
    EXPECT_TRUE(i0.id_is_permalink);
    EXPECT_EQ(i0.id.value(), "https://cpp.example.com/posts/gcc16-cpp26");
    EXPECT_EQ(librss::format_timestamp_rfc3339(*i0.published), "2026-12-01T10:30:00Z");
    ASSERT_EQ(i0.authors.size(), 1U);
    EXPECT_EQ(i0.authors[0].name, "Alice Dev");
    EXPECT_EQ(i0.comments_url.value(), "https://cpp.example.com/posts/gcc16-cpp26#comments");
    ASSERT_EQ(i0.enclosures.size(), 1U);
    EXPECT_EQ(i0.enclosures[0].url, "https://cdn.example.com/ep1.mp3");
    EXPECT_EQ(i0.enclosures[0].length.value(), 1234567U);
    EXPECT_EQ(i0.enclosures[0].mime_type.value(), "audio/mpeg");
    ASSERT_EQ(i0.media.size(), 2U); // itunes:duration on enclosure + media:content
    EXPECT_EQ(i0.media[0].duration.value(), std::chrono::seconds{3723});
    EXPECT_EQ(i0.media[1].url, "https://cdn.example.com/cover.jpg");
    EXPECT_EQ(i0.media[1].title.value(), "Cover Image");
    ASSERT_EQ(i0.media[1].thumbnails.size(), 1U);
    EXPECT_EQ(i0.media[1].thumbnails[0].url, "https://cpp.example.com/thumbs/cover-sm.jpg");
    EXPECT_EQ(i0.source_title.value(), "Upstream News");
    EXPECT_EQ(i0.source_url.value(), "https://upstream.example.com/rss");
    ASSERT_EQ(i0.extensions.size(), 1U);
    EXPECT_EQ(i0.extensions[0].name, "score");
    EXPECT_EQ(i0.extensions[0].text, "98");

    const auto& i1 = feed.items[1];
    EXPECT_FALSE(i1.id_is_permalink);
    EXPECT_EQ(i1.id.value(), "post-zero-dep-002");
    EXPECT_EQ(i1.authors[0].name, "Bob Builder");
    EXPECT_EQ(i1.authors[0].email.value(), "bob@example.com");
    ASSERT_EQ(i1.media.size(), 1U);
    EXPECT_EQ(i1.media[0].url, "https://cdn.example.com/demo.mp4");
    EXPECT_EQ(i1.media[0].title.value(), "Demo Video");
    EXPECT_EQ(i1.media[0].description.value(), "Walkthrough clip");
    EXPECT_EQ(i1.media[0].duration.value(), std::chrono::seconds{95});
    ASSERT_EQ(i1.media[0].thumbnails.size(), 1U);
}

TEST(Rss2Test, StreamParsingAndEarlyStop) {
    const auto xml = load_fixture("rss2_rich.xml");
    librss::ParseOptions opts{};
    opts.base_url = "https://cpp.example.com/feed.xml";

    auto full = librss::parse(xml, opts);
    ASSERT_TRUE(full.has_value());

    std::vector<librss::Item> streamed_all;
    auto meta_all = librss::parse_stream(
        xml,
        [&](librss::Item&& item) {
            streamed_all.push_back(std::move(item));
            return true;
        },
        opts);
    ASSERT_TRUE(meta_all.has_value()) << librss::format_error(meta_all.error());
    EXPECT_EQ(*meta_all, static_cast<const librss::FeedMetadata&>(*full));
    EXPECT_EQ(streamed_all, full->items);

    // Early stop after 1 item
    std::vector<librss::Item> first_only;
    auto meta_early = librss::parse_stream(
        xml,
        [&](librss::Item&& item) {
            first_only.push_back(std::move(item));
            return false;
        },
        opts);
    ASSERT_TRUE(meta_early.has_value());
    EXPECT_EQ(first_only.size(), 1U);
    EXPECT_EQ(first_only[0], full->items[0]);
}

TEST(Rss2Test, StrictModeRequiresChannelFields) {
    const std::string incomplete = "<rss version=\"2.0\"><channel><title>Only Title</title></channel></rss>";
    librss::ParseOptions strict_opts{};
    strict_opts.mode = librss::ParseMode::Strict;
    auto strict_res = librss::parse(incomplete, strict_opts);
    ASSERT_FALSE(strict_res.has_value());
    EXPECT_EQ(strict_res.error().code, librss::ErrorCode::MissingRequiredField);

    auto lenient_res = librss::parse_with_diagnostics(incomplete);
    ASSERT_TRUE(lenient_res.has_value());
    EXPECT_FALSE(lenient_res->diagnostics.empty());
}

template <typename T>
concept CanParseInput = requires(T input) { librss::parse(input); };

TEST(Rss2Test, Cpp26ApiErgonomicsCallbacksAndDeletedNullptr) {
    // Verify parse(nullptr) is deleted at compile time while valid inputs are accepted
    static_assert(!CanParseInput<std::nullptr_t>);
    static_assert(CanParseInput<std::string_view>);
    static_assert(CanParseInput<std::span<const std::byte>>);

    // Verify deducing-this best_content works for both mutable and const Item
    librss::Item item{};
    item.summary = librss::Text{"summary text", librss::TextType::Plain};
    auto* mut_body = item.best_content();
    ASSERT_NE(mut_body, nullptr);
    EXPECT_EQ(mut_body->value, "summary text");
    mut_body->value = "mutated summary";
    const librss::Item& citem = item;
    const auto* const_body = citem.best_content();
    ASSERT_NE(const_body, nullptr);
    EXPECT_EQ(const_body->value, "mutated summary");

    // Verify direct DiagnosticCallback (std::function_ref) overload on parse and parse_stream
    const std::string sloppy = R"(<rss version="2.0"><channel><title>A&B</title></channel></rss>)";
    std::size_t diag_count = 0;
    auto res = librss::parse(sloppy, [&](const librss::Diagnostic&) { ++diag_count; });
    ASSERT_TRUE(res.has_value());
    EXPECT_GT(diag_count, 0U);

    std::size_t stream_diag_count = 0;
    auto sres = librss::parse_stream(
        sloppy,
        [](librss::Item&&) { return true; },
        [&](const librss::Diagnostic&) { ++stream_diag_count; });
    ASSERT_TRUE(sres.has_value());
    EXPECT_GT(stream_diag_count, 0U);
}

TEST(Rss2Test, ParsesCustomNamespacesAndAttributesWithStreamParity) {
    const std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<rss version="2.0" xmlns:rsscat="https://rsscat.buptmerak.cn/ns">
  <channel rsscat:tier="pro" xmlns:chan="https://chan.example/ns" chan:region="cn">
    <title>Custom NS RSS</title>
    <link>https://example.org/</link>
    <description>Demo</description>
    <item rsscat:skip-push="true" skip-push="1">
      <title>Filtered Post</title>
      <link>https://example.org/1</link>
      <rsscat:meta rsscat:level="draft"/>
    </item>
  </channel>
</rss>)";

    auto full = librss::parse(xml);
    ASSERT_TRUE(full.has_value()) << librss::format_error(full.error());
    ASSERT_TRUE(full->namespaces.contains("rsscat"));
    EXPECT_EQ(full->namespaces.at("rsscat"), "https://rsscat.buptmerak.cn/ns");
    ASSERT_TRUE(full->namespaces.contains("chan"));
    EXPECT_EQ(full->namespaces.at("chan"), "https://chan.example/ns");
    ASSERT_EQ(full->attributes.size(), 2U);
    EXPECT_EQ(full->attributes[0].raw_name, "rsscat:tier");
    EXPECT_EQ(full->attributes[0].namespace_uri, "https://rsscat.buptmerak.cn/ns");
    EXPECT_EQ(full->attributes[0].value, "pro");
    EXPECT_EQ(full->attributes[1].raw_name, "chan:region");
    EXPECT_EQ(full->attributes[1].value, "cn");

    ASSERT_EQ(full->items.size(), 1U);
    ASSERT_EQ(full->items[0].attributes.size(), 2U);
    EXPECT_EQ(full->items[0].attributes[0].raw_name, "rsscat:skip-push");
    EXPECT_EQ(full->items[0].attributes[0].namespace_uri, "https://rsscat.buptmerak.cn/ns");
    EXPECT_EQ(full->items[0].attributes[0].value, "true");
    EXPECT_EQ(full->items[0].attributes[1].raw_name, "skip-push");
    EXPECT_EQ(full->items[0].attributes[1].namespace_uri, "");
    EXPECT_EQ(full->items[0].attributes[1].value, "1");
    ASSERT_EQ(full->items[0].extensions.size(), 1U);
    ASSERT_EQ(full->items[0].extensions[0].ns_attributes.size(), 1U);
    EXPECT_EQ(full->items[0].extensions[0].ns_attributes[0].namespace_uri, "https://rsscat.buptmerak.cn/ns");
    EXPECT_EQ(full->items[0].extensions[0].ns_attributes[0].name, "level");
    EXPECT_EQ(full->items[0].extensions[0].ns_attributes[0].value, "draft");

    std::vector<librss::Item> streamed;
    auto meta = librss::parse_stream(xml, [&](librss::Item&& item) {
        streamed.push_back(std::move(item));
        return true;
    });
    ASSERT_TRUE(meta.has_value()) << librss::format_error(meta.error());
    EXPECT_EQ(*meta, static_cast<const librss::FeedMetadata&>(*full));
    EXPECT_EQ(streamed, full->items);
}

TEST(Rss2Test, LenientModePreservesUndeclaredPrefixAttributes) {
    const std::string xml = R"(<rss version="2.0">
  <channel>
    <title>Undeclared NS</title>
    <link>https://example.org/</link>
    <description>Demo</description>
    <item custom:skip-push="true">
      <title>Post</title>
      <link>https://example.org/p1</link>
    </item>
  </channel>
</rss>)";

    librss::ParseOptions lenient{};
    lenient.mode = librss::ParseMode::Lenient;
    auto res = librss::parse(xml, lenient);
    ASSERT_TRUE(res.has_value()) << librss::format_error(res.error());
    ASSERT_EQ(res->items.size(), 1U);
    ASSERT_EQ(res->items[0].attributes.size(), 1U);
    EXPECT_EQ(res->items[0].attributes[0].prefix, "custom");
    EXPECT_EQ(res->items[0].attributes[0].name, "skip-push");
    EXPECT_EQ(res->items[0].attributes[0].namespace_uri, "");
    EXPECT_EQ(res->items[0].attributes[0].value, "true");
}
