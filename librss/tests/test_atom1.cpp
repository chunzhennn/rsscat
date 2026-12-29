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

TEST(Atom1Test, ParsesRichAtomWithXmlBaseAndXhtml) {
    const auto xml = load_fixture("atom1_rich.xml");
    auto res = librss::parse_with_diagnostics(xml);
    ASSERT_TRUE(res.has_value()) << librss::format_error(res.error());
    EXPECT_TRUE(res->diagnostics.empty());

    const auto& feed = res->feed;
    EXPECT_EQ(feed.format, librss::FeedFormat::Atom1);
    EXPECT_EQ(feed.id.value(), "urn:uuid:60a76c80-d399-11d9-b93C-0003939e0af6");
    EXPECT_EQ(feed.title->value, "Tech Engineering Blog");
    EXPECT_EQ(feed.subtitle->type, librss::TextType::Html);
    EXPECT_EQ(feed.subtitle->value, "Deep dives into <em>systems</em>");
    EXPECT_EQ(feed.language.value(), "zh-CN");
    EXPECT_EQ(feed.self_link.value(), "https://blog.example.org/tech/atom.xml");
    EXPECT_EQ(feed.link.value(), "https://blog.example.org/tech");
    EXPECT_EQ(librss::format_timestamp_rfc3339(*feed.updated), "2026-12-02T02:20:30Z");
    EXPECT_EQ(feed.rights.value(), "CC-BY-4.0");
    EXPECT_EQ(feed.generator.value(), "CustomAtomGen 2.0");
    EXPECT_EQ(feed.image->url, "https://blog.example.org/img/logo.svg");
    EXPECT_EQ(feed.icon.value(), "https://blog.example.org/favicon.ico");
    ASSERT_EQ(feed.authors.size(), 1U);
    EXPECT_EQ(feed.authors[0].name, "Zhang Wei");
    EXPECT_EQ(feed.authors[0].email.value(), "zw@example.org");
    EXPECT_EQ(feed.authors[0].uri.value(), "https://blog.example.org/authors/zw");
    ASSERT_EQ(feed.categories.size(), 1U);
    EXPECT_EQ(feed.categories[0].term, "systems");
    EXPECT_EQ(feed.categories[0].label.value(), "Systems");

    ASSERT_EQ(feed.items.size(), 1U);
    const auto& entry = feed.items[0];
    EXPECT_EQ(entry.link.value(), "https://blog.example.org/tech/posts/2026/first.html");
    EXPECT_EQ(entry.comments_url.value(),
              "https://blog.example.org/tech/posts/2026/first.html#replies");
    ASSERT_EQ(entry.enclosures.size(), 1U);
    EXPECT_EQ(entry.enclosures[0].url, "https://cdn.example.org/slides.pdf");
    EXPECT_EQ(entry.enclosures[0].length.value(), 4096U);
    ASSERT_TRUE(entry.content.has_value());
    EXPECT_EQ(entry.content->type, librss::TextType::Xhtml);
    EXPECT_EQ(entry.content->value, "Hello <b>world</b> and <em>C++26</em>!");
    ASSERT_EQ(entry.contributors.size(), 1U);
    EXPECT_EQ(entry.contributors[0].name, "Reviewer One");
    ASSERT_EQ(entry.media.size(), 1U);
    EXPECT_EQ(entry.media[0].url, "https://blog.example.org/tech/posts/2026/thumb.png");
    EXPECT_EQ(entry.source_title.value(), "Origin Feed");
    EXPECT_EQ(entry.source_url.value(), "https://origin.example.net/");
}

TEST(Atom1Test, SupportsLegacyAtom03AndStreaming) {
    const std::string atom03 = R"(<?xml version="1.0" encoding="utf-8"?>
<feed version="0.3" xmlns="http://purl.org/atom/ns#">
  <title>Legacy Atom 0.3</title>
  <tagline>Old subtitle</tagline>
  <modified>2026-11-01T12:00:00Z</modified>
  <entry>
    <id>tag:legacy,2026:1</id>
    <title>Old Entry</title>
    <issued>2026-11-01T11:00:00Z</issued>
    <modified>2026-11-01T12:00:00Z</modified>
    <link rel="alternate" href="https://legacy.example/1"/>
  </entry>
</feed>)";

    auto parsed = librss::parse(atom03);
    ASSERT_TRUE(parsed.has_value()) << librss::format_error(parsed.error());
    EXPECT_EQ(parsed->format, librss::FeedFormat::Atom1);
    EXPECT_EQ(parsed->subtitle->value, "Old subtitle");
    ASSERT_EQ(parsed->items.size(), 1U);
    EXPECT_EQ(librss::format_timestamp_rfc3339(*parsed->items[0].published),
              "2026-11-01T11:00:00Z");

    std::size_t count = 0;
    auto meta = librss::parse_stream(atom03, [&](librss::Item&&) {
        ++count;
        return true;
    });
    ASSERT_TRUE(meta.has_value());
    EXPECT_EQ(count, 1U);
    EXPECT_EQ(meta->title->value, "Legacy Atom 0.3");
}

TEST(Atom1Test, ExternalContentSrcAndStrictValidation) {
    const std::string xml = R"(<?xml version="1.0" encoding="utf-8"?>
<feed xmlns="http://www.w3.org/2005/Atom">
  <id>urn:ext:feed</id>
  <title>External Content Feed</title>
  <updated>2026-12-02T00:00:00Z</updated>
  <entry>
    <id>urn:ext:1</id>
    <title>PDF Entry</title>
    <updated>2026-12-02T00:00:00Z</updated>
    <content type="application/pdf" src="https://files.example.org/doc.pdf"/>
  </entry>
</feed>)";

    librss::ParseOptions strict_opts{};
    strict_opts.mode = librss::ParseMode::Strict;
    auto parsed = librss::parse(xml, strict_opts);
    ASSERT_TRUE(parsed.has_value()) << librss::format_error(parsed.error());
    ASSERT_EQ(parsed->items.size(), 1U);
    ASSERT_EQ(parsed->items[0].enclosures.size(), 1U);
    EXPECT_EQ(parsed->items[0].enclosures[0].url, "https://files.example.org/doc.pdf");
    EXPECT_EQ(parsed->items[0].enclosures[0].mime_type.value(), "application/pdf");

    // Verify missing <updated> fails in Strict mode
    const std::string missing_updated = R"(<feed xmlns="http://www.w3.org/2005/Atom"><id>1</id><title>T</title></feed>)";
    auto bad = librss::parse(missing_updated, strict_opts);
    ASSERT_FALSE(bad.has_value());
    EXPECT_EQ(bad.error().code, librss::ErrorCode::MissingRequiredField);
}

TEST(Atom1Test, ParsesCustomAttributesAndExcludesStructuralXmlBaseAndVersion) {
    const auto rich_xml = load_fixture("atom1_rich.xml");
    auto rich = librss::parse(rich_xml);
    ASSERT_TRUE(rich.has_value());
    EXPECT_TRUE(rich->attributes.empty());
    ASSERT_EQ(rich->items.size(), 1U);
    EXPECT_TRUE(rich->items[0].attributes.empty());

    const std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<feed xmlns="http://www.w3.org/2005/Atom" xmlns:my="https://alice.blog/ns" my:tier="team">
  <id>urn:atom:custom</id>
  <title>Custom Atom</title>
  <updated>2026-12-02T00:00:00Z</updated>
  <entry my:skip-push="true" xml:base="posts/">
    <id>urn:atom:custom:1</id>
    <title>Draft</title>
    <updated>2026-12-02T00:00:00Z</updated>
    <my:skip-push/>
  </entry>
</feed>)";

    auto parsed = librss::parse(xml);
    ASSERT_TRUE(parsed.has_value()) << librss::format_error(parsed.error());
    ASSERT_TRUE(parsed->namespaces.contains("my"));
    EXPECT_EQ(parsed->namespaces.at("my"), "https://alice.blog/ns");
    ASSERT_EQ(parsed->attributes.size(), 1U);
    EXPECT_EQ(parsed->attributes[0].raw_name, "my:tier");
    EXPECT_EQ(parsed->attributes[0].value, "team");

    ASSERT_EQ(parsed->items.size(), 1U);
    ASSERT_EQ(parsed->items[0].attributes.size(), 1U);
    EXPECT_EQ(parsed->items[0].attributes[0].namespace_uri, "https://alice.blog/ns");
    EXPECT_EQ(parsed->items[0].attributes[0].name, "skip-push");
    EXPECT_EQ(parsed->items[0].attributes[0].value, "true");
    ASSERT_EQ(parsed->items[0].extensions.size(), 1U);
    EXPECT_EQ(parsed->items[0].extensions[0].name, "skip-push");
    EXPECT_EQ(parsed->items[0].extensions[0].text, "");
}
