#include <gtest/gtest.h>
#include <librss/librss.hpp>

#include <fstream>
#include <iterator>
#include <string>

namespace {

std::string load_fixture(const char* name) {
    const std::string path = std::string(LIBRSS_FIXTURES_DIR) + "/" + name;
    std::ifstream file(path, std::ios::binary);
    EXPECT_TRUE(file.is_open()) << "Cannot open fixture: " << path;
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

} // namespace

TEST(SerializerTest, Rss2RoundTrip) {
    const auto xml = load_fixture("rss2_rich.xml");
    librss::ParseOptions opts{};
    opts.base_url = "https://cpp.example.com/feed.xml";

    auto parsed = librss::parse(xml, opts);
    ASSERT_TRUE(parsed.has_value());

    auto serialized = librss::serialize_rss2(*parsed);
    ASSERT_TRUE(serialized.has_value()) << librss::format_error(serialized.error());

    // Reparse in Strict mode to guarantee standards-compliant XML output!
    librss::ParseOptions strict_opts{};
    strict_opts.mode = librss::ParseMode::Strict;
    auto reparsed = librss::parse(*serialized, strict_opts);
    ASSERT_TRUE(reparsed.has_value()) << librss::format_error(reparsed.error()) << "\n"
                                      << *serialized;

    EXPECT_EQ(reparsed->format, librss::FeedFormat::Rss2);
    EXPECT_EQ(reparsed->title, parsed->title);
    EXPECT_EQ(reparsed->link, parsed->link);
    EXPECT_EQ(reparsed->subtitle, parsed->subtitle);
    EXPECT_EQ(reparsed->self_link, parsed->self_link);
    EXPECT_EQ(reparsed->language, parsed->language);
    EXPECT_EQ(reparsed->ttl, parsed->ttl);
    EXPECT_EQ(reparsed->updated, parsed->updated);
    ASSERT_EQ(reparsed->items.size(), parsed->items.size());
    EXPECT_EQ(reparsed->items[0].title, parsed->items[0].title);
    EXPECT_EQ(reparsed->items[0].content, parsed->items[0].content);
    EXPECT_EQ(reparsed->items[0].id, parsed->items[0].id);
    EXPECT_EQ(reparsed->items[0].published, parsed->items[0].published);
    EXPECT_EQ(reparsed->items[0].enclosures, parsed->items[0].enclosures);
    EXPECT_EQ(reparsed->items[0].extensions, parsed->items[0].extensions);
}

TEST(SerializerTest, Atom1RoundTripIncludingXhtml) {
    const auto xml = load_fixture("atom1_rich.xml");
    auto parsed = librss::parse(xml);
    ASSERT_TRUE(parsed.has_value());

    auto serialized = librss::serialize_atom1(*parsed);
    ASSERT_TRUE(serialized.has_value()) << librss::format_error(serialized.error());

    librss::ParseOptions strict_opts{};
    strict_opts.mode = librss::ParseMode::Strict;
    auto reparsed = librss::parse(*serialized, strict_opts);
    ASSERT_TRUE(reparsed.has_value()) << librss::format_error(reparsed.error()) << "\n"
                                      << *serialized;

    EXPECT_EQ(reparsed->format, librss::FeedFormat::Atom1);
    EXPECT_EQ(reparsed->id, parsed->id);
    EXPECT_EQ(reparsed->title, parsed->title);
    EXPECT_EQ(reparsed->subtitle, parsed->subtitle);
    EXPECT_EQ(reparsed->updated, parsed->updated);
    EXPECT_EQ(reparsed->language, parsed->language);
    EXPECT_EQ(reparsed->self_link, parsed->self_link);
    EXPECT_EQ(reparsed->link, parsed->link);
    ASSERT_EQ(reparsed->items.size(), 1U);
    EXPECT_EQ(reparsed->items[0].content, parsed->items[0].content);
    EXPECT_EQ(reparsed->items[0].authors, parsed->items[0].authors);
    EXPECT_EQ(reparsed->items[0].contributors, parsed->items[0].contributors);
}

TEST(SerializerTest, CrossFormatRss2ToAtom1AndCompactMode) {
    const auto xml = load_fixture("rss2_rich.xml");
    auto parsed = librss::parse(xml);
    ASSERT_TRUE(parsed.has_value());

    librss::SerializeOptions compact{};
    compact.pretty_print = false;
    auto atom_xml = librss::serialize(*parsed, librss::FeedFormat::Atom1, compact);
    ASSERT_TRUE(atom_xml.has_value());
    EXPECT_FALSE(atom_xml->contains('\n'));

    librss::ParseOptions strict_opts{};
    strict_opts.mode = librss::ParseMode::Strict;
    auto reparsed = librss::parse(*atom_xml, strict_opts);
    ASSERT_TRUE(reparsed.has_value()) << librss::format_error(reparsed.error());
    EXPECT_EQ(reparsed->format, librss::FeedFormat::Atom1);
    EXPECT_EQ(reparsed->items.size(), parsed->items.size());

    // Unsupported target returns InvalidFormatTarget
    auto bad = librss::serialize(*parsed, librss::FeedFormat::Rss1);
    ASSERT_FALSE(bad.has_value());
    EXPECT_EQ(bad.error().code, librss::ErrorCode::InvalidFormatTarget);
}
