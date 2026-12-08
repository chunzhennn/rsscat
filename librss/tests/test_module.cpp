#include <cassert>
#include <print>
#include <string>

import librss;

int main() {
    assert(librss::version().major == 0U);
    assert(librss::version_string() == "0.1.0");

    const std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<rss version="2.0">
  <channel>
    <title>Module Test Feed</title>
    <link>https://module.example.com/</link>
    <description>Testing C++26 module import librss;</description>
    <item>
      <title>Module Item</title>
      <link>https://module.example.com/1</link>
      <guid>mod-1</guid>
    </item>
  </channel>
</rss>)";

    auto parsed = librss::parse(xml);
    assert(parsed.has_value());
    assert(parsed->format == librss::FeedFormat::Rss2);
    assert(parsed->items.size() == 1U);

    auto atom = librss::serialize_atom1(*parsed);
    assert(atom.has_value());

    auto reparsed = librss::parse(*atom);
    assert(reparsed.has_value());
    assert(reparsed->format == librss::FeedFormat::Atom1);

    auto diff = librss::diff_feeds(*parsed, *parsed);
    assert(diff.empty());

    auto discovered = librss::discover_feeds(
        "<head><link rel=\"alternate\" type=\"application/rss+xml\" href=\"/feed.xml\"></head>",
        "https://module.example.com/");
    assert(discovered.has_value() && discovered->size() == 1U);

    std::println("C++26 module import librss; smoke test PASSED ({})",
                 librss::to_string(parsed->format));
    return 0;
}
