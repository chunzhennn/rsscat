#include <db/repository.hpp>

#include <common/time.hpp>

namespace rsscat::db {

namespace {

User read_user(const Statement& st, int col = 0) {
  User u;
  u.id = st.col_int64(col + 0);
  u.issuer = st.col_text(col + 1);
  u.subject = st.col_text(col + 2);
  u.email = st.col_text(col + 3);
  u.display_name = st.col_text(col + 4);
  u.avatar_url = st.col_text(col + 5);
  u.role = user_role_from_string(st.col_text(col + 6));
  u.is_active = st.col_bool(col + 7);
  u.created_at = st.col_int64(col + 8);
  u.last_login_at = st.col_int64(col + 9);
  return u;
}

Webhook read_webhook(const Statement& st) {
  Webhook w;
  w.id = st.col_int64(0);
  w.user_id = st.col_int64(1);
  w.name = st.col_text(2);
  w.url = st.col_text(3);
  w.http_method = st.col_text(4);
  w.headers_json = st.col_text(5);
  w.body_template = st.col_text(6);
  w.signing_secret = st.col_text(7);
  w.timeout_ms = st.col_int64(8);
  w.is_enabled = st.col_bool(9);
  w.is_shared = st.col_bool(10);
  w.is_default = st.col_bool(11);
  w.created_at = st.col_int64(12);
  w.updated_at = st.col_int64(13);
  return w;
}

Feed read_feed(const Statement& st) {
  Feed f;
  f.id = st.col_int64(0);
  f.user_id = st.col_int64(1);
  f.webhook_id = st.col_opt_int64(2);
  f.name = st.col_text(3);
  f.feed_url = st.col_text(4);
  f.site_url = st.col_text(5);
  f.interval_seconds = st.col_int64(6);
  f.is_enabled = st.col_bool(7);
  f.skip_initial_items = st.col_bool(8);
  f.notify_on_update = st.col_bool(9);
  f.filter_expr = st.col_text(10);
  f.title_expr = st.col_text(11);
  f.description_expr = st.col_text(12);
  f.etag = st.col_text(13);
  f.last_modified = st.col_text(14);
  f.is_seeded = st.col_bool(15);
  f.next_fetch_at = st.col_int64(16);
  f.last_fetch_at = st.col_opt_int64(17);
  f.last_success_at = st.col_opt_int64(18);
  f.last_error = st.col_text(19);
  f.consecutive_failures = st.col_int64(20);
  f.created_at = st.col_int64(21);
  f.updated_at = st.col_int64(22);
  f.custom_namespaces_json = st.col_text(23);
  if (f.custom_namespaces_json.empty()) f.custom_namespaces_json = "{}";
  return f;
}

SeenArticle read_seen_article(const Statement& st) {
  SeenArticle a;
  a.id = st.col_int64(0);
  a.feed_id = st.col_int64(1);
  a.user_id = st.col_int64(2);
  a.identity_key = st.col_text(3);
  a.content_hash = st.col_text(4);
  a.article_url = st.col_text(5);
  a.raw_title = st.col_text(6);
  a.published_at = st.col_opt_int64(7);
  a.matched = st.col_bool(8);
  a.rendered_title = st.col_text(9);
  a.rendered_description = st.col_text(10);
  a.eval_error = st.col_text(11);
  a.first_seen_at = st.col_int64(12);
  a.last_seen_at = st.col_int64(13);
  a.custom_attributes_json = st.col_text(14);
  if (a.custom_attributes_json.empty()) a.custom_attributes_json = "{}";
  return a;
}

Delivery read_delivery(const Statement& st) {
  Delivery d;
  d.id = st.col_int64(0);
  d.user_id = st.col_int64(1);
  d.feed_id = st.col_int64(2);
  d.article_id = st.col_opt_int64(3);
  d.webhook_id = st.col_opt_int64(4);
  d.target_url = st.col_text(5);
  d.http_method = st.col_text(6);
  d.request_headers_json = st.col_text(7);
  d.request_body = st.col_text(8);
  d.signing_secret = st.col_text(9);
  d.timeout_ms = st.col_int64(10);
  d.status = st.col_text(11);
  d.attempt_count = st.col_int(12);
  d.max_attempts = st.col_int(13);
  d.next_attempt_at = st.col_int64(14);
  if (!st.col_is_null(15)) {
    d.last_http_status = st.col_int(15);
  }
  d.last_error = st.col_text(16);
  d.created_at = st.col_int64(17);
  d.completed_at = st.col_opt_int64(18);
  return d;
}

Delivery read_delivery_joined(const Statement& st) {
  Delivery d = read_delivery(st);
  d.article_title = st.col_text(19);
  d.article_url = st.col_text(20);
  d.channel_name = st.col_text(21);
  d.webhook_is_shared = st.col_bool(22);
  return d;
}

AdminFeedSummary read_admin_feed(const Statement& st) {
  AdminFeedSummary s;
  s.feed = read_feed(st);
  s.owner_display_name = st.col_text(24);
  s.owner_email = st.col_text(25);
  s.owner_subject = st.col_text(26);
  s.owner_avatar_url = st.col_text(27);
  s.owner_role = user_role_from_string(st.col_text(28));
  s.owner_is_active = st.col_bool(29);
  s.channel_name = st.col_text(30);
  s.webhook_is_shared = st.col_bool(31);
  return s;
}

constexpr std::string_view kFeedCols =
    "id, user_id, webhook_id, name, feed_url, site_url, interval_seconds, is_enabled, "
    "skip_initial_items, notify_on_update, filter_expr, title_expr, description_expr, "
    "etag, last_modified, is_seeded, next_fetch_at, last_fetch_at, last_success_at, "
    "last_error, consecutive_failures, created_at, updated_at, custom_namespaces_json";

constexpr std::string_view kPrefixedFeedCols =
    "f.id, f.user_id, f.webhook_id, f.name, f.feed_url, f.site_url, f.interval_seconds, "
    "f.is_enabled, f.skip_initial_items, f.notify_on_update, f.filter_expr, f.title_expr, "
    "f.description_expr, f.etag, f.last_modified, f.is_seeded, f.next_fetch_at, "
    "f.last_fetch_at, f.last_success_at, f.last_error, f.consecutive_failures, "
    "f.created_at, f.updated_at, f.custom_namespaces_json";

constexpr std::string_view kAdminFeedJoinedCols =
    "f.id, f.user_id, f.webhook_id, f.name, f.feed_url, f.site_url, f.interval_seconds, "
    "f.is_enabled, f.skip_initial_items, f.notify_on_update, f.filter_expr, f.title_expr, "
    "f.description_expr, f.etag, f.last_modified, f.is_seeded, f.next_fetch_at, "
    "f.last_fetch_at, f.last_success_at, f.last_error, f.consecutive_failures, "
    "f.created_at, f.updated_at, f.custom_namespaces_json, "
    "u.display_name, u.email, u.subject, u.avatar_url, u.role, u.is_active, "
    "COALESCE(w.name, ''), COALESCE(w.is_shared, 0)";

constexpr std::string_view kSeenArticleCols =
    "id, feed_id, user_id, identity_key, content_hash, article_url, raw_title, "
    "published_at, matched, rendered_title, rendered_description, eval_error, "
    "first_seen_at, last_seen_at, custom_attributes_json";

constexpr std::string_view kWebhookCols =
    "id, user_id, name, url, http_method, headers_json, body_template, signing_secret, "
    "timeout_ms, is_enabled, is_shared, is_default, created_at, updated_at";

constexpr std::string_view kDeliveryCols =
    "id, user_id, feed_id, article_id, webhook_id, target_url, http_method, "
    "request_headers_json, request_body, signing_secret, timeout_ms, status, "
    "attempt_count, max_attempts, next_attempt_at, last_http_status, last_error, "
    "created_at, completed_at";

constexpr std::string_view kDeliveryJoinedCols =
    "d.id, d.user_id, d.feed_id, d.article_id, d.webhook_id, d.target_url, d.http_method, "
    "d.request_headers_json, d.request_body, d.signing_secret, d.timeout_ms, d.status, "
    "d.attempt_count, d.max_attempts, d.next_attempt_at, d.last_http_status, d.last_error, "
    "d.created_at, d.completed_at, "
    "COALESCE(NULLIF(a.rendered_title, ''), a.raw_title, ''), "
    "COALESCE(a.article_url, ''), "
    "COALESCE(w.name, ''), "
    "COALESCE(w.is_shared, 0)";

}  // namespace

Result<User> Repository::upsert_oauth_user(std::string_view issuer, std::string_view subject,
                                           std::string_view email, std::string_view display_name,
                                           std::string_view avatar_url, bool sso_is_admin,
                                           std::int64_t now) {
  Transaction tx(conn_);
  if (auto r = tx.begin(); !r) return std::unexpected(r.error());

  auto sel = conn_.prepare(
      "SELECT id, issuer, subject, email, display_name, avatar_url, role, is_active, "
      "created_at, last_login_at FROM users WHERE issuer = ? AND subject = ?;");
  if (!sel) return std::unexpected(sel.error());
  if (auto r = sel->bind_text(1, issuer); !r) return std::unexpected(r.error());
  if (auto r = sel->bind_text(2, subject); !r) return std::unexpected(r.error());
  auto found = sel->step();
  if (!found) return std::unexpected(found.error());

  User user;
  if (*found) {
    user = read_user(*sel);
    user.email = std::string(email);
    user.display_name = std::string(display_name);
    user.avatar_url = std::string(avatar_url);
    if (sso_is_admin) {
      user.role = UserRole::Admin;
    }
    user.last_login_at = now;

    auto upd = conn_.prepare(
        "UPDATE users SET email = ?, display_name = ?, avatar_url = ?, role = ?, "
        "last_login_at = ? WHERE id = ?;");
    if (!upd) return std::unexpected(upd.error());
    if (auto r = upd->bind_text(1, user.email); !r) return std::unexpected(r.error());
    if (auto r = upd->bind_text(2, user.display_name); !r) return std::unexpected(r.error());
    if (auto r = upd->bind_text(3, user.avatar_url); !r) return std::unexpected(r.error());
    if (auto r = upd->bind_text(4, to_string(user.role)); !r) return std::unexpected(r.error());
    if (auto r = upd->bind_int64(5, now); !r) return std::unexpected(r.error());
    if (auto r = upd->bind_int64(6, user.id); !r) return std::unexpected(r.error());
    if (auto r = upd->step_done(); !r) return std::unexpected(r.error());
  } else {
    user.issuer = std::string(issuer);
    user.subject = std::string(subject);
    user.email = std::string(email);
    user.display_name = std::string(display_name);
    user.avatar_url = std::string(avatar_url);
    user.role = sso_is_admin ? UserRole::Admin : UserRole::User;
    user.is_active = true;
    user.created_at = now;
    user.last_login_at = now;

    auto ins = conn_.prepare(
        "INSERT INTO users(issuer, subject, email, display_name, avatar_url, role, is_active, "
        "created_at, last_login_at) VALUES(?, ?, ?, ?, ?, ?, 1, ?, ?);");
    if (!ins) return std::unexpected(ins.error());
    if (auto r = ins->bind_text(1, user.issuer); !r) return std::unexpected(r.error());
    if (auto r = ins->bind_text(2, user.subject); !r) return std::unexpected(r.error());
    if (auto r = ins->bind_text(3, user.email); !r) return std::unexpected(r.error());
    if (auto r = ins->bind_text(4, user.display_name); !r) return std::unexpected(r.error());
    if (auto r = ins->bind_text(5, user.avatar_url); !r) return std::unexpected(r.error());
    if (auto r = ins->bind_text(6, to_string(user.role)); !r) return std::unexpected(r.error());
    if (auto r = ins->bind_int64(7, now); !r) return std::unexpected(r.error());
    if (auto r = ins->bind_int64(8, now); !r) return std::unexpected(r.error());
    if (auto r = ins->step_done(); !r) return std::unexpected(r.error());
    user.id = conn_.last_insert_rowid();
  }

  if (auto r = tx.commit(); !r) return std::unexpected(r.error());
  return user;
}

Result<std::optional<User>> Repository::get_user_by_id(std::int64_t user_id) {
  auto st = conn_.prepare(
      "SELECT id, issuer, subject, email, display_name, avatar_url, role, is_active, "
      "created_at, last_login_at FROM users WHERE id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, user_id); !r) return std::unexpected(r.error());
  auto row = st->step();
  if (!row) return std::unexpected(row.error());
  if (!*row) return std::optional<User>{std::nullopt};
  return std::optional<User>{read_user(*st)};
}

Result<void> Repository::create_session(std::span<const std::uint8_t> token_hash,
                                        std::int64_t user_id, std::string_view csrf_token,
                                        std::int64_t now, std::int64_t expires_at) {
  auto st = conn_.prepare(
      "INSERT INTO sessions(token_hash, user_id, csrf_token, created_at, expires_at, last_seen_at) "
      "VALUES(?, ?, ?, ?, ?, ?);");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_blob(1, token_hash); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(2, user_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(3, csrf_token); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(4, now); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(5, expires_at); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(6, now); !r) return std::unexpected(r.error());
  return st->step_done();
}

Result<std::optional<SessionWithUser>> Repository::get_session_with_user(
    std::span<const std::uint8_t> token_hash, std::int64_t now) {
  auto st = conn_.prepare(
      "SELECT s.token_hash, s.user_id, s.csrf_token, s.created_at, s.expires_at, s.last_seen_at, "
      "u.id, u.issuer, u.subject, u.email, u.display_name, u.avatar_url, u.role, u.is_active, "
      "u.created_at, u.last_login_at "
      "FROM sessions s JOIN users u ON u.id = s.user_id "
      "WHERE s.token_hash = ? AND s.expires_at > ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_blob(1, token_hash); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(2, now); !r) return std::unexpected(r.error());
  auto has_row = st->step();
  if (!has_row) return std::unexpected(has_row.error());
  if (!*has_row) return std::optional<SessionWithUser>{std::nullopt};

  SessionWithUser out;
  out.session.token_hash = st->col_blob(0);
  out.session.user_id = st->col_int64(1);
  out.session.csrf_token = st->col_text(2);
  out.session.created_at = st->col_int64(3);
  out.session.expires_at = st->col_int64(4);
  out.session.last_seen_at = st->col_int64(5);
  out.user = read_user(*st, 6);

  // Best-effort touch last_seen_at if > 60s old to reduce write amplification.
  if (now - out.session.last_seen_at >= 60) {
    auto upd = conn_.prepare("UPDATE sessions SET last_seen_at = ? WHERE token_hash = ?;");
    if (upd) {
      (void)upd->bind_int64(1, now);
      (void)upd->bind_blob(2, token_hash);
      (void)upd->step_done();
      out.session.last_seen_at = now;
    }
  }
  return std::optional<SessionWithUser>{std::move(out)};
}

Result<void> Repository::delete_session(std::span<const std::uint8_t> token_hash) {
  auto st = conn_.prepare("DELETE FROM sessions WHERE token_hash = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_blob(1, token_hash); !r) return std::unexpected(r.error());
  return st->step_done();
}

Result<void> Repository::delete_user_sessions(std::int64_t user_id) {
  auto st = conn_.prepare("DELETE FROM sessions WHERE user_id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, user_id); !r) return std::unexpected(r.error());
  return st->step_done();
}

Result<void> Repository::save_oauth_state(const OAuthState& state) {
  auto st = conn_.prepare(
      "INSERT INTO oauth_states(state_hash, nonce, code_verifier, csrf_cookie_hash, redirect_to, "
      "expires_at) VALUES(?, ?, ?, ?, ?, ?);");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_blob(1, state.state_hash); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(2, state.nonce); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(3, state.code_verifier); !r) return std::unexpected(r.error());
  if (auto r = st->bind_blob(4, state.csrf_cookie_hash); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(5, state.redirect_to); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(6, state.expires_at); !r) return std::unexpected(r.error());
  return st->step_done();
}

Result<std::optional<OAuthState>> Repository::consume_oauth_state(
    std::span<const std::uint8_t> state_hash, std::int64_t now) {
  Transaction tx(conn_);
  if (auto r = tx.begin(); !r) return std::unexpected(r.error());

  auto sel = conn_.prepare(
      "SELECT state_hash, nonce, code_verifier, csrf_cookie_hash, redirect_to, expires_at "
      "FROM oauth_states WHERE state_hash = ?;");
  if (!sel) return std::unexpected(sel.error());
  if (auto r = sel->bind_blob(1, state_hash); !r) return std::unexpected(r.error());
  auto found = sel->step();
  if (!found) return std::unexpected(found.error());

  std::optional<OAuthState> result;
  if (*found) {
    OAuthState s;
    s.state_hash = sel->col_blob(0);
    s.nonce = sel->col_text(1);
    s.code_verifier = sel->col_text(2);
    s.csrf_cookie_hash = sel->col_blob(3);
    s.redirect_to = sel->col_text(4);
    s.expires_at = sel->col_int64(5);

    auto del = conn_.prepare("DELETE FROM oauth_states WHERE state_hash = ?;");
    if (!del) return std::unexpected(del.error());
    if (auto r = del->bind_blob(1, state_hash); !r) return std::unexpected(r.error());
    if (auto r = del->step_done(); !r) return std::unexpected(r.error());

    if (s.expires_at > now) {
      result = std::move(s);
    }
  }

  if (auto r = tx.commit(); !r) return std::unexpected(r.error());
  return result;
}

// --- Webhooks ---

Result<std::int64_t> Repository::count_user_webhooks(std::int64_t user_id) {
  auto st = conn_.prepare("SELECT COUNT(*) FROM webhooks WHERE user_id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, user_id); !r) return std::unexpected(r.error());
  auto row = st->step();
  if (!row) return std::unexpected(row.error());
  return *row ? st->col_int64(0) : 0;
}

Result<std::vector<Webhook>> Repository::list_webhooks(std::int64_t user_id, int limit,
                                                       int offset) {
  auto st = conn_.prepare("SELECT " + std::string(kWebhookCols) +
                          " FROM webhooks WHERE user_id = ? ORDER BY id DESC LIMIT ? OFFSET ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, user_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int(2, limit); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int(3, offset); !r) return std::unexpected(r.error());
  std::vector<Webhook> out;
  while (true) {
    auto row = st->step();
    if (!row) return std::unexpected(row.error());
    if (!*row) break;
    out.push_back(read_webhook(*st));
  }
  return out;
}

Result<std::vector<Webhook>> Repository::admin_list_webhooks(std::int64_t admin_user_id, int limit,
                                                             int offset) {
  auto st = conn_.prepare(
      "SELECT " + std::string(kWebhookCols) +
      " FROM webhooks WHERE is_shared = 1 OR user_id = ? "
      "ORDER BY is_default DESC, is_shared DESC, id DESC LIMIT ? OFFSET ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, admin_user_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int(2, limit); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int(3, offset); !r) return std::unexpected(r.error());
  std::vector<Webhook> out;
  while (true) {
    auto row = st->step();
    if (!row) return std::unexpected(row.error());
    if (!*row) break;
    out.push_back(read_webhook(*st));
  }
  return out;
}

Result<std::vector<Webhook>> Repository::list_shared_webhooks(bool enabled_only) {
  std::string sql = "SELECT " + std::string(kWebhookCols) + " FROM webhooks WHERE is_shared = 1";
  if (enabled_only) sql += " AND is_enabled = 1";
  sql += " ORDER BY is_default DESC, id ASC;";
  auto st = conn_.prepare(sql);
  if (!st) return std::unexpected(st.error());
  std::vector<Webhook> out;
  while (true) {
    auto row = st->step();
    if (!row) return std::unexpected(row.error());
    if (!*row) break;
    out.push_back(read_webhook(*st));
  }
  return out;
}

Result<std::optional<Webhook>> Repository::get_default_shared_webhook() {
  auto st = conn_.prepare("SELECT " + std::string(kWebhookCols) +
                          " FROM webhooks WHERE is_shared = 1 AND is_default = 1 AND is_enabled = 1 "
                          "ORDER BY id ASC LIMIT 1;");
  if (!st) return std::unexpected(st.error());
  auto row = st->step();
  if (!row) return std::unexpected(row.error());
  if (!*row) return std::optional<Webhook>{std::nullopt};
  return std::optional<Webhook>{read_webhook(*st)};
}

Result<std::optional<Webhook>> Repository::get_webhook(std::int64_t user_id,
                                                       std::int64_t webhook_id) {
  auto st = conn_.prepare("SELECT " + std::string(kWebhookCols) +
                          " FROM webhooks WHERE id = ? AND user_id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, webhook_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(2, user_id); !r) return std::unexpected(r.error());
  auto row = st->step();
  if (!row) return std::unexpected(row.error());
  if (!*row) return std::optional<Webhook>{std::nullopt};
  return std::optional<Webhook>{read_webhook(*st)};
}

Result<std::optional<Webhook>> Repository::get_accessible_webhook(std::int64_t user_id,
                                                                  std::int64_t webhook_id) {
  auto st = conn_.prepare("SELECT " + std::string(kWebhookCols) +
                          " FROM webhooks WHERE id = ? AND (user_id = ? OR is_shared = 1);");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, webhook_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(2, user_id); !r) return std::unexpected(r.error());
  auto row = st->step();
  if (!row) return std::unexpected(row.error());
  if (!*row) return std::optional<Webhook>{std::nullopt};
  return std::optional<Webhook>{read_webhook(*st)};
}

Result<Webhook> Repository::create_webhook(Webhook w) {
  Transaction tx(conn_);
  if (auto r = tx.begin(); !r) return std::unexpected(r.error());

  if (w.is_default) {
    w.is_shared = true;
    auto clr = conn_.prepare("UPDATE webhooks SET is_default = 0 WHERE is_default = 1;");
    if (!clr) return std::unexpected(clr.error());
    if (auto r = clr->step_done(); !r) return std::unexpected(r.error());
  }

  const auto now = time_util::now_epoch_sec();
  w.created_at = now;
  w.updated_at = now;
  auto st = conn_.prepare(
      "INSERT INTO webhooks(user_id, name, url, http_method, headers_json, body_template, "
      "signing_secret, timeout_ms, is_enabled, is_shared, is_default, created_at, updated_at) "
      "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, w.user_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(2, w.name); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(3, w.url); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(4, w.http_method); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(5, w.headers_json); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(6, w.body_template); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(7, w.signing_secret); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(8, w.timeout_ms); !r) return std::unexpected(r.error());
  if (auto r = st->bind_bool(9, w.is_enabled); !r) return std::unexpected(r.error());
  if (auto r = st->bind_bool(10, w.is_shared); !r) return std::unexpected(r.error());
  if (auto r = st->bind_bool(11, w.is_default); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(12, w.created_at); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(13, w.updated_at); !r) return std::unexpected(r.error());
  if (auto r = st->step_done(); !r) return std::unexpected(r.error());
  w.id = conn_.last_insert_rowid();

  if (auto r = tx.commit(); !r) return std::unexpected(r.error());
  return w;
}

Result<std::optional<Webhook>> Repository::update_webhook(std::int64_t user_id, const Webhook& w,
                                                          bool allow_shared) {
  Transaction tx(conn_);
  if (auto r = tx.begin(); !r) return std::unexpected(r.error());

  const bool is_shared = w.is_shared || w.is_default;
  if (w.is_default) {
    auto clr = conn_.prepare("UPDATE webhooks SET is_default = 0 WHERE is_default = 1 AND id != ?;");
    if (!clr) return std::unexpected(clr.error());
    if (auto r = clr->bind_int64(1, w.id); !r) return std::unexpected(r.error());
    if (auto r = clr->step_done(); !r) return std::unexpected(r.error());
  }

  const auto now = time_util::now_epoch_sec();
  std::string sql =
      "UPDATE webhooks SET name = ?, url = ?, http_method = ?, headers_json = ?, "
      "body_template = ?, signing_secret = ?, timeout_ms = ?, is_enabled = ?, "
      "is_shared = ?, is_default = ?, updated_at = ? WHERE id = ? AND ";
  sql += allow_shared ? "(user_id = ? OR is_shared = 1);" : "user_id = ?;";

  auto st = conn_.prepare(sql);
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_text(1, w.name); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(2, w.url); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(3, w.http_method); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(4, w.headers_json); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(5, w.body_template); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(6, w.signing_secret); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(7, w.timeout_ms); !r) return std::unexpected(r.error());
  if (auto r = st->bind_bool(8, w.is_enabled); !r) return std::unexpected(r.error());
  if (auto r = st->bind_bool(9, is_shared); !r) return std::unexpected(r.error());
  if (auto r = st->bind_bool(10, w.is_default); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(11, now); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(12, w.id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(13, user_id); !r) return std::unexpected(r.error());
  if (auto r = st->step_done(); !r) return std::unexpected(r.error());
  if (conn_.changes() == 0) {
    if (auto r = tx.commit(); !r) return std::unexpected(r.error());
    return std::optional<Webhook>{std::nullopt};
  }
  auto refreshed = allow_shared ? get_accessible_webhook(user_id, w.id) : get_webhook(user_id, w.id);
  if (!refreshed) return std::unexpected(refreshed.error());
  if (auto r = tx.commit(); !r) return std::unexpected(r.error());
  return *refreshed;
}

Result<bool> Repository::delete_webhook(std::int64_t user_id, std::int64_t webhook_id,
                                        bool allow_shared) {
  std::string sql = "DELETE FROM webhooks WHERE id = ? AND ";
  sql += allow_shared ? "(user_id = ? OR is_shared = 1);" : "user_id = ?;";
  auto st = conn_.prepare(sql);
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, webhook_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(2, user_id); !r) return std::unexpected(r.error());
  if (auto r = st->step_done(); !r) return std::unexpected(r.error());
  return conn_.changes() > 0;
}

// --- Feeds ---

Result<std::int64_t> Repository::count_user_feeds(std::int64_t user_id) {
  auto st = conn_.prepare("SELECT COUNT(*) FROM feeds WHERE user_id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, user_id); !r) return std::unexpected(r.error());
  auto row = st->step();
  if (!row) return std::unexpected(row.error());
  return *row ? st->col_int64(0) : 0;
}

Result<std::vector<Feed>> Repository::list_feeds(std::int64_t user_id, int limit, int offset) {
  auto st = conn_.prepare("SELECT " + std::string(kFeedCols) +
                          " FROM feeds WHERE user_id = ? ORDER BY id DESC LIMIT ? OFFSET ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, user_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int(2, limit); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int(3, offset); !r) return std::unexpected(r.error());
  std::vector<Feed> out;
  while (true) {
    auto row = st->step();
    if (!row) return std::unexpected(row.error());
    if (!*row) break;
    out.push_back(read_feed(*st));
  }
  return out;
}

Result<std::optional<Feed>> Repository::get_feed(std::int64_t user_id, std::int64_t feed_id) {
  auto st = conn_.prepare("SELECT " + std::string(kFeedCols) +
                          " FROM feeds WHERE id = ? AND user_id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, feed_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(2, user_id); !r) return std::unexpected(r.error());
  auto row = st->step();
  if (!row) return std::unexpected(row.error());
  if (!*row) return std::optional<Feed>{std::nullopt};
  return std::optional<Feed>{read_feed(*st)};
}

Result<Feed> Repository::create_feed(Feed f) {
  const auto now = time_util::now_epoch_sec();
  f.created_at = now;
  f.updated_at = now;
  if (f.next_fetch_at == 0) {
    f.next_fetch_at = now;
  }
  if (f.custom_namespaces_json.empty()) {
    f.custom_namespaces_json = "{}";
  }
  auto st = conn_.prepare(
      "INSERT INTO feeds(user_id, webhook_id, name, feed_url, site_url, interval_seconds, "
      "is_enabled, skip_initial_items, notify_on_update, filter_expr, title_expr, "
      "description_expr, custom_namespaces_json, etag, last_modified, is_seeded, next_fetch_at, "
      "created_at, updated_at) "
      "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, '', '', 0, ?, ?, ?);");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, f.user_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_opt_int64(2, f.webhook_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(3, f.name); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(4, f.feed_url); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(5, f.site_url); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(6, f.interval_seconds); !r) return std::unexpected(r.error());
  if (auto r = st->bind_bool(7, f.is_enabled); !r) return std::unexpected(r.error());
  if (auto r = st->bind_bool(8, f.skip_initial_items); !r) return std::unexpected(r.error());
  if (auto r = st->bind_bool(9, f.notify_on_update); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(10, f.filter_expr); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(11, f.title_expr); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(12, f.description_expr); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(13, f.custom_namespaces_json); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(14, f.next_fetch_at); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(15, f.created_at); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(16, f.updated_at); !r) return std::unexpected(r.error());
  if (auto r = st->step_done(); !r) return std::unexpected(r.error());
  f.id = conn_.last_insert_rowid();
  return f;
}

Result<std::optional<Feed>> Repository::update_feed(std::int64_t user_id, const Feed& f) {
  const auto now = time_util::now_epoch_sec();
  const std::string_view ns_json =
      f.custom_namespaces_json.empty() ? std::string_view("{}") : std::string_view(f.custom_namespaces_json);
  auto st = conn_.prepare(
      "UPDATE feeds SET webhook_id = ?, name = ?, feed_url = ?, site_url = ?, "
      "interval_seconds = ?, is_enabled = ?, skip_initial_items = ?, notify_on_update = ?, "
      "filter_expr = ?, title_expr = ?, description_expr = ?, custom_namespaces_json = ?, "
      "updated_at = ? WHERE id = ? AND user_id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_opt_int64(1, f.webhook_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(2, f.name); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(3, f.feed_url); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(4, f.site_url); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(5, f.interval_seconds); !r) return std::unexpected(r.error());
  if (auto r = st->bind_bool(6, f.is_enabled); !r) return std::unexpected(r.error());
  if (auto r = st->bind_bool(7, f.skip_initial_items); !r) return std::unexpected(r.error());
  if (auto r = st->bind_bool(8, f.notify_on_update); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(9, f.filter_expr); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(10, f.title_expr); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(11, f.description_expr); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(12, ns_json); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(13, now); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(14, f.id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(15, user_id); !r) return std::unexpected(r.error());
  if (auto r = st->step_done(); !r) return std::unexpected(r.error());
  if (conn_.changes() == 0) {
    return std::optional<Feed>{std::nullopt};
  }
  return get_feed(user_id, f.id);
}

Result<bool> Repository::delete_feed(std::int64_t user_id, std::int64_t feed_id) {
  auto st = conn_.prepare("DELETE FROM feeds WHERE id = ? AND user_id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, feed_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(2, user_id); !r) return std::unexpected(r.error());
  if (auto r = st->step_done(); !r) return std::unexpected(r.error());
  return conn_.changes() > 0;
}

Result<bool> Repository::schedule_feed_now(std::int64_t user_id, std::int64_t feed_id,
                                           std::int64_t now) {
  auto st = conn_.prepare(
      "UPDATE feeds SET next_fetch_at = ?, updated_at = ? WHERE id = ? AND user_id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, now); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(2, now); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(3, feed_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(4, user_id); !r) return std::unexpected(r.error());
  if (auto r = st->step_done(); !r) return std::unexpected(r.error());
  return conn_.changes() > 0;
}

// --- Poller internal ---

Result<std::vector<Feed>> Repository::list_due_feeds(std::int64_t now, int limit) {
  auto st = conn_.prepare(
      "SELECT " + std::string(kPrefixedFeedCols) +
      " FROM feeds f JOIN users u ON u.id = f.user_id "
      "WHERE f.is_enabled = 1 AND u.is_active = 1 AND f.next_fetch_at <= ? "
      "ORDER BY f.next_fetch_at ASC LIMIT ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, now); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int(2, limit); !r) return std::unexpected(r.error());
  std::vector<Feed> out;
  while (true) {
    auto row = st->step();
    if (!row) return std::unexpected(row.error());
    if (!*row) break;
    out.push_back(read_feed(*st));
  }
  return out;
}

Result<std::optional<Feed>> Repository::get_feed_internal(std::int64_t feed_id) {
  auto st = conn_.prepare("SELECT " + std::string(kFeedCols) + " FROM feeds WHERE id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, feed_id); !r) return std::unexpected(r.error());
  auto row = st->step();
  if (!row) return std::unexpected(row.error());
  if (!*row) return std::optional<Feed>{std::nullopt};
  return std::optional<Feed>{read_feed(*st)};
}

Result<void> Repository::update_feed_fetch_success(std::int64_t feed_id, std::string_view etag,
                                                   std::string_view last_modified, bool is_seeded,
                                                   std::int64_t next_fetch_at, std::int64_t now) {
  auto st = conn_.prepare(
      "UPDATE feeds SET etag = ?, last_modified = ?, is_seeded = ?, next_fetch_at = ?, "
      "last_fetch_at = ?, last_success_at = ?, last_error = '', consecutive_failures = 0, "
      "updated_at = ? WHERE id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_text(1, etag); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(2, last_modified); !r) return std::unexpected(r.error());
  if (auto r = st->bind_bool(3, is_seeded); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(4, next_fetch_at); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(5, now); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(6, now); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(7, now); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(8, feed_id); !r) return std::unexpected(r.error());
  return st->step_done();
}

Result<void> Repository::update_feed_fetch_failure(std::int64_t feed_id, std::string_view error_msg,
                                                   std::int64_t consecutive_failures,
                                                   std::int64_t next_fetch_at, std::int64_t now) {
  auto st = conn_.prepare(
      "UPDATE feeds SET last_fetch_at = ?, last_error = ?, consecutive_failures = ?, "
      "next_fetch_at = ?, updated_at = ? WHERE id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, now); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(2, error_msg); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(3, consecutive_failures); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(4, next_fetch_at); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(5, now); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(6, feed_id); !r) return std::unexpected(r.error());
  return st->step_done();
}

// --- Seen Articles & Delivery Outbox ---

Result<std::unordered_map<std::string, std::string>> Repository::get_seen_hashes_for_feed(
    std::int64_t feed_id) {
  auto st = conn_.prepare("SELECT identity_key, content_hash FROM seen_articles WHERE feed_id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, feed_id); !r) return std::unexpected(r.error());
  std::unordered_map<std::string, std::string> out;
  while (true) {
    auto row = st->step();
    if (!row) return std::unexpected(row.error());
    if (!*row) break;
    out.emplace(st->col_text(0), st->col_text(1));
  }
  return out;
}

Result<void> Repository::seed_articles_batch(std::int64_t feed_id, std::int64_t user_id,
                                             std::span<const SeedArticleInput> items,
                                             std::int64_t now) {
  Transaction tx(conn_);
  if (auto r = tx.begin(); !r) return std::unexpected(r.error());

  auto st = conn_.prepare(
      "INSERT OR IGNORE INTO seen_articles(feed_id, user_id, identity_key, content_hash, "
      "article_url, raw_title, published_at, matched, rendered_title, rendered_description, "
      "eval_error, first_seen_at, last_seen_at, custom_attributes_json) "
      "VALUES(?, ?, ?, ?, ?, ?, ?, 0, '', '', '', ?, ?, ?);");
  if (!st) return std::unexpected(st.error());

  for (const auto& item : items) {
    st->reset();
    const std::string_view attrs_json = item.custom_attributes_json.empty()
                                            ? std::string_view("{}")
                                            : std::string_view(item.custom_attributes_json);
    if (auto r = st->bind_int64(1, feed_id); !r) return std::unexpected(r.error());
    if (auto r = st->bind_int64(2, user_id); !r) return std::unexpected(r.error());
    if (auto r = st->bind_text(3, item.identity_key); !r) return std::unexpected(r.error());
    if (auto r = st->bind_text(4, item.content_hash); !r) return std::unexpected(r.error());
    if (auto r = st->bind_text(5, item.article_url); !r) return std::unexpected(r.error());
    if (auto r = st->bind_text(6, item.raw_title); !r) return std::unexpected(r.error());
    if (auto r = st->bind_opt_int64(7, item.published_at); !r) return std::unexpected(r.error());
    if (auto r = st->bind_int64(8, now); !r) return std::unexpected(r.error());
    if (auto r = st->bind_int64(9, now); !r) return std::unexpected(r.error());
    if (auto r = st->bind_text(10, attrs_json); !r) return std::unexpected(r.error());
    if (auto r = st->step_done(); !r) return std::unexpected(r.error());
  }

  return tx.commit();
}

Result<std::pair<std::int64_t, std::optional<std::int64_t>>>
Repository::record_article_and_enqueue_delivery(const SeenArticle& a,
                                                const std::optional<Delivery>& delivery) {
  Transaction tx(conn_);
  if (auto r = tx.begin(); !r) return std::unexpected(r.error());

  std::int64_t article_id = 0;
  {
    const std::string_view attrs_json = a.custom_attributes_json.empty()
                                            ? std::string_view("{}")
                                            : std::string_view(a.custom_attributes_json);
    auto st = conn_.prepare(
        "INSERT INTO seen_articles(feed_id, user_id, identity_key, content_hash, article_url, "
        "raw_title, published_at, matched, rendered_title, rendered_description, eval_error, "
        "first_seen_at, last_seen_at, custom_attributes_json) "
        "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) "
        "ON CONFLICT(feed_id, identity_key) DO UPDATE SET "
        "content_hash = excluded.content_hash, article_url = excluded.article_url, "
        "raw_title = excluded.raw_title, published_at = excluded.published_at, "
        "matched = excluded.matched, rendered_title = excluded.rendered_title, "
        "rendered_description = excluded.rendered_description, eval_error = excluded.eval_error, "
        "last_seen_at = excluded.last_seen_at, "
        "custom_attributes_json = excluded.custom_attributes_json "
        "RETURNING id;");
    if (!st) return std::unexpected(st.error());
    if (auto r = st->bind_int64(1, a.feed_id); !r) return std::unexpected(r.error());
    if (auto r = st->bind_int64(2, a.user_id); !r) return std::unexpected(r.error());
    if (auto r = st->bind_text(3, a.identity_key); !r) return std::unexpected(r.error());
    if (auto r = st->bind_text(4, a.content_hash); !r) return std::unexpected(r.error());
    if (auto r = st->bind_text(5, a.article_url); !r) return std::unexpected(r.error());
    if (auto r = st->bind_text(6, a.raw_title); !r) return std::unexpected(r.error());
    if (auto r = st->bind_opt_int64(7, a.published_at); !r) return std::unexpected(r.error());
    if (auto r = st->bind_bool(8, a.matched); !r) return std::unexpected(r.error());
    if (auto r = st->bind_text(9, a.rendered_title); !r) return std::unexpected(r.error());
    if (auto r = st->bind_text(10, a.rendered_description); !r) return std::unexpected(r.error());
    if (auto r = st->bind_text(11, a.eval_error); !r) return std::unexpected(r.error());
    if (auto r = st->bind_int64(12, a.first_seen_at); !r) return std::unexpected(r.error());
    if (auto r = st->bind_int64(13, a.last_seen_at); !r) return std::unexpected(r.error());
    if (auto r = st->bind_text(14, attrs_json); !r) return std::unexpected(r.error());
    auto row = st->step();
    if (!row) return std::unexpected(row.error());
    article_id = *row ? st->col_int64(0) : conn_.last_insert_rowid();
  }

  std::optional<std::int64_t> delivery_id;
  if (delivery) {
    const auto& d = *delivery;
    auto dst = conn_.prepare(
        "INSERT INTO deliveries(user_id, feed_id, article_id, webhook_id, target_url, http_method, "
        "request_headers_json, request_body, signing_secret, timeout_ms, status, attempt_count, "
        "max_attempts, next_attempt_at, last_error, created_at) "
        "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 'pending', 0, ?, ?, '', ?);");
    if (!dst) return std::unexpected(dst.error());
    if (auto r = dst->bind_int64(1, d.user_id); !r) return std::unexpected(r.error());
    if (auto r = dst->bind_int64(2, d.feed_id); !r) return std::unexpected(r.error());
    if (auto r = dst->bind_int64(3, article_id); !r) return std::unexpected(r.error());
    if (auto r = dst->bind_opt_int64(4, d.webhook_id); !r) return std::unexpected(r.error());
    if (auto r = dst->bind_text(5, d.target_url); !r) return std::unexpected(r.error());
    if (auto r = dst->bind_text(6, d.http_method); !r) return std::unexpected(r.error());
    if (auto r = dst->bind_text(7, d.request_headers_json); !r) return std::unexpected(r.error());
    if (auto r = dst->bind_text(8, d.request_body); !r) return std::unexpected(r.error());
    if (auto r = dst->bind_text(9, d.signing_secret); !r) return std::unexpected(r.error());
    if (auto r = dst->bind_int64(10, d.timeout_ms); !r) return std::unexpected(r.error());
    if (auto r = dst->bind_int(11, d.max_attempts); !r) return std::unexpected(r.error());
    if (auto r = dst->bind_int64(12, d.next_attempt_at); !r) return std::unexpected(r.error());
    if (auto r = dst->bind_int64(13, d.created_at); !r) return std::unexpected(r.error());
    if (auto r = dst->step_done(); !r) return std::unexpected(r.error());
    delivery_id = conn_.last_insert_rowid();
  }

  if (auto r = tx.commit(); !r) return std::unexpected(r.error());
  return std::pair{article_id, delivery_id};
}

Result<std::vector<SeenArticle>> Repository::list_feed_articles(std::int64_t user_id,
                                                                std::int64_t feed_id, int limit,
                                                                int offset) {
  auto st = conn_.prepare(
      "SELECT " + std::string(kSeenArticleCols) +
      " FROM seen_articles WHERE feed_id = ? AND user_id = ? "
      "ORDER BY first_seen_at DESC, id DESC LIMIT ? OFFSET ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, feed_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(2, user_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int(3, limit); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int(4, offset); !r) return std::unexpected(r.error());
  std::vector<SeenArticle> out;
  while (true) {
    auto row = st->step();
    if (!row) return std::unexpected(row.error());
    if (!*row) break;
    out.push_back(read_seen_article(*st));
  }
  return out;
}

// --- Deliveries ---

Result<std::vector<Delivery>> Repository::list_deliveries(std::int64_t user_id,
                                                          std::optional<std::int64_t> feed_id,
                                                          std::optional<std::int64_t> webhook_id,
                                                          std::optional<std::string> status,
                                                          int limit, int offset) {
  std::string sql =
      "SELECT " + std::string(kDeliveryJoinedCols) +
      " FROM deliveries d "
      "LEFT JOIN seen_articles a ON a.id = d.article_id "
      "LEFT JOIN webhooks w ON w.id = d.webhook_id "
      "WHERE d.user_id = ?";
  if (feed_id) sql += " AND d.feed_id = ?";
  if (webhook_id) sql += " AND d.webhook_id = ?";
  if (status) sql += " AND d.status = ?";
  sql += " ORDER BY d.created_at DESC, d.id DESC LIMIT ? OFFSET ?;";

  auto st = conn_.prepare(sql);
  if (!st) return std::unexpected(st.error());
  int idx = 1;
  if (auto r = st->bind_int64(idx++, user_id); !r) return std::unexpected(r.error());
  if (feed_id) {
    if (auto r = st->bind_int64(idx++, *feed_id); !r) return std::unexpected(r.error());
  }
  if (webhook_id) {
    if (auto r = st->bind_int64(idx++, *webhook_id); !r) return std::unexpected(r.error());
  }
  if (status) {
    if (auto r = st->bind_text(idx++, *status); !r) return std::unexpected(r.error());
  }
  if (auto r = st->bind_int(idx++, limit); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int(idx++, offset); !r) return std::unexpected(r.error());

  std::vector<Delivery> out;
  while (true) {
    auto row = st->step();
    if (!row) return std::unexpected(row.error());
    if (!*row) break;
    out.push_back(read_delivery_joined(*st));
  }
  return out;
}

Result<std::optional<Delivery>> Repository::get_delivery(std::int64_t user_id,
                                                         std::int64_t delivery_id) {
  auto st = conn_.prepare(
      "SELECT " + std::string(kDeliveryJoinedCols) +
      " FROM deliveries d "
      "LEFT JOIN seen_articles a ON a.id = d.article_id "
      "LEFT JOIN webhooks w ON w.id = d.webhook_id "
      "WHERE d.id = ? AND d.user_id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, delivery_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(2, user_id); !r) return std::unexpected(r.error());
  auto row = st->step();
  if (!row) return std::unexpected(row.error());
  if (!*row) return std::optional<Delivery>{std::nullopt};
  return std::optional<Delivery>{read_delivery_joined(*st)};
}

Result<bool> Repository::retry_delivery(std::int64_t user_id, std::int64_t delivery_id,
                                        std::int64_t now) {
  auto st = conn_.prepare(
      "UPDATE deliveries SET status = 'pending', attempt_count = 0, next_attempt_at = ?, "
      "last_error = '', completed_at = NULL WHERE id = ? AND user_id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, now); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(2, delivery_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(3, user_id); !r) return std::unexpected(r.error());
  if (auto r = st->step_done(); !r) return std::unexpected(r.error());
  return conn_.changes() > 0;
}

Result<std::vector<Delivery>> Repository::list_due_deliveries(std::int64_t now, int limit) {
  auto st = conn_.prepare(
      "SELECT " + std::string(kDeliveryCols) +
      " FROM deliveries WHERE status IN ('pending', 'retrying') AND next_attempt_at <= ? "
      "ORDER BY next_attempt_at ASC, id ASC LIMIT ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, now); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int(2, limit); !r) return std::unexpected(r.error());
  std::vector<Delivery> out;
  while (true) {
    auto row = st->step();
    if (!row) return std::unexpected(row.error());
    if (!*row) break;
    out.push_back(read_delivery(*st));
  }
  return out;
}

Result<void> Repository::mark_delivery_succeeded(std::int64_t delivery_id, int http_status,
                                                 std::int64_t now) {
  auto st = conn_.prepare(
      "UPDATE deliveries SET status = 'succeeded', attempt_count = attempt_count + 1, "
      "last_http_status = ?, last_error = '', completed_at = ? WHERE id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int(1, http_status); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(2, now); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(3, delivery_id); !r) return std::unexpected(r.error());
  return st->step_done();
}

Result<void> Repository::mark_delivery_attempt_failed(std::int64_t delivery_id,
                                                      std::optional<int> http_status,
                                                      std::string_view error_msg,
                                                      std::optional<std::int64_t> next_attempt_at,
                                                      bool permanent_failure, std::int64_t now) {
  const std::string status = (permanent_failure || !next_attempt_at) ? "failed" : "retrying";
  auto st = conn_.prepare(
      "UPDATE deliveries SET status = ?, attempt_count = attempt_count + 1, "
      "last_http_status = ?, last_error = ?, next_attempt_at = ?, completed_at = ? "
      "WHERE id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_text(1, status); !r) return std::unexpected(r.error());
  if (http_status) {
    if (auto r = st->bind_int(2, *http_status); !r) return std::unexpected(r.error());
  } else {
    if (auto r = st->bind_null(2); !r) return std::unexpected(r.error());
  }
  if (auto r = st->bind_text(3, error_msg); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(4, next_attempt_at.value_or(now)); !r)
    return std::unexpected(r.error());
  if (status == "failed") {
    if (auto r = st->bind_int64(5, now); !r) return std::unexpected(r.error());
  } else {
    if (auto r = st->bind_null(5); !r) return std::unexpected(r.error());
  }
  if (auto r = st->bind_int64(6, delivery_id); !r) return std::unexpected(r.error());
  return st->step_done();
}

// --- LLM Usage ---

Result<void> Repository::record_llm_usage(const LlmUsageRecord& u) {
  auto st = conn_.prepare(
      "INSERT INTO llm_usage(user_id, feed_id, preset_name, model, prompt_tokens, "
      "completion_tokens, latency_ms, succeeded, error_message, created_at) "
      "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, u.user_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_opt_int64(2, u.feed_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(3, u.preset_name); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(4, u.model); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(5, u.prompt_tokens); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(6, u.completion_tokens); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(7, u.latency_ms); !r) return std::unexpected(r.error());
  if (auto r = st->bind_bool(8, u.succeeded); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(9, u.error_message); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(10, u.created_at); !r) return std::unexpected(r.error());
  return st->step_done();
}

Result<std::int64_t> Repository::count_user_llm_calls_since(std::int64_t user_id,
                                                            std::int64_t since_epoch) {
  auto st = conn_.prepare("SELECT COUNT(*) FROM llm_usage WHERE user_id = ? AND created_at >= ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, user_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(2, since_epoch); !r) return std::unexpected(r.error());
  auto row = st->step();
  if (!row) return std::unexpected(row.error());
  return *row ? st->col_int64(0) : 0;
}

// --- Admin & Audit ---

Result<std::vector<UserAdminSummary>> Repository::admin_list_users(std::string_view search,
                                                                   int limit, int offset,
                                                                   std::int64_t now) {
  const std::int64_t day_ago = (now > 0 ? now : time_util::now_epoch_sec()) - 86400;
  std::string sql =
      "SELECT u.id, u.issuer, u.subject, u.email, u.display_name, u.avatar_url, u.role, "
      "u.is_active, u.created_at, u.last_login_at, "
      "(SELECT COUNT(*) FROM feeds f WHERE f.user_id = u.id), "
      "(SELECT COUNT(*) FROM webhooks w WHERE w.user_id = u.id), "
      "(SELECT COUNT(*) FROM deliveries d WHERE d.user_id = u.id), "
      "(SELECT COUNT(*) FROM llm_usage l WHERE l.user_id = u.id AND l.created_at >= ?) "
      "FROM users u ";
  if (!search.empty()) {
    sql += "WHERE u.email LIKE ? OR u.display_name LIKE ? OR u.subject LIKE ? ";
  }
  sql += "ORDER BY u.id ASC LIMIT ? OFFSET ?;";

  auto st = conn_.prepare(sql);
  if (!st) return std::unexpected(st.error());
  int idx = 1;
  if (auto r = st->bind_int64(idx++, day_ago); !r) return std::unexpected(r.error());
  if (!search.empty()) {
    const std::string pat = "%" + std::string(search) + "%";
    if (auto r = st->bind_text(idx++, pat); !r) return std::unexpected(r.error());
    if (auto r = st->bind_text(idx++, pat); !r) return std::unexpected(r.error());
    if (auto r = st->bind_text(idx++, pat); !r) return std::unexpected(r.error());
  }
  if (auto r = st->bind_int(idx++, limit); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int(idx++, offset); !r) return std::unexpected(r.error());

  std::vector<UserAdminSummary> out;
  while (true) {
    auto row = st->step();
    if (!row) return std::unexpected(row.error());
    if (!*row) break;
    UserAdminSummary s;
    s.user = read_user(*st, 0);
    s.feed_count = st->col_int64(10);
    s.webhook_count = st->col_int64(11);
    s.delivery_count = st->col_int64(12);
    s.llm_calls_24h = st->col_int64(13);
    out.push_back(std::move(s));
  }
  return out;
}

Result<std::optional<UserAdminSummary>> Repository::admin_get_user(std::int64_t user_id,
                                                                   std::int64_t now) {
  const std::int64_t day_ago = (now > 0 ? now : time_util::now_epoch_sec()) - 86400;
  auto st = conn_.prepare(
      "SELECT u.id, u.issuer, u.subject, u.email, u.display_name, u.avatar_url, u.role, "
      "u.is_active, u.created_at, u.last_login_at, "
      "(SELECT COUNT(*) FROM feeds f WHERE f.user_id = u.id), "
      "(SELECT COUNT(*) FROM webhooks w WHERE w.user_id = u.id), "
      "(SELECT COUNT(*) FROM deliveries d WHERE d.user_id = u.id), "
      "(SELECT COUNT(*) FROM llm_usage l WHERE l.user_id = u.id AND l.created_at >= ?) "
      "FROM users u WHERE u.id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, day_ago); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(2, user_id); !r) return std::unexpected(r.error());
  auto row = st->step();
  if (!row) return std::unexpected(row.error());
  if (!*row) return std::optional<UserAdminSummary>{std::nullopt};
  UserAdminSummary s;
  s.user = read_user(*st, 0);
  s.feed_count = st->col_int64(10);
  s.webhook_count = st->col_int64(11);
  s.delivery_count = st->col_int64(12);
  s.llm_calls_24h = st->col_int64(13);
  return std::optional<UserAdminSummary>{std::move(s)};
}

Result<std::optional<User>> Repository::admin_update_user(std::int64_t user_id,
                                                          std::optional<UserRole> role,
                                                          std::optional<bool> is_active) {
  Transaction tx(conn_);
  if (auto r = tx.begin(); !r) return std::unexpected(r.error());

  auto cur = get_user_by_id(user_id);
  if (!cur) return std::unexpected(cur.error());
  if (!*cur) {
    return std::optional<User>{std::nullopt};
  }

  User updated = **cur;
  if (role) updated.role = *role;
  if (is_active) updated.is_active = *is_active;

  auto st = conn_.prepare("UPDATE users SET role = ?, is_active = ? WHERE id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_text(1, to_string(updated.role)); !r) return std::unexpected(r.error());
  if (auto r = st->bind_bool(2, updated.is_active); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(3, user_id); !r) return std::unexpected(r.error());
  if (auto r = st->step_done(); !r) return std::unexpected(r.error());

  if (is_active && !*is_active) {
    if (auto r = delete_user_sessions(user_id); !r) return std::unexpected(r.error());
  }

  if (auto r = tx.commit(); !r) return std::unexpected(r.error());
  return std::optional<User>{std::move(updated)};
}

Result<std::vector<AdminFeedSummary>> Repository::admin_list_feeds(
    std::optional<std::int64_t> user_id, std::string_view search, int limit, int offset) {
  std::string sql =
      "SELECT " + std::string(kAdminFeedJoinedCols) +
      " FROM feeds f "
      "JOIN users u ON u.id = f.user_id "
      "LEFT JOIN webhooks w ON w.id = f.webhook_id";

  bool has_where = false;
  if (user_id) {
    sql += " WHERE f.user_id = ?";
    has_where = true;
  }
  if (!search.empty()) {
    sql += has_where ? " AND " : " WHERE ";
    sql += "(f.name LIKE ? OR f.feed_url LIKE ? OR f.site_url LIKE ? "
           "OR f.filter_expr LIKE ? OR f.title_expr LIKE ? OR f.description_expr LIKE ? "
           "OR u.display_name LIKE ? OR u.email LIKE ? OR u.subject LIKE ?)";
  }
  sql += " ORDER BY f.updated_at DESC, f.id DESC LIMIT ? OFFSET ?;";

  auto st = conn_.prepare(sql);
  if (!st) return std::unexpected(st.error());
  int idx = 1;
  if (user_id) {
    if (auto r = st->bind_int64(idx++, *user_id); !r) return std::unexpected(r.error());
  }
  if (!search.empty()) {
    const std::string pat = "%" + std::string(search) + "%";
    for (int i = 0; i < 9; ++i) {
      if (auto r = st->bind_text(idx++, pat); !r) return std::unexpected(r.error());
    }
  }
  if (auto r = st->bind_int(idx++, limit); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int(idx++, offset); !r) return std::unexpected(r.error());

  std::vector<AdminFeedSummary> out;
  while (true) {
    auto row = st->step();
    if (!row) return std::unexpected(row.error());
    if (!*row) break;
    out.push_back(read_admin_feed(*st));
  }
  return out;
}

Result<std::optional<AdminFeedSummary>> Repository::admin_get_feed(std::int64_t feed_id) {
  auto st = conn_.prepare(
      "SELECT " + std::string(kAdminFeedJoinedCols) +
      " FROM feeds f "
      "JOIN users u ON u.id = f.user_id "
      "LEFT JOIN webhooks w ON w.id = f.webhook_id "
      "WHERE f.id = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, feed_id); !r) return std::unexpected(r.error());
  auto row = st->step();
  if (!row) return std::unexpected(row.error());
  if (!*row) return std::optional<AdminFeedSummary>{std::nullopt};
  return std::optional<AdminFeedSummary>{read_admin_feed(*st)};
}

Result<std::vector<SeenArticle>> Repository::admin_list_feed_articles(std::int64_t feed_id,
                                                                      int limit, int offset) {
  auto st = conn_.prepare(
      "SELECT " + std::string(kSeenArticleCols) +
      " FROM seen_articles WHERE feed_id = ? "
      "ORDER BY first_seen_at DESC, id DESC LIMIT ? OFFSET ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int64(1, feed_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int(2, limit); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int(3, offset); !r) return std::unexpected(r.error());
  std::vector<SeenArticle> out;
  while (true) {
    auto row = st->step();
    if (!row) return std::unexpected(row.error());
    if (!*row) break;
    out.push_back(read_seen_article(*st));
  }
  return out;
}

Result<GlobalStats> Repository::admin_get_global_stats(std::int64_t now) {
  const std::int64_t day_ago = now - 86400;
  auto st = conn_.prepare(
      "SELECT "
      "(SELECT COUNT(*) FROM users), "
      "(SELECT COUNT(*) FROM users WHERE is_active = 1), "
      "(SELECT COUNT(*) FROM feeds), "
      "(SELECT COUNT(*) FROM feeds WHERE is_enabled = 1), "
      "(SELECT COUNT(*) FROM feeds WHERE consecutive_failures > 0), "
      "(SELECT COUNT(*) FROM webhooks), "
      "(SELECT COUNT(*) FROM deliveries WHERE status IN ('pending', 'retrying')), "
      "(SELECT COUNT(*) FROM deliveries WHERE status = 'failed' AND created_at >= ?), "
      "(SELECT COUNT(*) FROM deliveries WHERE status = 'succeeded' AND created_at >= ?), "
      "(SELECT COUNT(*) FROM llm_usage WHERE created_at >= ?), "
      "(SELECT COUNT(*) FROM llm_usage WHERE succeeded = 0 AND created_at >= ?);");
  if (!st) return std::unexpected(st.error());
  for (int i = 1; i <= 4; ++i) {
    if (auto r = st->bind_int64(i, day_ago); !r) return std::unexpected(r.error());
  }
  auto row = st->step();
  if (!row) return std::unexpected(row.error());
  GlobalStats gs;
  if (*row) {
    gs.total_users = st->col_int64(0);
    gs.active_users = st->col_int64(1);
    gs.total_feeds = st->col_int64(2);
    gs.enabled_feeds = st->col_int64(3);
    gs.failing_feeds = st->col_int64(4);
    gs.total_webhooks = st->col_int64(5);
    gs.pending_deliveries = st->col_int64(6);
    gs.failed_deliveries_24h = st->col_int64(7);
    gs.succeeded_deliveries_24h = st->col_int64(8);
    gs.llm_calls_24h = st->col_int64(9);
    gs.llm_errors_24h = st->col_int64(10);
  }
  return gs;
}

Result<void> Repository::insert_audit_log(const AuditLog& log) {
  auto st = conn_.prepare(
      "INSERT INTO audit_logs(actor_user_id, action, target_type, target_id, detail_json, "
      "created_at) VALUES(?, ?, ?, ?, ?, ?);");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_opt_int64(1, log.actor_user_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(2, log.action); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(3, log.target_type); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(4, log.target_id); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(5, log.detail_json); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(6, log.created_at > 0 ? log.created_at : time_util::now_epoch_sec());
      !r) {
    return std::unexpected(r.error());
  }
  return st->step_done();
}

Result<std::vector<AuditLog>> Repository::admin_list_audit_logs(int limit, int offset) {
  auto st = conn_.prepare(
      "SELECT id, actor_user_id, action, target_type, target_id, detail_json, created_at "
      "FROM audit_logs ORDER BY id DESC LIMIT ? OFFSET ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_int(1, limit); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int(2, offset); !r) return std::unexpected(r.error());
  std::vector<AuditLog> out;
  while (true) {
    auto row = st->step();
    if (!row) return std::unexpected(row.error());
    if (!*row) break;
    AuditLog l;
    l.id = st->col_int64(0);
    l.actor_user_id = st->col_opt_int64(1);
    l.action = st->col_text(2);
    l.target_type = st->col_text(3);
    l.target_id = st->col_text(4);
    l.detail_json = st->col_text(5);
    l.created_at = st->col_int64(6);
    out.push_back(std::move(l));
  }
  return out;
}

Result<std::optional<std::string>> Repository::get_app_setting(std::string_view key) {
  auto st = conn_.prepare("SELECT value_json FROM app_settings WHERE key = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_text(1, key); !r) return std::unexpected(r.error());
  auto row = st->step();
  if (!row) return std::unexpected(row.error());
  if (!*row) return std::optional<std::string>{std::nullopt};
  return std::optional<std::string>{st->col_text(0)};
}

Result<void> Repository::set_app_setting(std::string_view key, std::string_view value_json,
                                         std::optional<std::int64_t> updated_by,
                                         std::int64_t now) {
  auto st = conn_.prepare(
      "INSERT INTO app_settings(key, value_json, updated_by, updated_at) VALUES(?, ?, ?, ?) "
      "ON CONFLICT(key) DO UPDATE SET value_json = excluded.value_json, "
      "updated_by = excluded.updated_by, updated_at = excluded.updated_at;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_text(1, key); !r) return std::unexpected(r.error());
  if (auto r = st->bind_text(2, value_json); !r) return std::unexpected(r.error());
  if (auto r = st->bind_opt_int64(3, updated_by); !r) return std::unexpected(r.error());
  if (auto r = st->bind_int64(4, now > 0 ? now : time_util::now_epoch_sec()); !r) {
    return std::unexpected(r.error());
  }
  return st->step_done();
}

Result<void> Repository::delete_app_setting(std::string_view key) {
  auto st = conn_.prepare("DELETE FROM app_settings WHERE key = ?;");
  if (!st) return std::unexpected(st.error());
  if (auto r = st->bind_text(1, key); !r) return std::unexpected(r.error());
  return st->step_done();
}

Result<void> Repository::cleanup_expired(std::int64_t now, std::int64_t delivery_retention_days) {
  Transaction tx(conn_);
  if (auto r = tx.begin(); !r) return std::unexpected(r.error());

  auto s1 = conn_.prepare("DELETE FROM sessions WHERE expires_at <= ?;");
  if (!s1) return std::unexpected(s1.error());
  if (auto r = s1->bind_int64(1, now); !r) return std::unexpected(r.error());
  if (auto r = s1->step_done(); !r) return std::unexpected(r.error());

  auto s2 = conn_.prepare("DELETE FROM oauth_states WHERE expires_at <= ?;");
  if (!s2) return std::unexpected(s2.error());
  if (auto r = s2->bind_int64(1, now); !r) return std::unexpected(r.error());
  if (auto r = s2->step_done(); !r) return std::unexpected(r.error());

  const std::int64_t cutoff = now - delivery_retention_days * 86400;
  auto s3 = conn_.prepare(
      "DELETE FROM deliveries WHERE status IN ('succeeded', 'failed') AND created_at < ?;");
  if (!s3) return std::unexpected(s3.error());
  if (auto r = s3->bind_int64(1, cutoff); !r) return std::unexpected(r.error());
  if (auto r = s3->step_done(); !r) return std::unexpected(r.error());

  auto s4 = conn_.prepare("DELETE FROM llm_usage WHERE created_at < ?;");
  if (!s4) return std::unexpected(s4.error());
  if (auto r = s4->bind_int64(1, cutoff); !r) return std::unexpected(r.error());
  if (auto r = s4->step_done(); !r) return std::unexpected(r.error());

  return tx.commit();
}

Result<void> Repository::ping() {
  auto st = conn_.prepare("SELECT 1;");
  if (!st) return std::unexpected(st.error());
  auto row = st->step();
  if (!row) return std::unexpected(row.error());
  return {};
}

}  // namespace rsscat::db
