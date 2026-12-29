#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace rsscat::db {

enum class UserRole {
  User,
  Admin,
};

[[nodiscard]] constexpr std::string_view to_string(UserRole r) noexcept {
  return r == UserRole::Admin ? "admin" : "user";
}

[[nodiscard]] inline UserRole user_role_from_string(std::string_view s) noexcept {
  return s == "admin" ? UserRole::Admin : UserRole::User;
}

struct User {
  std::int64_t id = 0;
  std::string issuer;
  std::string subject;
  std::string email;
  std::string display_name;
  std::string avatar_url;
  UserRole role = UserRole::User;
  bool is_active = true;
  std::int64_t created_at = 0;
  std::int64_t last_login_at = 0;
};

struct UserAdminSummary {
  User user;
  std::int64_t feed_count = 0;
  std::int64_t webhook_count = 0;
  std::int64_t delivery_count = 0;
  std::int64_t llm_calls_24h = 0;
};

struct Session {
  std::vector<std::uint8_t> token_hash;
  std::int64_t user_id = 0;
  std::string csrf_token;
  std::int64_t created_at = 0;
  std::int64_t expires_at = 0;
  std::int64_t last_seen_at = 0;
};

struct SessionWithUser {
  Session session;
  User user;
};

struct OAuthState {
  std::vector<std::uint8_t> state_hash;
  std::string nonce;
  std::string code_verifier;
  std::vector<std::uint8_t> csrf_cookie_hash;
  std::string redirect_to;
  std::int64_t expires_at = 0;
};

struct Webhook {
  std::int64_t id = 0;
  std::int64_t user_id = 0;
  std::string name;
  std::string url;
  std::string http_method = "POST";
  std::string headers_json = "{}";
  std::string body_template;
  std::string signing_secret;
  std::int64_t timeout_ms = 10000;
  bool is_enabled = true;
  bool is_shared = false;
  bool is_default = false;
  std::int64_t created_at = 0;
  std::int64_t updated_at = 0;
};

struct Feed {
  std::int64_t id = 0;
  std::int64_t user_id = 0;
  std::optional<std::int64_t> webhook_id;
  std::string name;
  std::string feed_url;
  std::string site_url;
  std::int64_t interval_seconds = 1800;
  bool is_enabled = true;
  bool skip_initial_items = true;
  bool notify_on_update = false;
  std::string filter_expr;
  std::string title_expr;
  std::string description_expr;
  std::string custom_namespaces_json = "{}";
  std::string etag;
  std::string last_modified;
  bool is_seeded = false;
  std::int64_t next_fetch_at = 0;
  std::optional<std::int64_t> last_fetch_at;
  std::optional<std::int64_t> last_success_at;
  std::string last_error;
  std::int64_t consecutive_failures = 0;
  std::int64_t created_at = 0;
  std::int64_t updated_at = 0;
};

struct AdminFeedSummary {
  Feed feed;
  std::string owner_display_name;
  std::string owner_email;
  std::string owner_subject;
  std::string owner_avatar_url;
  UserRole owner_role = UserRole::User;
  bool owner_is_active = true;
  std::string channel_name;
  bool webhook_is_shared = false;
};

struct SeenArticle {
  std::int64_t id = 0;
  std::int64_t feed_id = 0;
  std::int64_t user_id = 0;
  std::string identity_key;
  std::string content_hash;
  std::string article_url;
  std::string raw_title;
  std::optional<std::int64_t> published_at;
  bool matched = false;
  std::string rendered_title;
  std::string rendered_description;
  std::string eval_error;
  std::int64_t first_seen_at = 0;
  std::int64_t last_seen_at = 0;
  std::string custom_attributes_json = "{}";
};

struct Delivery {
  std::int64_t id = 0;
  std::int64_t user_id = 0;
  std::int64_t feed_id = 0;
  std::optional<std::int64_t> article_id;
  std::optional<std::int64_t> webhook_id;
  std::string target_url;
  std::string http_method = "POST";
  std::string request_headers_json = "{}";
  std::string request_body;
  std::string signing_secret;
  std::int64_t timeout_ms = 10000;
  std::string status = "pending";  // pending | retrying | succeeded | failed
  int attempt_count = 0;
  int max_attempts = 5;
  std::int64_t next_attempt_at = 0;
  std::optional<int> last_http_status;
  std::string last_error;
  std::int64_t created_at = 0;
  std::optional<std::int64_t> completed_at;
  // Joined display metadata (populated on read queries)
  std::string article_title;
  std::string article_url;
  std::string channel_name;
  bool webhook_is_shared = false;
};

struct LlmUsageRecord {
  std::int64_t id = 0;
  std::int64_t user_id = 0;
  std::optional<std::int64_t> feed_id;
  std::string preset_name;
  std::string model;
  std::int64_t prompt_tokens = 0;
  std::int64_t completion_tokens = 0;
  std::int64_t latency_ms = 0;
  bool succeeded = true;
  std::string error_message;
  std::int64_t created_at = 0;
};

struct AuditLog {
  std::int64_t id = 0;
  std::optional<std::int64_t> actor_user_id;
  std::string action;
  std::string target_type;
  std::string target_id;
  std::string detail_json = "{}";
  std::int64_t created_at = 0;
};

struct GlobalStats {
  std::int64_t total_users = 0;
  std::int64_t active_users = 0;
  std::int64_t total_feeds = 0;
  std::int64_t enabled_feeds = 0;
  std::int64_t failing_feeds = 0;
  std::int64_t total_webhooks = 0;
  std::int64_t pending_deliveries = 0;
  std::int64_t failed_deliveries_24h = 0;
  std::int64_t succeeded_deliveries_24h = 0;
  std::int64_t llm_calls_24h = 0;
  std::int64_t llm_errors_24h = 0;
};

}  // namespace rsscat::db
