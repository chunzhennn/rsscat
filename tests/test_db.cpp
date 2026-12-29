#include <common/crypto.hpp>
#include <common/time.hpp>
#include <db/database.hpp>

#include <gtest/gtest.h>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/use_future.hpp>

namespace rsscat::db {
namespace {

TEST(DatabaseTest, MultiTenantIsolationAndAdminOperations) {
  auto db_res = Database::open(":memory:");
  ASSERT_TRUE(db_res.has_value()) << db_res.error().message;
  auto db = *db_res;

  const auto now = time_util::now_epoch_sec();

  auto alice_res = db->sync([&](Repository& repo) {
    return repo.upsert_oauth_user("https://idp", "sub-alice", "alice@ex.com", "Alice", "", false, now);
  });
  ASSERT_TRUE(alice_res.has_value());
  auto bob_res = db->sync([&](Repository& repo) {
    return repo.upsert_oauth_user("https://idp", "sub-bob", "bob@ex.com", "Bob", "", true, now);
  });
  ASSERT_TRUE(bob_res.has_value());
  EXPECT_EQ(alice_res->role, UserRole::User);
  EXPECT_EQ(bob_res->role, UserRole::Admin);

  // Alice creates a webhook and a feed
  auto wh_res = db->sync([&](Repository& repo) {
    Webhook w;
    w.user_id = alice_res->id;
    w.name = "Alice Hook";
    w.url = "https://hooks.example.com/alice";
    w.body_template = R"({"title":"{{title}}"})";
    return repo.create_webhook(std::move(w));
  });
  ASSERT_TRUE(wh_res.has_value());

  auto feed_res = db->sync([&](Repository& repo) {
    Feed f;
    f.user_id = alice_res->id;
    f.webhook_id = wh_res->id;
    f.name = "Alice Blog";
    f.feed_url = "https://blog.example.com/rss.xml";
    f.interval_seconds = 600;
    return repo.create_feed(std::move(f));
  });
  ASSERT_TRUE(feed_res.has_value());

  // Bob cannot see, update, or delete Alice's webhook or feed via user-scoped methods!
  auto bob_get_wh = db->sync([&](Repository& repo) {
    return repo.get_webhook(bob_res->id, wh_res->id);
  });
  ASSERT_TRUE(bob_get_wh.has_value());
  EXPECT_FALSE(bob_get_wh->has_value());

  auto bob_get_feed = db->sync([&](Repository& repo) {
    return repo.get_feed(bob_res->id, feed_res->id);
  });
  ASSERT_TRUE(bob_get_feed.has_value());
  EXPECT_FALSE(bob_get_feed->has_value());

  auto bob_del_feed = db->sync([&](Repository& repo) {
    return repo.delete_feed(bob_res->id, feed_res->id);
  });
  ASSERT_TRUE(bob_del_feed.has_value());
  EXPECT_FALSE(*bob_del_feed);

  // Atomic seen_article + delivery outbox
  auto rec = db->sync([&](Repository& repo) {
    SeenArticle a;
    a.feed_id = feed_res->id;
    a.user_id = alice_res->id;
    a.identity_key = "guid-1";
    a.content_hash = "hash-1";
    a.article_url = "https://blog.example.com/post-1";
    a.raw_title = "Post 1";
    a.matched = true;
    a.rendered_title = "[Blog] Post 1";
    a.rendered_description = "Summary 1";
    a.first_seen_at = now;
    a.last_seen_at = now;

    Delivery d;
    d.user_id = alice_res->id;
    d.feed_id = feed_res->id;
    d.webhook_id = wh_res->id;
    d.target_url = wh_res->url;
    d.http_method = "POST";
    d.request_body = R"({"title":"[Blog] Post 1"})";
    d.next_attempt_at = now;
    d.created_at = now;
    return repo.record_article_and_enqueue_delivery(a, d);
  });
  ASSERT_TRUE(rec.has_value()) << rec.error().message;
  ASSERT_TRUE(rec->second.has_value());

  // Bob cannot see Alice's deliveries
  auto bob_deliv = db->sync([&](Repository& repo) {
    return repo.get_delivery(bob_res->id, *rec->second);
  });
  ASSERT_TRUE(bob_deliv.has_value());
  EXPECT_FALSE(bob_deliv->has_value());

  // Admin can list all users with summary counts
  auto all_users = db->sync([&](Repository& repo) {
    return repo.admin_list_users("", 50, 0, now);
  });
  ASSERT_TRUE(all_users.has_value());
  ASSERT_EQ(all_users->size(), 2U);
  EXPECT_EQ((*all_users)[0].feed_count, 1);
  EXPECT_EQ((*all_users)[0].webhook_count, 1);
  EXPECT_EQ((*all_users)[0].delivery_count, 1);

  // Session creation + deactivation revokes sessions
  const auto tok_hash = crypto::sha256_raw("raw-session-token");
  ASSERT_TRUE(db->sync([&](Repository& repo) {
    return repo.create_session(tok_hash, alice_res->id, "csrf-1", now, now + 3600);
  }).has_value());

  auto sess = db->sync([&](Repository& repo) {
    return repo.get_session_with_user(tok_hash, now);
  });
  ASSERT_TRUE(sess.has_value());
  ASSERT_TRUE(sess->has_value());
  EXPECT_EQ((*sess)->user.id, alice_res->id);

  // Deactivating Alice revokes her sessions immediately
  ASSERT_TRUE(db->sync([&](Repository& repo) {
    return repo.admin_update_user(alice_res->id, std::nullopt, false);
  }).has_value());

  auto sess_after = db->sync([&](Repository& repo) {
    return repo.get_session_with_user(tok_hash, now);
  });
  ASSERT_TRUE(sess_after.has_value());
  EXPECT_FALSE(sess_after->has_value());
}

TEST(DatabaseTest, AsyncCoroutineExecution) {
  auto db_res = Database::open(":memory:");
  ASSERT_TRUE(db_res.has_value());
  auto db = *db_res;

  boost::asio::io_context io;
  auto fut = boost::asio::co_spawn(
      io,
      [&]() -> boost::asio::awaitable<Result<void>> {
        co_return co_await db->exec([](Repository& repo) { return repo.ping(); });
      },
      boost::asio::use_future);
  io.run();
  auto r = fut.get();
  EXPECT_TRUE(r.has_value());
}

TEST(DatabaseTest, OAuthStateIsSingleUse) {
  auto db_res = Database::open(":memory:");
  ASSERT_TRUE(db_res.has_value());
  auto db = *db_res;
  const auto now = time_util::now_epoch_sec();

  OAuthState st;
  st.state_hash = crypto::sha256_raw("state-123");
  st.nonce = "nonce-123";
  st.code_verifier = "verifier-123";
  st.csrf_cookie_hash = crypto::sha256_raw("cookie-123");
  st.redirect_to = "/dashboard";
  st.expires_at = now + 600;

  ASSERT_TRUE(db->sync([&](Repository& r) { return r.save_oauth_state(st); }).has_value());

  auto c1 = db->sync([&](Repository& r) { return r.consume_oauth_state(st.state_hash, now); });
  ASSERT_TRUE(c1.has_value());
  ASSERT_TRUE(c1->has_value());
  EXPECT_EQ((*c1)->nonce, "nonce-123");

  auto c2 = db->sync([&](Repository& r) { return r.consume_oauth_state(st.state_hash, now); });
  ASSERT_TRUE(c2.has_value());
  EXPECT_FALSE(c2->has_value());
}

TEST(DatabaseTest, AppSettingsCrudAndUpsert) {
  auto db_res = Database::open(":memory:");
  ASSERT_TRUE(db_res.has_value());
  auto db = *db_res;
  const auto now = time_util::now_epoch_sec();

  auto missing = db->sync([](Repository& r) { return r.get_app_setting("llm_config"); });
  ASSERT_TRUE(missing.has_value());
  EXPECT_FALSE(missing->has_value());

  ASSERT_TRUE(
      db->sync([&](Repository& r) {
          return r.set_app_setting("llm_config", R"({"version":1})", std::nullopt, now);
        }).has_value());
  auto got = db->sync([](Repository& r) { return r.get_app_setting("llm_config"); });
  ASSERT_TRUE(got.has_value());
  ASSERT_TRUE(got->has_value());
  EXPECT_EQ(**got, R"({"version":1})");

  // Upsert overwrites cleanly
  ASSERT_TRUE(
      db->sync([&](Repository& r) {
          return r.set_app_setting("llm_config", R"({"version":2})", std::nullopt, now + 5);
        }).has_value());
  auto got2 = db->sync([](Repository& r) { return r.get_app_setting("llm_config"); });
  ASSERT_TRUE(got2.has_value());
  ASSERT_TRUE(got2->has_value());
  EXPECT_EQ(**got2, R"({"version":2})");

  ASSERT_TRUE(db->sync([](Repository& r) { return r.delete_app_setting("llm_config"); }).has_value());
  auto after_del = db->sync([](Repository& r) { return r.get_app_setting("llm_config"); });
  ASSERT_TRUE(after_del.has_value());
  EXPECT_FALSE(after_del->has_value());
}

TEST(DatabaseTest, AdminCanInspectAllFeedsAndRulesAcrossUsersAndAdmins) {
  auto db_res = Database::open(":memory:");
  ASSERT_TRUE(db_res.has_value()) << db_res.error().message;
  auto db = *db_res;
  const auto now = time_util::now_epoch_sec();

  auto alice = db->sync([&](Repository& repo) {
    return repo.upsert_oauth_user("https://idp", "sub-alice", "alice@ctf.test", "Alice", "", false, now);
  });
  auto admin1 = db->sync([&](Repository& repo) {
    return repo.upsert_oauth_user("https://idp", "sub-admin1", "captain@ctf.test", "Captain", "", true, now);
  });
  auto admin2 = db->sync([&](Repository& repo) {
    return repo.upsert_oauth_user("https://idp", "sub-admin2", "vice@ctf.test", "Vice", "", true, now);
  });
  ASSERT_TRUE(alice.has_value() && admin1.has_value() && admin2.has_value());

  auto shared_wh = db->sync([&](Repository& repo) {
    Webhook w;
    w.user_id = admin1->id;
    w.name = "战队主群";
    w.url = "https://hooks.example.com/group";
    w.body_template = R"({"title":"{{title}}"})";
    w.is_shared = true;
    w.is_default = true;
    return repo.create_webhook(std::move(w));
  });
  ASSERT_TRUE(shared_wh.has_value());

  auto f_alice = db->sync([&](Repository& repo) {
    Feed f;
    f.user_id = alice->id;
    f.webhook_id = shared_wh->id;
    f.name = "Alice Writeups";
    f.feed_url = "https://alice.example.com/atom.xml";
    f.interval_seconds = 900;
    f.filter_expr = R"(not has_tag("生活"))";
    f.title_expr = R"(`[Alice] ${title}`)";
    f.description_expr = R"(truncate(plain_content, 500))";
    return repo.create_feed(std::move(f));
  });
  auto f_admin1 = db->sync([&](Repository& repo) {
    Feed f;
    f.user_id = admin1->id;
    f.webhook_id = shared_wh->id;
    f.name = "Captain Pwn Notes";
    f.feed_url = "https://captain.example.com/rss.xml";
    f.interval_seconds = 1800;
    f.filter_expr = R"(has_tag("pwn"))";
    return repo.create_feed(std::move(f));
  });
  auto f_admin2 = db->sync([&](Repository& repo) {
    Feed f;
    f.user_id = admin2->id;
    f.name = "Vice Crypto Lab";
    f.feed_url = "https://vice.example.com/feed.xml";
    f.interval_seconds = 1800;
    f.filter_expr = R"(icontains(title, "lattice"))";
    return repo.create_feed(std::move(f));
  });
  ASSERT_TRUE(f_alice.has_value() && f_admin1.has_value() && f_admin2.has_value());

  // User-scoped list_feeds for admin1 returns ONLY admin1's own blog
  auto own_feeds = db->sync([&](Repository& repo) { return repo.list_feeds(admin1->id); });
  ASSERT_TRUE(own_feeds.has_value());
  ASSERT_EQ(own_feeds->size(), 1U);
  EXPECT_EQ((*own_feeds)[0].id, f_admin1->id);

  // Admin list returns all 3 blogs (user + both admins) with owner and channel metadata
  auto all_feeds = db->sync([&](Repository& repo) {
    return repo.admin_list_feeds(std::nullopt, "", 50, 0);
  });
  ASSERT_TRUE(all_feeds.has_value());
  ASSERT_EQ(all_feeds->size(), 3U);

  // Filter by specific admin user_id
  auto vice_feeds = db->sync([&](Repository& repo) {
    return repo.admin_list_feeds(admin2->id, "", 50, 0);
  });
  ASSERT_TRUE(vice_feeds.has_value());
  ASSERT_EQ(vice_feeds->size(), 1U);
  EXPECT_EQ((*vice_feeds)[0].feed.name, "Vice Crypto Lab");
  EXPECT_EQ((*vice_feeds)[0].owner_role, UserRole::Admin);
  EXPECT_EQ((*vice_feeds)[0].feed.filter_expr, R"(icontains(title, "lattice"))");
  EXPECT_EQ((*vice_feeds)[0].channel_name, "");

  // Search by DSL rule content
  auto by_rule = db->sync([&](Repository& repo) {
    return repo.admin_list_feeds(std::nullopt, "has_tag(\"生活\")", 50, 0);
  });
  ASSERT_TRUE(by_rule.has_value());
  ASSERT_EQ(by_rule->size(), 1U);
  EXPECT_EQ((*by_rule)[0].feed.id, f_alice->id);
  EXPECT_EQ((*by_rule)[0].owner_display_name, "Alice");
  EXPECT_EQ((*by_rule)[0].owner_role, UserRole::User);
  EXPECT_EQ((*by_rule)[0].channel_name, "战队主群");
  EXPECT_TRUE((*by_rule)[0].webhook_is_shared);

  // Admin get single feed + articles across users
  auto rec = db->sync([&](Repository& repo) {
    SeenArticle a;
    a.feed_id = f_alice->id;
    a.user_id = alice->id;
    a.identity_key = "art-1";
    a.content_hash = "h1";
    a.article_url = "https://alice.example.com/p1";
    a.raw_title = "Heap Note";
    a.matched = true;
    a.rendered_title = "[Alice] Heap Note";
    a.first_seen_at = now;
    a.last_seen_at = now;
    return repo.record_article_and_enqueue_delivery(a, std::nullopt);
  });
  ASSERT_TRUE(rec.has_value());

  auto got = db->sync([&](Repository& repo) { return repo.admin_get_feed(f_alice->id); });
  ASSERT_TRUE(got.has_value() && got->has_value());
  EXPECT_EQ((*got)->feed.title_expr, R"(`[Alice] ${title}`)");

  auto arts = db->sync([&](Repository& repo) { return repo.admin_list_feed_articles(f_alice->id); });
  ASSERT_TRUE(arts.has_value());
  ASSERT_EQ(arts->size(), 1U);
  EXPECT_EQ((*arts)[0].rendered_title, "[Alice] Heap Note");
}

TEST(DatabaseTest, MigrationV4PersistsCustomNamespacesAndArticleAttributes) {
  auto db_res = Database::open(":memory:");
  ASSERT_TRUE(db_res.has_value()) << db_res.error().message;
  auto db = *db_res;
  const auto now = time_util::now_epoch_sec();

  auto alice = db->sync([&](Repository& repo) {
    return repo.upsert_oauth_user("https://idp", "sub-ns", "ns@ex.com", "Alice", "", true, now);
  });
  ASSERT_TRUE(alice.has_value());

  auto wh = db->sync([&](Repository& repo) {
    Webhook w;
    w.user_id = alice->id;
    w.name = "Team Hook";
    w.url = "https://hooks.example.com/team";
    w.body_template = R"({"title":"{{title}}"})";
    return repo.create_webhook(std::move(w));
  });
  ASSERT_TRUE(wh.has_value());

  auto created = db->sync([&](Repository& repo) {
    Feed f;
    f.user_id = alice->id;
    f.webhook_id = wh->id;
    f.name = "Custom NS Blog";
    f.feed_url = "https://alice.example.com/atom.xml";
    f.interval_seconds = 600;
    f.next_fetch_at = now;
    f.custom_namespaces_json = R"({"rsscat":"https://rsscat.buptmerak.cn/ns"})";
    return repo.create_feed(std::move(f));
  });
  ASSERT_TRUE(created.has_value());
  EXPECT_EQ(created->custom_namespaces_json, R"({"rsscat":"https://rsscat.buptmerak.cn/ns"})");

  auto due = db->sync([&](Repository& repo) { return repo.list_due_feeds(now, 10); });
  ASSERT_TRUE(due.has_value());
  ASSERT_EQ(due->size(), 1U);
  EXPECT_EQ((*due)[0].custom_namespaces_json, R"({"rsscat":"https://rsscat.buptmerak.cn/ns"})");

  Feed updated_in = *created;
  updated_in.custom_namespaces_json = R"({"my":"https://alice.blog/ns"})";
  auto updated = db->sync([&](Repository& repo) {
    return repo.update_feed(alice->id, updated_in);
  });
  ASSERT_TRUE(updated.has_value() && updated->has_value());
  EXPECT_EQ((*updated)->custom_namespaces_json, R"({"my":"https://alice.blog/ns"})");

  auto admin_feed = db->sync([&](Repository& repo) { return repo.admin_get_feed(created->id); });
  ASSERT_TRUE(admin_feed.has_value() && admin_feed->has_value());
  EXPECT_EQ((*admin_feed)->feed.custom_namespaces_json, R"({"my":"https://alice.blog/ns"})");
  EXPECT_EQ((*admin_feed)->owner_display_name, "Alice");
  EXPECT_EQ((*admin_feed)->owner_email, "ns@ex.com");
  EXPECT_EQ((*admin_feed)->channel_name, "Team Hook");

  SeedArticleInput seed_item;
  seed_item.identity_key = "seed-1";
  seed_item.content_hash = "h-seed";
  seed_item.article_url = "https://alice.example.com/old";
  seed_item.raw_title = "Old Entry";
  seed_item.custom_attributes_json = R"({"rsscat:skip-push":"true"})";
  ASSERT_TRUE(db->sync([&](Repository& repo) {
    return repo.seed_articles_batch(created->id, alice->id, std::span(&seed_item, 1), now);
  }).has_value());

  SeenArticle art;
  art.feed_id = created->id;
  art.user_id = alice->id;
  art.identity_key = "art-2";
  art.content_hash = "h-2";
  art.article_url = "https://alice.example.com/new";
  art.raw_title = "New Entry";
  art.matched = false;
  art.first_seen_at = now + 1;
  art.last_seen_at = now + 1;
  art.custom_attributes_json = R"({"my:skip-push":"true","topic":"life"})";
  ASSERT_TRUE(db->sync([&](Repository& repo) {
    return repo.record_article_and_enqueue_delivery(art, std::nullopt);
  }).has_value());

  auto user_arts = db->sync([&](Repository& repo) {
    return repo.list_feed_articles(alice->id, created->id, 10, 0);
  });
  ASSERT_TRUE(user_arts.has_value());
  ASSERT_EQ(user_arts->size(), 2U);
  EXPECT_EQ((*user_arts)[0].custom_attributes_json, R"({"my:skip-push":"true","topic":"life"})");
  EXPECT_EQ((*user_arts)[1].custom_attributes_json, R"({"rsscat:skip-push":"true"})");

  auto admin_arts = db->sync([&](Repository& repo) {
    return repo.admin_list_feed_articles(created->id, 10, 0);
  });
  ASSERT_TRUE(admin_arts.has_value());
  ASSERT_EQ(admin_arts->size(), 2U);
  EXPECT_EQ((*admin_arts)[0].custom_attributes_json, R"({"my:skip-push":"true","topic":"life"})");
}

}  // namespace
}  // namespace rsscat::db
