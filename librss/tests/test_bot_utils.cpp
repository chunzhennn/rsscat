#include <gtest/gtest.h>
#include <librss/librss.hpp>

TEST(BotUtilsTest, IdentityKeyPriorityAndTrackingNormalization) {
    librss::Item a{};
    a.id = "https://EXAMPLE.COM:443/post/1?utm_source=rss&id=42#top";
    a.id_is_permalink = true;

    librss::Item b{};
    b.id = "https://example.com/post/1?id=42&fbclid=xyz";
    b.id_is_permalink = true;

    EXPECT_EQ(librss::item_identity_key(a), librss::item_identity_key(b));
    EXPECT_EQ(librss::item_identity_key(a), "guid:https://example.com/post/1?id=42");

    // Disable tracking stripping -> keys differ
    librss::IdentityOptions keep_tracking{};
    keep_tracking.strip_tracking_params = false;
    EXPECT_NE(librss::item_identity_key(a, keep_tracking),
              librss::item_identity_key(b, keep_tracking));

    // Fallback to link when guid missing
    librss::Item link_only{};
    link_only.link = "http://blog.example.com:80/a?b=2&a=1&utm_medium=feed";
    EXPECT_EQ(librss::item_identity_key(link_only), "link:http://blog.example.com/a?a=1&b=2");

    // Fallback to deterministic SHA-256 hash when both guid and link missing
    librss::Item no_id{};
    no_id.title = librss::Text{"  Hello   World  ", librss::TextType::Plain};
    no_id.summary = librss::Text{"Body text", librss::TextType::Plain};
    const auto h1 = librss::item_identity_key(no_id);
    EXPECT_TRUE(h1.starts_with("hash:"));
    EXPECT_EQ(h1.size(), 5U + 64U);

    librss::Item same_no_id{};
    same_no_id.title = librss::Text{"Hello World", librss::TextType::Plain};
    same_no_id.summary = librss::Text{"Body text", librss::TextType::Plain};
    EXPECT_EQ(h1, librss::item_identity_key(same_no_id));
}

TEST(BotUtilsTest, FeedDiffAddedUpdatedRemovedAndCustomKey) {
    librss::Item i1{};
    i1.id = "1";
    i1.title = librss::Text{"Post 1", librss::TextType::Plain};
    i1.summary = librss::Text{"Old body", librss::TextType::Plain};

    librss::Item i2{};
    i2.id = "2";
    i2.title = librss::Text{"Post 2", librss::TextType::Plain};
    i2.summary = librss::Text{"Unchanged", librss::TextType::Plain};

    librss::Item i1_edited = i1;
    i1_edited.summary = librss::Text{"Edited body!", librss::TextType::Plain};

    librss::Item i3{};
    i3.id = "3";
    i3.title = librss::Text{"Post 3", librss::TextType::Plain};

    librss::Feed prev{};
    prev.items = {i1, i2};

    // Reordered, i1 edited, i3 added, i2 unchanged
    librss::Feed curr{};
    curr.items = {i3, i2, i1_edited, i3}; // duplicate i3 in curr should be deduplicated

    auto diff = librss::diff_feeds(prev, curr);
    ASSERT_EQ(diff.added.size(), 1U);
    EXPECT_EQ(diff.added[0].id.value(), "3");
    ASSERT_EQ(diff.updated.size(), 1U);
    EXPECT_EQ(diff.updated[0].previous.summary->value, "Old body");
    EXPECT_EQ(diff.updated[0].current.summary->value, "Edited body!");
    EXPECT_TRUE(diff.removed.empty());

    // Track removed when i2 drops out
    librss::Feed curr2{};
    curr2.items = {i1_edited};
    librss::DiffOptions track_opts{};
    track_opts.track_removed = true;
    auto diff2 = librss::diff_feeds(prev, curr2, track_opts);
    ASSERT_EQ(diff2.removed.size(), 1U);
    EXPECT_EQ(diff2.removed[0].id.value(), "2");

    // Custom key extractor via C++26 std::function_ref
    auto by_title = [](const librss::Item& item) {
        return item.title ? item.title->value : std::string{};
    };
    auto diff_custom = librss::diff_feeds(prev, prev, by_title);
    EXPECT_TRUE(diff_custom.empty());
}

TEST(BotUtilsTest, ContentHashIncludesCustomAttributesAndExtensions) {
    librss::Item base{};
    base.id = "1";
    base.title = librss::Text{"Post 1", librss::TextType::Plain};
    const auto h_base = librss::item_content_hash(base);

    librss::Item with_attr = base;
    with_attr.attributes.push_back(librss::ExtensionAttribute{
        .namespace_uri = "https://rsscat.buptmerak.cn/ns",
        .prefix = "rsscat",
        .name = "skip-push",
        .raw_name = "rsscat:skip-push",
        .value = "true",
    });
    const auto h_attr = librss::item_content_hash(with_attr);
    EXPECT_NE(h_base, h_attr);

    librss::Item with_ext = base;
    librss::ExtensionNode node{};
    node.namespace_uri = "https://rsscat.buptmerak.cn/ns";
    node.prefix = "rsscat";
    node.name = "skip-push";
    node.text = "true";
    with_ext.extensions.push_back(std::move(node));
    const auto h_ext = librss::item_content_hash(with_ext);
    EXPECT_NE(h_base, h_ext);
    EXPECT_NE(h_attr, h_ext);
}
