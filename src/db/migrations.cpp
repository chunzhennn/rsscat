#include <db/migrations.hpp>

#include <common/time.hpp>

#include <string_view>
#include <vector>

namespace rsscat::db {

namespace {

struct Migration {
  int version;
  std::string_view sql;
};

constexpr std::string_view kMigrationV1 = R"SQL(
CREATE TABLE IF NOT EXISTS users (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  issuer TEXT NOT NULL,
  subject TEXT NOT NULL,
  email TEXT NOT NULL DEFAULT '',
  display_name TEXT NOT NULL DEFAULT '',
  avatar_url TEXT NOT NULL DEFAULT '',
  role TEXT NOT NULL DEFAULT 'user' CHECK(role IN ('user', 'admin')),
  is_active INTEGER NOT NULL DEFAULT 1,
  created_at INTEGER NOT NULL,
  last_login_at INTEGER NOT NULL,
  UNIQUE(issuer, subject)
);

CREATE TABLE IF NOT EXISTS sessions (
  token_hash BLOB PRIMARY KEY,
  user_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
  csrf_token TEXT NOT NULL,
  created_at INTEGER NOT NULL,
  expires_at INTEGER NOT NULL,
  last_seen_at INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_sessions_user_id ON sessions(user_id);
CREATE INDEX IF NOT EXISTS idx_sessions_expires_at ON sessions(expires_at);

CREATE TABLE IF NOT EXISTS oauth_states (
  state_hash BLOB PRIMARY KEY,
  nonce TEXT NOT NULL,
  code_verifier TEXT NOT NULL,
  csrf_cookie_hash BLOB NOT NULL,
  redirect_to TEXT NOT NULL DEFAULT '/',
  expires_at INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_oauth_states_expires_at ON oauth_states(expires_at);

CREATE TABLE IF NOT EXISTS webhooks (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  user_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
  name TEXT NOT NULL,
  url TEXT NOT NULL,
  http_method TEXT NOT NULL DEFAULT 'POST' CHECK(http_method IN ('POST', 'PUT')),
  headers_json TEXT NOT NULL DEFAULT '{}',
  body_template TEXT NOT NULL,
  signing_secret TEXT NOT NULL DEFAULT '',
  timeout_ms INTEGER NOT NULL DEFAULT 10000,
  is_enabled INTEGER NOT NULL DEFAULT 1,
  created_at INTEGER NOT NULL,
  updated_at INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_webhooks_user_id ON webhooks(user_id);

CREATE TABLE IF NOT EXISTS feeds (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  user_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
  webhook_id INTEGER REFERENCES webhooks(id) ON DELETE SET NULL,
  name TEXT NOT NULL,
  feed_url TEXT NOT NULL,
  site_url TEXT NOT NULL DEFAULT '',
  interval_seconds INTEGER NOT NULL,
  is_enabled INTEGER NOT NULL DEFAULT 1,
  skip_initial_items INTEGER NOT NULL DEFAULT 1,
  notify_on_update INTEGER NOT NULL DEFAULT 0,
  filter_expr TEXT NOT NULL DEFAULT '',
  title_expr TEXT NOT NULL DEFAULT '',
  description_expr TEXT NOT NULL DEFAULT '',
  etag TEXT NOT NULL DEFAULT '',
  last_modified TEXT NOT NULL DEFAULT '',
  is_seeded INTEGER NOT NULL DEFAULT 0,
  next_fetch_at INTEGER NOT NULL,
  last_fetch_at INTEGER,
  last_success_at INTEGER,
  last_error TEXT NOT NULL DEFAULT '',
  consecutive_failures INTEGER NOT NULL DEFAULT 0,
  created_at INTEGER NOT NULL,
  updated_at INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_feeds_user_id ON feeds(user_id);
CREATE INDEX IF NOT EXISTS idx_feeds_schedule ON feeds(is_enabled, next_fetch_at);

CREATE TABLE IF NOT EXISTS seen_articles (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  feed_id INTEGER NOT NULL REFERENCES feeds(id) ON DELETE CASCADE,
  user_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
  identity_key TEXT NOT NULL,
  content_hash TEXT NOT NULL,
  article_url TEXT NOT NULL DEFAULT '',
  raw_title TEXT NOT NULL DEFAULT '',
  published_at INTEGER,
  matched INTEGER NOT NULL DEFAULT 0,
  rendered_title TEXT NOT NULL DEFAULT '',
  rendered_description TEXT NOT NULL DEFAULT '',
  eval_error TEXT NOT NULL DEFAULT '',
  first_seen_at INTEGER NOT NULL,
  last_seen_at INTEGER NOT NULL,
  UNIQUE(feed_id, identity_key)
);
CREATE INDEX IF NOT EXISTS idx_seen_articles_feed_time ON seen_articles(feed_id, first_seen_at DESC);
CREATE INDEX IF NOT EXISTS idx_seen_articles_user ON seen_articles(user_id);

CREATE TABLE IF NOT EXISTS deliveries (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  user_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
  feed_id INTEGER NOT NULL REFERENCES feeds(id) ON DELETE CASCADE,
  article_id INTEGER REFERENCES seen_articles(id) ON DELETE SET NULL,
  webhook_id INTEGER REFERENCES webhooks(id) ON DELETE SET NULL,
  target_url TEXT NOT NULL,
  http_method TEXT NOT NULL DEFAULT 'POST',
  request_headers_json TEXT NOT NULL DEFAULT '{}',
  request_body TEXT NOT NULL,
  signing_secret TEXT NOT NULL DEFAULT '',
  timeout_ms INTEGER NOT NULL DEFAULT 10000,
  status TEXT NOT NULL DEFAULT 'pending' CHECK(status IN ('pending', 'retrying', 'succeeded', 'failed')),
  attempt_count INTEGER NOT NULL DEFAULT 0,
  max_attempts INTEGER NOT NULL DEFAULT 5,
  next_attempt_at INTEGER NOT NULL,
  last_http_status INTEGER,
  last_error TEXT NOT NULL DEFAULT '',
  created_at INTEGER NOT NULL,
  completed_at INTEGER
);
CREATE INDEX IF NOT EXISTS idx_deliveries_due ON deliveries(status, next_attempt_at);
CREATE INDEX IF NOT EXISTS idx_deliveries_user_time ON deliveries(user_id, created_at DESC);

CREATE TABLE IF NOT EXISTS llm_usage (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  user_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
  feed_id INTEGER REFERENCES feeds(id) ON DELETE SET NULL,
  preset_name TEXT NOT NULL,
  model TEXT NOT NULL,
  prompt_tokens INTEGER NOT NULL DEFAULT 0,
  completion_tokens INTEGER NOT NULL DEFAULT 0,
  latency_ms INTEGER NOT NULL DEFAULT 0,
  succeeded INTEGER NOT NULL DEFAULT 1,
  error_message TEXT NOT NULL DEFAULT '',
  created_at INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_llm_usage_user_time ON llm_usage(user_id, created_at);

CREATE TABLE IF NOT EXISTS audit_logs (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  actor_user_id INTEGER REFERENCES users(id) ON DELETE SET NULL,
  action TEXT NOT NULL,
  target_type TEXT NOT NULL DEFAULT '',
  target_id TEXT NOT NULL DEFAULT '',
  detail_json TEXT NOT NULL DEFAULT '{}',
  created_at INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_audit_logs_time ON audit_logs(created_at DESC);
)SQL";

constexpr std::string_view kMigrationV2 = R"SQL(
ALTER TABLE webhooks ADD COLUMN is_shared INTEGER NOT NULL DEFAULT 0;
ALTER TABLE webhooks ADD COLUMN is_default INTEGER NOT NULL DEFAULT 0;
CREATE INDEX IF NOT EXISTS idx_webhooks_shared ON webhooks(is_shared, is_default, is_enabled);
)SQL";

constexpr std::string_view kMigrationV3 = R"SQL(
CREATE TABLE IF NOT EXISTS app_settings (
  key TEXT PRIMARY KEY,
  value_json TEXT NOT NULL,
  updated_by INTEGER REFERENCES users(id) ON DELETE SET NULL,
  updated_at INTEGER NOT NULL
);
)SQL";

constexpr std::string_view kMigrationV4 = R"SQL(
ALTER TABLE feeds ADD COLUMN custom_namespaces_json TEXT NOT NULL DEFAULT '{}';
ALTER TABLE seen_articles ADD COLUMN custom_attributes_json TEXT NOT NULL DEFAULT '{}';
)SQL";

}  // namespace

Result<int> run_migrations(SqliteConn& conn) {
  if (auto r = conn.exec(R"SQL(
    CREATE TABLE IF NOT EXISTS schema_migrations (
      version INTEGER PRIMARY KEY,
      applied_at INTEGER NOT NULL
    );
  )SQL");
      !r) {
    return std::unexpected(r.error());
  }

  int current_version = 0;
  {
    auto st = conn.prepare("SELECT COALESCE(MAX(version), 0) FROM schema_migrations;");
    if (!st) return std::unexpected(st.error());
    auto has_row = st->step();
    if (!has_row) return std::unexpected(has_row.error());
    if (*has_row) {
      current_version = st->col_int(0);
    }
  }

  const std::vector<Migration> migrations = {
      {1, kMigrationV1},
      {2, kMigrationV2},
      {3, kMigrationV3},
      {4, kMigrationV4},
  };

  for (const auto& m : migrations) {
    if (m.version <= current_version) continue;
    Transaction tx(conn);
    if (auto r = tx.begin(); !r) return std::unexpected(r.error());
    if (auto r = conn.exec(m.sql); !r) return std::unexpected(r.error());
    auto st = conn.prepare("INSERT INTO schema_migrations(version, applied_at) VALUES(?, ?);");
    if (!st) return std::unexpected(st.error());
    if (auto r = st->bind_int(1, m.version); !r) return std::unexpected(r.error());
    if (auto r = st->bind_int64(2, time_util::now_epoch_sec()); !r) return std::unexpected(r.error());
    if (auto r = st->step_done(); !r) return std::unexpected(r.error());
    if (auto r = tx.commit(); !r) return std::unexpected(r.error());
    current_version = m.version;
  }

  return current_version;
}

}  // namespace rsscat::db
