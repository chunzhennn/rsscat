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

}  // namespace
}  // namespace rsscat::db
