#pragma once

#include <common/error.hpp>
#include <db/models.hpp>
#include <db/sqlite_conn.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rsscat::db {

struct SeedArticleInput {
  std::string identity_key;
  std::string content_hash;
  std::string article_url;
  std::string raw_title;
  std::optional<std::int64_t> published_at;
  std::string custom_attributes_json = "{}";
};

class Repository {
 public:
  explicit Repository(SqliteConn& conn) : conn_(conn) {}

  // --- Users & Auth ---
  Result<User> upsert_oauth_user(std::string_view issuer, std::string_view subject,
                                 std::string_view email, std::string_view display_name,
                                 std::string_view avatar_url, bool sso_is_admin,
                                 std::int64_t now);
  Result<std::optional<User>> get_user_by_id(std::int64_t user_id);

  Result<void> create_session(std::span<const std::uint8_t> token_hash, std::int64_t user_id,
                              std::string_view csrf_token, std::int64_t now,
                              std::int64_t expires_at);
  Result<std::optional<SessionWithUser>> get_session_with_user(
      std::span<const std::uint8_t> token_hash, std::int64_t now);
  Result<void> delete_session(std::span<const std::uint8_t> token_hash);
  Result<void> delete_user_sessions(std::int64_t user_id);

  Result<void> save_oauth_state(const OAuthState& state);
  Result<std::optional<OAuthState>> consume_oauth_state(std::span<const std::uint8_t> state_hash,
                                                        std::int64_t now);

  // --- Webhooks (strictly scoped by user_id, plus admin-managed shared channels) ---
  Result<std::int64_t> count_user_webhooks(std::int64_t user_id);
  Result<std::vector<Webhook>> list_webhooks(std::int64_t user_id, int limit = 100, int offset = 0);
  Result<std::vector<Webhook>> admin_list_webhooks(std::int64_t admin_user_id, int limit = 100,
                                                   int offset = 0);
  Result<std::vector<Webhook>> list_shared_webhooks(bool enabled_only = true);
  Result<std::optional<Webhook>> get_default_shared_webhook();
  Result<std::optional<Webhook>> get_webhook(std::int64_t user_id, std::int64_t webhook_id);
  Result<std::optional<Webhook>> get_accessible_webhook(std::int64_t user_id,
                                                        std::int64_t webhook_id);
  Result<Webhook> create_webhook(Webhook webhook);
  Result<std::optional<Webhook>> update_webhook(std::int64_t user_id, const Webhook& webhook,
                                                bool allow_shared = false);
  Result<bool> delete_webhook(std::int64_t user_id, std::int64_t webhook_id,
                              bool allow_shared = false);

  // --- Feeds (strictly scoped by user_id) ---
  Result<std::int64_t> count_user_feeds(std::int64_t user_id);
  Result<std::vector<Feed>> list_feeds(std::int64_t user_id, int limit = 100, int offset = 0);
  Result<std::optional<Feed>> get_feed(std::int64_t user_id, std::int64_t feed_id);
  Result<Feed> create_feed(Feed feed);
  Result<std::optional<Feed>> update_feed(std::int64_t user_id, const Feed& feed);
  Result<bool> delete_feed(std::int64_t user_id, std::int64_t feed_id);
  Result<bool> schedule_feed_now(std::int64_t user_id, std::int64_t feed_id, std::int64_t now);

  // --- Poller internal ---
  Result<std::vector<Feed>> list_due_feeds(std::int64_t now, int limit);
  Result<std::optional<Feed>> get_feed_internal(std::int64_t feed_id);
  Result<void> update_feed_fetch_success(std::int64_t feed_id, std::string_view etag,
                                         std::string_view last_modified, bool is_seeded,
                                         std::int64_t next_fetch_at, std::int64_t now);
  Result<void> update_feed_fetch_failure(std::int64_t feed_id, std::string_view error_msg,
                                         std::int64_t consecutive_failures,
                                         std::int64_t next_fetch_at, std::int64_t now);

  // --- Seen Articles & Delivery Outbox ---
  Result<std::unordered_map<std::string, std::string>> get_seen_hashes_for_feed(
      std::int64_t feed_id);
  Result<void> seed_articles_batch(std::int64_t feed_id, std::int64_t user_id,
                                   std::span<const SeedArticleInput> items, std::int64_t now);
  Result<std::pair<std::int64_t, std::optional<std::int64_t>>> record_article_and_enqueue_delivery(
      const SeenArticle& article, const std::optional<Delivery>& delivery);
  Result<std::vector<SeenArticle>> list_feed_articles(std::int64_t user_id, std::int64_t feed_id,
                                                      int limit = 50, int offset = 0);

  // --- Deliveries ---
  Result<std::vector<Delivery>> list_deliveries(std::int64_t user_id,
                                                std::optional<std::int64_t> feed_id,
                                                std::optional<std::int64_t> webhook_id,
                                                std::optional<std::string> status,
                                                int limit = 50, int offset = 0);
  Result<std::optional<Delivery>> get_delivery(std::int64_t user_id, std::int64_t delivery_id);
  Result<bool> retry_delivery(std::int64_t user_id, std::int64_t delivery_id, std::int64_t now);
  Result<std::vector<Delivery>> list_due_deliveries(std::int64_t now, int limit);
  Result<void> mark_delivery_succeeded(std::int64_t delivery_id, int http_status, std::int64_t now);
  Result<void> mark_delivery_attempt_failed(std::int64_t delivery_id,
                                            std::optional<int> http_status,
                                            std::string_view error_msg,
                                            std::optional<std::int64_t> next_attempt_at,
                                            bool permanent_failure, std::int64_t now);

  // --- LLM Usage ---
  Result<void> record_llm_usage(const LlmUsageRecord& record);
  Result<std::int64_t> count_user_llm_calls_since(std::int64_t user_id, std::int64_t since_epoch);

  // --- Admin & Audit ---
  Result<std::vector<UserAdminSummary>> admin_list_users(std::string_view search, int limit = 50,
                                                         int offset = 0, std::int64_t now = 0);
  Result<std::optional<UserAdminSummary>> admin_get_user(std::int64_t user_id, std::int64_t now);
  Result<std::optional<User>> admin_update_user(std::int64_t user_id,
                                                std::optional<UserRole> role,
                                                std::optional<bool> is_active);
  Result<std::vector<AdminFeedSummary>> admin_list_feeds(std::optional<std::int64_t> user_id,
                                                         std::string_view search, int limit = 100,
                                                         int offset = 0);
  Result<std::optional<AdminFeedSummary>> admin_get_feed(std::int64_t feed_id);
  Result<std::vector<SeenArticle>> admin_list_feed_articles(std::int64_t feed_id, int limit = 50,
                                                            int offset = 0);
  Result<GlobalStats> admin_get_global_stats(std::int64_t now);
  Result<void> insert_audit_log(const AuditLog& log);
  Result<std::vector<AuditLog>> admin_list_audit_logs(int limit = 100, int offset = 0);

  // --- Application Settings (persisted admin config) ---
  Result<std::optional<std::string>> get_app_setting(std::string_view key);
  Result<void> set_app_setting(std::string_view key, std::string_view value_json,
                               std::optional<std::int64_t> updated_by, std::int64_t now);
  Result<void> delete_app_setting(std::string_view key);

  // --- Maintenance ---
  Result<void> cleanup_expired(std::int64_t now, std::int64_t delivery_retention_days);

  // --- Health ---
  Result<void> ping();

 private:
  SqliteConn& conn_;
};

}  // namespace rsscat::db
