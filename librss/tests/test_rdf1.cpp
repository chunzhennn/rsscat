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

TEST(Rdf1Test, ParsesAndRespectsRdfSeqOrdering) {
    const auto xml = load_fixture("rdf1_sample.xml");
    auto res = librss::parse_with_diagnostics(xml);
    ASSERT_TRUE(res.has_value()) << librss::format_error(res.error());
    EXPECT_TRUE(res->diagnostics.empty());

    const auto& feed = res->feed;
    EXPECT_EQ(feed.format, librss::FeedFormat::Rss1);
    EXPECT_EQ(feed.id.value(), "https://rdf.example.org/index.rdf");
    EXPECT_EQ(feed.title->value, "RDF Classic Feed");
    EXPECT_EQ(feed.link.value(), "https://rdf.example.org/");
    EXPECT_EQ(feed.subtitle->value, "Classic RSS 1.0 feed");
    EXPECT_EQ(feed.language.value(), "en");
    ASSERT_TRUE(feed.image.has_value());
    EXPECT_EQ(feed.image->url, "https://rdf.example.org/logo.png");
    EXPECT_EQ(feed.image->title.value(), "RDF Logo");

    // Verify rdf:Seq reordered item-second ahead of item-first!
    ASSERT_EQ(feed.items.size(), 2U);
    EXPECT_EQ(feed.items[0].id.value(), "https://rdf.example.org/item-second");
    EXPECT_EQ(feed.items[0].title->value, "Second In Document");
    ASSERT_TRUE(feed.items[0].content.has_value());
    EXPECT_EQ(feed.items[0].content->value, "<p>Rich RDF content</p>");
    ASSERT_EQ(feed.items[0].categories.size(), 1U);
    EXPECT_EQ(feed.items[0].categories[0].term, "standards");

    EXPECT_EQ(feed.items[1].id.value(), "https://rdf.example.org/item-first");
    EXPECT_EQ(feed.items[1].authors[0].name, "Author One");
}

TEST(Rdf1Test, StreamParsingWorks) {
    const auto xml = load_fixture("rdf1_sample.xml");
    std::vector<librss::Item> items;
    auto meta = librss::parse_stream(xml, [&](librss::Item&& item) {
        items.push_back(std::move(item));
        return true;
    });
    ASSERT_TRUE(meta.has_value()) << librss::format_error(meta.error());
    EXPECT_EQ(meta->format, librss::FeedFormat::Rss1);
    EXPECT_EQ(meta->title->value, "RDF Classic Feed");
    EXPECT_EQ(items.size(), 2U);
}

TEST(Rdf1Test, RetainsCustomAttributesWithoutRdfAbout) {
    const auto sample = load_fixture("rdf1_sample.xml");
    auto parsed_sample = librss::parse(sample);
    ASSERT_TRUE(parsed_sample.has_value());
    EXPECT_TRUE(parsed_sample->attributes.empty());
    ASSERT_EQ(parsed_sample->items.size(), 2U);
    EXPECT_TRUE(parsed_sample->items[0].attributes.empty());

    const std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<rdf:RDF
    xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#"
    xmlns="http://purl.org/rss/1.0/"
    xmlns:my="https://alice.blog/ns">
  <channel rdf:about="https://rdf.example.org/" my:tier="team">
    <title>RDF Custom</title>
    <link>https://rdf.example.org/</link>
    <description>Demo</description>
  </channel>
  <item rdf:about="https://rdf.example.org/1" my:skip-push="true">
    <title>Item 1</title>
    <link>https://rdf.example.org/1</link>
    <description>D1</description>
  </item>
</rdf:RDF>)";

    auto parsed = librss::parse(xml);
    ASSERT_TRUE(parsed.has_value()) << librss::format_error(parsed.error());
    ASSERT_EQ(parsed->attributes.size(), 1U);
    EXPECT_EQ(parsed->attributes[0].raw_name, "my:tier");
    ASSERT_EQ(parsed->items.size(), 1U);
    ASSERT_EQ(parsed->items[0].attributes.size(), 1U);
    EXPECT_EQ(parsed->items[0].attributes[0].raw_name, "my:skip-push");
    EXPECT_EQ(parsed->items[0].attributes[0].namespace_uri, "https://alice.blog/ns");
    EXPECT_EQ(parsed->items[0].attributes[0].value, "true");
}
