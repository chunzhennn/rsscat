#include <gtest/gtest.h>
#include <librss/librss.hpp>

#include <cstddef>
#include <format>
#include <string>
#include <vector>

namespace {

std::vector<std::byte> to_bytes(std::initializer_list<unsigned char> list) {
    std::vector<std::byte> out;
    out.reserve(list.size());
    for (unsigned char c : list) {
        out.push_back(static_cast<std::byte>(c));
    }
    return out;
}

} // namespace

TEST(XmlEngineTest, Utf8BomAndCrLfNormalization) {
    std::string xml = "\xEF\xBB\xBF"
                      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\r\n"
                      "<rss version=\"2.0\"><channel>\r\n"
                      "<title>Line1\r\nLine2</title>\r\n"
                      "<link>https://example.com</link>\r\n"
                      "<description>Desc</description>\r\n"
                      "</channel></rss>\r\n";
    auto res = librss::parse(xml);
    ASSERT_TRUE(res.has_value()) << librss::format_error(res.error());
    ASSERT_TRUE(res->title.has_value());
    EXPECT_EQ(res->title->value, "Line1\nLine2");
}

TEST(XmlEngineTest, Utf16LeAndBeWithSurrogateEmoji) {
    // Build UTF-16 LE BOM + minimal RSS with emoji U+1F680 (rocket: D83D DE80)
    const std::string ascii_prefix =
        "<rss version=\"2.0\"><channel><title>Go ";
    const std::string ascii_suffix =
        "</title><link>https://a.example</link><description>D</description></channel></rss>";

    auto encode_u16 = [&](bool le) {
        std::vector<std::byte> buf;
        auto push16 = [&](std::uint16_t u) {
            if (le) {
                buf.push_back(static_cast<std::byte>(u & 0xFFU));
                buf.push_back(static_cast<std::byte>((u >> 8U) & 0xFFU));
            } else {
                buf.push_back(static_cast<std::byte>((u >> 8U) & 0xFFU));
                buf.push_back(static_cast<std::byte>(u & 0xFFU));
            }
        };
        push16(0xFEFFU); // BOM
        for (char c : ascii_prefix) {
            push16(static_cast<std::uint8_t>(c));
        }
        push16(0xD83DU);
        push16(0xDE80U);
        for (char c : ascii_suffix) {
            push16(static_cast<std::uint8_t>(c));
        }
        return buf;
    };

    for (bool le : {true, false}) {
        auto bytes = encode_u16(le);
        auto res = librss::parse(bytes);
        ASSERT_TRUE(res.has_value()) << librss::format_error(res.error());
        ASSERT_TRUE(res->title.has_value());
        EXPECT_EQ(res->title->value, "Go \xF0\x9F\x9A\x80");
    }
}

TEST(XmlEngineTest, Iso8859AndWindows1252AndUnsupportedEncoding) {
    // ISO-8859-1: 0xE9 = é
    std::string latin1 =
        "<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?>"
        "<rss version=\"2.0\"><channel><title>Caf\xE9</title>"
        "<link>https://example.com</link><description>D</description></channel></rss>";
    auto res1 = librss::parse(latin1);
    ASSERT_TRUE(res1.has_value()) << librss::format_error(res1.error());
    EXPECT_EQ(res1->title->value, "Caf\xC3\xA9");

    // Windows-1252: 0x80 = € (U+20AC), 0x94 = ” (U+201D)
    std::string win1252 =
        "<?xml version=\"1.0\" encoding=\"windows-1252\"?>"
        "<rss version=\"2.0\"><channel><title>\x80" "10\x94</title>"
        "<link>https://example.com</link><description>D</description></channel></rss>";
    auto res2 = librss::parse(win1252);
    ASSERT_TRUE(res2.has_value()) << librss::format_error(res2.error());
    EXPECT_EQ(res2->title->value, "\xE2\x82\xAC" "10\xE2\x80\x9D");

    // Unsupported encoding (GBK) returns clear error
    std::string gbk =
        "<?xml version=\"1.0\" encoding=\"GBK\"?>"
        "<rss version=\"2.0\"><channel><title>Hi</title></channel></rss>";
    auto res3 = librss::parse(gbk);
    ASSERT_FALSE(res3.has_value());
    EXPECT_EQ(res3.error().code, librss::ErrorCode::UnsupportedEncoding);
}

TEST(XmlEngineTest, InvalidUtf8StrictVsLenient) {
    std::string bad_utf8 =
        "<rss version=\"2.0\"><channel><title>Bad\xFF" "Byte</title>"
        "<link>https://example.com</link><description>D</description></channel></rss>";

    librss::ParseOptions strict_opts{};
    strict_opts.mode = librss::ParseMode::Strict;
    auto strict_res = librss::parse(bad_utf8, strict_opts);
    ASSERT_FALSE(strict_res.has_value());
    EXPECT_EQ(strict_res.error().code, librss::ErrorCode::InvalidEncoding);

    auto lenient_res = librss::parse_with_diagnostics(bad_utf8);
    ASSERT_TRUE(lenient_res.has_value());
    EXPECT_EQ(lenient_res->feed.title->value, "Bad\xEF\xBF\xBD" "Byte");
    EXPECT_FALSE(lenient_res->diagnostics.empty());
}

TEST(XmlEngineTest, EntitiesAndBareAmpersandAndUndeclaredPrefixes) {
    const std::string sloppy = R"(
<rss version="2.0">
  <channel>
    <title>R&D &mdash; C++&nbsp;News &#x1F525;</title>
    <link>https://example.com/?a=1&b=2</link>
    <description>AT&T &amp; Friends</description>
    <item>
      <title>Item 1</title>
      <dc:creator>Undeclared DC</dc:creator>
      <content:encoded><![CDATA[<b>Bold</b>]]></content:encoded>
    </item>
  </channel>
</rss>)";

    // Strict rejects bare '&', HTML entities, and undeclared prefixes
    librss::ParseOptions strict_opts{};
    strict_opts.mode = librss::ParseMode::Strict;
    EXPECT_FALSE(librss::parse(sloppy, strict_opts).has_value());

    // Lenient recovers gracefully with diagnostics
    auto out = librss::parse_with_diagnostics(sloppy);
    ASSERT_TRUE(out.has_value()) << librss::format_error(out.error());
    EXPECT_FALSE(out->diagnostics.empty());
    EXPECT_EQ(out->feed.title->value, "R&D \xE2\x80\x94 C++\xC2\xA0News \xF0\x9F\x94\xA5");
    EXPECT_EQ(out->feed.link.value(), "https://example.com/?a=1&b=2");
    EXPECT_EQ(out->feed.subtitle->value, "AT&T & Friends");
    ASSERT_EQ(out->feed.items.size(), 1U);
    ASSERT_EQ(out->feed.items[0].authors.size(), 1U);
    EXPECT_EQ(out->feed.items[0].authors[0].name, "Undeclared DC");
    ASSERT_TRUE(out->feed.items[0].content.has_value());
    EXPECT_EQ(out->feed.items[0].content->value, "<b>Bold</b>");
}

TEST(XmlEngineTest, StdFormattersWork) {
    librss::Error err{
        librss::ErrorCode::MalformedXml, "bad tag", librss::SourceLocation{3, 12, 45}};
    EXPECT_EQ(std::format("{}", err), "[MalformedXml at 3:12] bad tag");
    EXPECT_EQ(std::format("{}", librss::FeedFormat::Atom1), "Atom 1.0");

    librss::Diagnostic diag{librss::DiagnosticSeverity::Warning, "recovered", std::nullopt};
    EXPECT_EQ(std::format("{}", diag), "[warning] recovered");
}

TEST(XmlEngineTest, EmptyByteSpanRejected) {
    auto empty = to_bytes({});
    auto res = librss::parse(empty);
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().code, librss::ErrorCode::EmptyInput);
}
