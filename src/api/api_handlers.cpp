#include <api/api_handlers.hpp>

#include <article/article_fetcher.hpp>
#include <common/error.hpp>
#include <common/net.hpp>
#include <common/time.hpp>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rsscat::api {

namespace {

namespace asio = boost::asio;

std::string trim_ws(std::string_view s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
  return std::string(s);
}

int parse_limit(const http::Request& req, int default_val = 50, int max_val = 200) {
  if (auto v = req.query_int64("limit")) {
    return static_cast<int>(std::clamp<std::int64_t>(*v, 1, max_val));
  }
  return default_val;
}

int parse_offset(const http::Request& req) {
  if (auto v = req.query_int64("offset")) {
    return static_cast<int>(std::max<std::int64_t>(0, *v));
  }
  return 0;
}

nlohmann::json user_to_json(const db::User& u) {
  return {
      {"id", u.id},
      {"issuer", u.issuer},
      {"subject", u.subject},
      {"email", u.email},
      {"display_name", u.display_name},
      {"avatar_url", u.avatar_url},
      {"role", std::string(db::to_string(u.role))},
      {"is_active", u.is_active},
      {"created_at", u.created_at},
      {"last_login_at", u.last_login_at},
  };
}

nlohmann::json user_admin_summary_to_json(const db::UserAdminSummary& s) {
  nlohmann::json j = user_to_json(s.user);
  j["feed_count"] = s.feed_count;
  j["webhook_count"] = s.webhook_count;
  j["delivery_count"] = s.delivery_count;
  j["llm_calls_24h"] = s.llm_calls_24h;
  return j;
}

nlohmann::json webhook_to_json(const db::Webhook& w) {
  nlohmann::json hdrs = nlohmann::json::parse(w.headers_json, nullptr, false);
  if (hdrs.is_discarded() || !hdrs.is_object()) hdrs = nlohmann::json::object();
  return {
      {"id", w.id},
      {"name", w.name},
      {"url", w.url},
      {"http_method", w.http_method},
      {"headers", std::move(hdrs)},
      {"body_template", w.body_template},
      {"has_signing_secret", !w.signing_secret.empty()},
      {"timeout_ms", w.timeout_ms},
      {"is_enabled", w.is_enabled},
      {"is_shared", w.is_shared},
      {"is_default", w.is_default},
      {"created_at", w.created_at},
      {"updated_at", w.updated_at},
  };
}

nlohmann::json channel_to_json(const db::Webhook& w) {
  return {
      {"id", w.id},
      {"name", w.name},
      {"is_default", w.is_default},
      {"is_enabled", w.is_enabled},
  };
}

nlohmann::json feed_to_json(const db::Feed& f) {
  nlohmann::json custom_ns = nlohmann::json::parse(f.custom_namespaces_json, nullptr, false);
  if (custom_ns.is_discarded() || !custom_ns.is_object()) custom_ns = nlohmann::json::object();
  nlohmann::json j = {
      {"id", f.id},
      {"webhook_id", f.webhook_id ? nlohmann::json(*f.webhook_id) : nlohmann::json(nullptr)},
      {"name", f.name},
      {"feed_url", f.feed_url},
      {"site_url", f.site_url},
      {"interval_seconds", f.interval_seconds},
      {"is_enabled", f.is_enabled},
      {"skip_initial_items", f.skip_initial_items},
      {"notify_on_update", f.notify_on_update},
      {"filter_expr", f.filter_expr},
      {"title_expr", f.title_expr},
      {"description_expr", f.description_expr},
      {"custom_namespaces", std::move(custom_ns)},
      {"is_seeded", f.is_seeded},
      {"next_fetch_at", f.next_fetch_at},
      {"last_fetch_at", f.last_fetch_at ? nlohmann::json(*f.last_fetch_at) : nlohmann::json(nullptr)},
      {"last_success_at",
       f.last_success_at ? nlohmann::json(*f.last_success_at) : nlohmann::json(nullptr)},
      {"last_error", f.last_error},
      {"consecutive_failures", f.consecutive_failures},
      {"created_at", f.created_at},
      {"updated_at", f.updated_at},
  };
  return j;
}

nlohmann::json admin_feed_to_json(const db::AdminFeedSummary& s) {
  nlohmann::json j = feed_to_json(s.feed);
  j["user_id"] = s.feed.user_id;
  j["owner"] = {
      {"id", s.feed.user_id},
      {"display_name", s.owner_display_name},
      {"email", s.owner_email},
      {"subject", s.owner_subject},
      {"avatar_url", s.owner_avatar_url},
      {"role", std::string(db::to_string(s.owner_role))},
      {"is_active", s.owner_is_active},
  };
  j["channel_name"] = s.channel_name;
  j["is_shared_channel"] = s.webhook_is_shared;
  return j;
}

nlohmann::json seen_article_to_json(const db::SeenArticle& a) {
  nlohmann::json custom_attrs = nlohmann::json::parse(a.custom_attributes_json, nullptr, false);
  if (custom_attrs.is_discarded() || !custom_attrs.is_object()) {
    custom_attrs = nlohmann::json::object();
  }
  return {
      {"id", a.id},
      {"feed_id", a.feed_id},
      {"identity_key", a.identity_key},
      {"article_url", a.article_url},
      {"raw_title", a.raw_title},
      {"published_at", a.published_at ? nlohmann::json(*a.published_at) : nlohmann::json(nullptr)},
      {"matched", a.matched},
      {"rendered_title", a.rendered_title},
      {"rendered_description", a.rendered_description},
      {"eval_error", a.eval_error},
      {"custom_attributes", std::move(custom_attrs)},
      {"first_seen_at", a.first_seen_at},
      {"last_seen_at", a.last_seen_at},
  };
}

nlohmann::json delivery_to_json(const db::Delivery& d, bool include_transport_details) {
  const bool redact = d.webhook_is_shared && !include_transport_details;
  nlohmann::json hdrs = nlohmann::json::object();
  if (!redact) {
    hdrs = nlohmann::json::parse(d.request_headers_json, nullptr, false);
    if (hdrs.is_discarded() || !hdrs.is_object()) hdrs = nlohmann::json::object();
  }
  return {
      {"id", d.id},
      {"feed_id", d.feed_id},
      {"article_id", d.article_id ? nlohmann::json(*d.article_id) : nlohmann::json(nullptr)},
      {"webhook_id", d.webhook_id ? nlohmann::json(*d.webhook_id) : nlohmann::json(nullptr)},
      {"article_title", d.article_title},
      {"article_url", d.article_url},
      {"channel_name", d.channel_name},
      {"is_shared_channel", d.webhook_is_shared},
      {"target_url", redact ? std::string{} : d.target_url},
      {"http_method", redact ? std::string{} : d.http_method},
      {"request_headers", std::move(hdrs)},
      {"request_body", redact ? std::string{} : d.request_body},
      {"signed", redact ? false : !d.signing_secret.empty()},
      {"timeout_ms", redact ? std::int64_t{0} : d.timeout_ms},
      {"status", d.status},
      {"attempt_count", d.attempt_count},
      {"max_attempts", d.max_attempts},
      {"next_attempt_at", d.next_attempt_at},
      {"last_http_status",
       (!redact && d.last_http_status) ? nlohmann::json(*d.last_http_status)
                                       : nlohmann::json(nullptr)},
      {"last_error",
       redact ? (d.last_error.empty() ? std::string{} : std::string("群推送暂时失败，可点击重试或联系管理员"))
              : d.last_error},
      {"created_at", d.created_at},
      {"completed_at", d.completed_at ? nlohmann::json(*d.completed_at) : nlohmann::json(nullptr)},
  };
}

nlohmann::json audit_log_to_json(const db::AuditLog& l) {
  nlohmann::json detail = nlohmann::json::parse(l.detail_json, nullptr, false);
  if (detail.is_discarded()) detail = l.detail_json;
  return {
      {"id", l.id},
      {"actor_user_id",
       l.actor_user_id ? nlohmann::json(*l.actor_user_id) : nlohmann::json(nullptr)},
      {"action", l.action},
      {"target_type", l.target_type},
      {"target_id", l.target_id},
      {"detail", std::move(detail)},
      {"created_at", l.created_at},
  };
}

asio::awaitable<Result<http::AuthContext>> require_auth(const AppContext& ctx,
                                                        const http::Request& req,
                                                        bool check_csrf) {
  auto auth = co_await ctx.oauth->authenticate(req);
  if (!auth) co_return std::unexpected(auth.error());
  if (!auth->has_value()) {
    co_return make_error(ErrorCode::Unauthorized, "authentication required");
  }
  if (check_csrf) {
    if (auto c = ctx.oauth->verify_csrf(req, **auth); !c) {
      co_return std::unexpected(c.error());
    }
  }
  co_return **auth;
}

asio::awaitable<Result<http::AuthContext>> require_admin(const AppContext& ctx,
                                                         const http::Request& req,
                                                         bool check_csrf) {
  auto auth = co_await require_auth(ctx, req, check_csrf);
  if (!auth) co_return std::unexpected(auth.error());
  if (auth->user.role != db::UserRole::Admin) {
    co_return make_error(ErrorCode::Forbidden, "admin privileges required");
  }
  co_return *auth;
}

bool is_valid_ns_prefix(std::string_view pfx) noexcept {
  if (pfx.empty() || pfx.size() > 32) return false;
  const auto is_start = [](unsigned char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
  };
  const auto is_rest = [](unsigned char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
           c == '_' || c == '.' || c == '-';
  };
  if (!is_start(static_cast<unsigned char>(pfx.front()))) return false;
  for (std::size_t i = 1; i < pfx.size(); ++i) {
    if (!is_rest(static_cast<unsigned char>(pfx[i]))) return false;
  }
  std::string lower(pfx);
  std::ranges::transform(lower, lower.begin(),
                         [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return lower != "xml" && lower != "xmlns";
}

Result<void> parse_custom_namespaces_field(const nlohmann::json& body, std::string& out_json) {
  if (!body.contains("custom_namespaces")) {
    return {};
  }
  const auto& field = body["custom_namespaces"];
  if (field.is_null()) {
    out_json = "{}";
    return {};
  }
  if (!field.is_object()) {
    return make_error(ErrorCode::ValidationFailed, "'custom_namespaces' must be a JSON object");
  }
  if (field.size() > 32) {
    return make_error(ErrorCode::ValidationFailed,
                      "'custom_namespaces' supports at most 32 entries");
  }
  nlohmann::json normalized = nlohmann::json::object();
  for (auto it = field.begin(); it != field.end(); ++it) {
    const std::string pfx = trim_ws(it.key());
    if (!is_valid_ns_prefix(pfx)) {
      return make_error(ErrorCode::ValidationFailed,
                        "invalid namespace prefix '" + it.key() +
                            "': must match ^[A-Za-z_][A-Za-z0-9_.-]{0,31}$ and not be xml/xmlns");
    }
    if (!it.value().is_string()) {
      return make_error(ErrorCode::ValidationFailed,
                        "namespace URI for prefix '" + pfx + "' must be a string");
    }
    const std::string uri = trim_ws(it.value().get<std::string>());
    if (uri.empty() || uri.size() > 512) {
      return make_error(ErrorCode::ValidationFailed,
                        "namespace URI for prefix '" + pfx + "' must be 1..512 bytes");
    }
    normalized[pfx] = uri;
  }
  out_json = normalized.dump();
  return {};
}

Result<void> parse_headers_field(const nlohmann::json& body, std::string& out_headers_json) {
  if (body.contains("headers")) {
    if (body["headers"].is_null()) {
      out_headers_json = "{}";
      return {};
    }
    if (!body["headers"].is_object()) {
      return make_error(ErrorCode::ValidationFailed, "'headers' must be a JSON object");
    }
    out_headers_json = body["headers"].dump();
    return {};
  }
  if (body.contains("headers_json")) {
    if (!body["headers_json"].is_string()) {
      return make_error(ErrorCode::ValidationFailed, "'headers_json' must be a string");
    }
    out_headers_json = body["headers_json"].get<std::string>();
  }
  return {};
}

Result<void> validate_feed_fields(const AppContext& ctx, const db::Feed& f,
                                  nlohmann::json& warnings_out) {
  if (trim_ws(f.name).empty()) {
    return make_error(ErrorCode::ValidationFailed, "feed name is required");
  }
  if (f.name.size() > 160) {
    return make_error(ErrorCode::ValidationFailed, "feed name exceeds 160 characters");
  }
  auto parsed_url = net::parse_http_url(f.feed_url);
  if (!parsed_url) {
    return make_error(ErrorCode::ValidationFailed, "invalid feed_url: " + parsed_url.error().message);
  }
  if (!f.site_url.empty()) {
    auto s = net::parse_http_url(f.site_url);
    if (!s) {
      return make_error(ErrorCode::ValidationFailed, "invalid site_url: " + s.error().message);
    }
  }
  if (f.interval_seconds < ctx.config.security.min_poll_interval_seconds ||
      f.interval_seconds > ctx.config.security.max_poll_interval_seconds) {
    return make_error(ErrorCode::ValidationFailed,
                      "interval_seconds must be between " +
                          std::to_string(ctx.config.security.min_poll_interval_seconds) + " and " +
                          std::to_string(ctx.config.security.max_poll_interval_seconds));
  }

  dsl::RuleSet rules{f.filter_expr, f.title_expr, f.description_expr};
  auto val = ctx.dsl->validate(rules);
  if (!val.valid) {
    return make_error(ErrorCode::ValidationFailed, "DSL validation failed", val.to_json());
  }
  warnings_out = nlohmann::json::array();
  for (const auto& iss : val.issues) {
    if (iss.severity == "warning") {
      warnings_out.push_back({
          {"field", iss.field},
          {"line", iss.line},
          {"column", iss.column},
          {"message", iss.message},
      });
    }
  }
  return {};
}

std::optional<std::string> json_scalar_to_attr_string(const nlohmann::json& v) {
  if (v.is_string()) return v.get<std::string>();
  if (v.is_boolean()) return v.get<bool>() ? "true" : "false";
  if (v.is_number_integer()) return std::to_string(v.get<std::int64_t>());
  if (v.is_number_unsigned()) return std::to_string(v.get<std::uint64_t>());
  if (v.is_number_float()) return v.dump();
  return std::nullopt;
}

void parse_ns_object(const nlohmann::json& obj, std::map<std::string, std::string>& dst) {
  if (!obj.is_object()) return;
  for (auto it = obj.begin(); it != obj.end(); ++it) {
    if (!it.value().is_string()) continue;
    const std::string pfx = trim_ws(it.key());
    const std::string uri = trim_ws(it.value().get<std::string>());
    if (!pfx.empty() && !uri.empty()) {
      dst[pfx] = uri;
    }
  }
}

void append_custom_attr_from_kv(std::string_view raw_key, std::string_view raw_val,
                                const std::map<std::string, std::string>& local_ns,
                                const std::map<std::string, std::string>& configured_ns,
                                std::vector<dsl::CustomAttrEntry>& dst) {
  const std::string key = trim_ws(raw_key);
  if (key.empty()) return;
  const std::string val = trim_ws(raw_val);

  auto resolve_uri = [&](const std::string& pfx) -> std::string {
    if (pfx.empty()) return "";
    if (auto it = local_ns.find(pfx); it != local_ns.end()) return it->second;
    if (auto it = configured_ns.find(pfx); it != configured_ns.end()) return it->second;
    return "";
  };

  dsl::CustomAttrEntry entry;
  entry.value = val;
  entry.is_flag = val.empty();

  if (key.front() == '{') {
    const auto close_pos = key.find('}');
    if (close_pos != std::string::npos && close_pos > 1 && close_pos + 1 < key.size()) {
      entry.namespace_uri = key.substr(1, close_pos - 1);
      const std::string rem = key.substr(close_pos + 1);
      if (const auto at_pos = rem.find('@'); at_pos != std::string::npos && at_pos + 1 < rem.size()) {
        entry.parent_element = rem.substr(0, at_pos);
        entry.parent_ns_uri = entry.namespace_uri;
        entry.local_name = rem.substr(at_pos + 1);
      } else {
        entry.local_name = rem;
      }
      dst.push_back(std::move(entry));
      return;
    }
  }

  if (const auto at_pos = key.find('@'); at_pos != std::string::npos && at_pos > 0 && at_pos + 1 < key.size()) {
    const std::string parent_part = key.substr(0, at_pos);
    const std::string attr_part = key.substr(at_pos + 1);
    if (const auto pcolon = parent_part.find(':'); pcolon != std::string::npos) {
      entry.parent_prefix = parent_part.substr(0, pcolon);
      entry.parent_element = parent_part.substr(pcolon + 1);
      entry.parent_ns_uri = resolve_uri(entry.parent_prefix);
    } else {
      entry.parent_element = parent_part;
    }
    if (const auto acolon = attr_part.find(':'); acolon != std::string::npos) {
      entry.prefix = attr_part.substr(0, acolon);
      entry.local_name = attr_part.substr(acolon + 1);
      entry.namespace_uri = resolve_uri(entry.prefix);
    } else {
      entry.prefix = entry.parent_prefix;
      entry.namespace_uri = entry.parent_ns_uri;
      entry.local_name = attr_part;
    }
    dst.push_back(std::move(entry));
    return;
  }

  if (const auto colon = key.find(':'); colon != std::string::npos && colon > 0 && colon + 1 < key.size()) {
    entry.prefix = key.substr(0, colon);
    entry.local_name = key.substr(colon + 1);
    entry.namespace_uri = resolve_uri(entry.prefix);
  } else {
    entry.local_name = key;
  }
  dst.push_back(std::move(entry));
}

void parse_custom_attrs_obj(const nlohmann::json& src,
                            const std::map<std::string, std::string>& local_ns,
                            const std::map<std::string, std::string>& configured_ns,
                            std::vector<dsl::CustomAttrEntry>& dst) {
  auto ingest = [&](const nlohmann::json& obj) {
    if (!obj.is_object()) return;
    for (auto it = obj.begin(); it != obj.end(); ++it) {
      if (auto s = json_scalar_to_attr_string(it.value())) {
        append_custom_attr_from_kv(it.key(), *s, local_ns, configured_ns, dst);
      }
    }
  };
  if (src.contains("attrs") && src["attrs"].is_object()) {
    ingest(src["attrs"]);
  } else if (src.contains("custom_attributes") && src["custom_attributes"].is_object()) {
    ingest(src["custom_attributes"]);
  }
}

dsl::ArticleInput article_from_json(
    const nlohmann::json& j,
    const std::map<std::string, std::string>& configured_namespaces = {}) {
  dsl::ArticleInput a;
  a.id = j.value("id", "");
  a.title = j.value("title", "");
  a.link = j.value("link", "");
  a.summary = j.value("summary", "");
  a.content = j.value("content", "");
  a.plain_content = j.value("plain_content", "");
  if (a.plain_content.empty()) {
    a.plain_content = article::strip_html_to_text(!a.content.empty() ? a.content : a.summary);
  }
  if (a.summary.empty()) {
    a.summary = a.plain_content;
  }
  a.author = j.value("author", "");
  if (j.contains("authors") && j["authors"].is_array()) {
    for (const auto& el : j["authors"]) {
      if (el.is_string()) a.authors.push_back(el.get<std::string>());
    }
  }
  if (a.author.empty() && !a.authors.empty()) a.author = a.authors.front();
  if (a.authors.empty() && !a.author.empty()) a.authors.push_back(a.author);

  if (j.contains("tags") && j["tags"].is_array()) {
    for (const auto& el : j["tags"]) {
      if (el.is_string()) a.tags.push_back(el.get<std::string>());
    }
  }
  a.published_at = j.value("published_at", std::int64_t{0});
  a.updated_at = j.value("updated_at", std::int64_t{0});
  if (j.contains("word_count") && j["word_count"].is_number_integer()) {
    a.word_count = j["word_count"].get<std::int64_t>();
  } else {
    // Simple word count fallback
    std::int64_t words = 0;
    bool in_w = false;
    for (char c : a.plain_content) {
      bool ws = std::isspace(static_cast<unsigned char>(c)) != 0;
      if (!ws && !in_w) {
        ++words;
        in_w = true;
      } else if (ws) {
        in_w = false;
      }
    }
    a.word_count = words;
  }
  a.feed_title = j.value("feed_title", "");
  a.feed_url = j.value("feed_url", "");
  a.feed_link = j.value("feed_link", "");
  a.feed_language = j.value("feed_language", "");
  if (j.contains("feed") && j["feed"].is_object()) {
    const auto& fj = j["feed"];
    if (fj.contains("title") && fj["title"].is_string()) a.feed_title = fj["title"].get<std::string>();
    if (fj.contains("url") && fj["url"].is_string()) a.feed_url = fj["url"].get<std::string>();
    if (fj.contains("link") && fj["link"].is_string()) a.feed_link = fj["link"].get<std::string>();
    if (fj.contains("language") && fj["language"].is_string()) a.feed_language = fj["language"].get<std::string>();
    if (fj.contains("namespaces")) {
      parse_ns_object(fj["namespaces"], a.feed_namespaces);
    }
  }
  a.custom_namespaces = configured_namespaces;
  if (j.contains("namespaces")) {
    parse_ns_object(j["namespaces"], a.article_namespaces);
  }
  parse_custom_attrs_obj(j, a.article_namespaces, a.custom_namespaces, a.custom_attrs);
  if (j.contains("feed") && j["feed"].is_object()) {
    parse_custom_attrs_obj(j["feed"], a.feed_namespaces, a.custom_namespaces, a.feed_custom_attrs);
  }
  return a;
}

}  // namespace

http::Router build_router(std::shared_ptr<AppContext> ctx) {
  http::Router r;

  // --- Health ---
  r.add("GET", "/healthz", [ctx](http::Request&) -> asio::awaitable<http::Response> {
    auto ping = co_await ctx->db->exec([](db::Repository& repo) { return repo.ping(); });
    if (!ping) co_return http::Response::error(ping.error());
    co_return http::Response::json(200, {{"status", "ok"}, {"version", "0.3.0"}});
  });

  // --- Auth & Session ---
  r.add("GET", "/api/v1/auth/login", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    const std::string redir = req.query("redirect").value_or("");
    auto started = co_await ctx->oauth->begin_login(redir);
    if (!started) co_return http::Response::error(started.error());
    auto resp = http::Response::redirect(started->authorize_url, 302);
    resp.set_cookies.push_back(started->login_csrf_cookie_header);
    co_return resp;
  });

  r.add("GET", "/api/v1/auth/callback", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    if (auto err = req.query("error")) {
      const std::string desc = req.query("error_description").value_or(*err);
      co_return http::Response::error(
          Error{ErrorCode::Unauthorized, "OAuth provider rejected login: " + desc});
    }
    const auto code = req.query("code");
    const auto state = req.query("state");
    if (!code || !state) {
      co_return http::Response::error(
          Error{ErrorCode::InvalidArgument, "missing code or state parameter"});
    }
    const auto csrf_cookie = req.cookie(auth::OAuthService::kLoginCsrfCookieName);
    auto done = co_await ctx->oauth->complete_callback(*code, *state, csrf_cookie);
    if (!done) co_return http::Response::error(done.error());

    auto resp = http::Response::redirect(done->redirect_to, 302);
    resp.set_cookies.push_back(done->session_cookie_header);
    resp.set_cookies.push_back(done->clear_login_cookie_header);
    co_return resp;
  });

  r.add("POST", "/api/v1/auth/logout", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, true);
    if (!auth) co_return http::Response::error(auth.error());
    auto end_session_url = co_await ctx->oauth->logout(auth->raw_session_token);
    if (!end_session_url) co_return http::Response::error(end_session_url.error());
    nlohmann::json payload = {{"ok", true}};
    if (!end_session_url->empty()) {
      payload["end_session_url"] = *end_session_url;
    }
    auto resp = http::Response::json(200, payload);
    resp.set_cookies.push_back(ctx->oauth->make_clear_session_cookie());
    co_return resp;
  });

  r.add("GET", "/api/v1/me", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, false);
    if (!auth) co_return http::Response::error(auth.error());
    co_return http::Response::json(200, {
        {"user", user_to_json(auth->user)},
        {"csrf_token", auth->csrf_token},
        {"limits", {
            {"min_poll_interval_seconds", ctx->config.security.min_poll_interval_seconds},
            {"max_poll_interval_seconds", ctx->config.security.max_poll_interval_seconds},
            {"default_poll_interval_seconds", ctx->config.security.default_poll_interval_seconds},
            {"max_feeds_per_user", ctx->config.security.max_feeds_per_user},
            {"max_webhooks_per_user", ctx->config.security.max_webhooks_per_user},
            {"max_llm_calls_per_article", ctx->llm->max_calls_per_article()},
        }},
    });
  });

  // --- DSL Endpoints ---
  r.add("GET", "/api/v1/dsl/reference", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, false);
    if (!auth) co_return http::Response::error(auth.error());
    co_return http::Response::json(200, ctx->dsl->reference_json());
  });

  r.add("POST", "/api/v1/dsl/validate", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, true);
    if (!auth) co_return http::Response::error(auth.error());
    auto body = req.parse_json_body();
    if (!body) co_return http::Response::error(body.error());

    dsl::RuleSet rules;
    rules.filter_expr = body->value("filter_expr", "");
    rules.title_expr = body->value("title_expr", "");
    rules.description_expr = body->value("description_expr", "");
    co_return http::Response::json(200, ctx->dsl->validate(rules).to_json());
  });

  r.add("POST", "/api/v1/dsl/preview", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, true);
    if (!auth) co_return http::Response::error(auth.error());
    auto body = req.parse_json_body();
    if (!body) co_return http::Response::error(body.error());

    dsl::RuleSet rules;
    rules.filter_expr = body->value("filter_expr", "");
    rules.title_expr = body->value("title_expr", "");
    rules.description_expr = body->value("description_expr", "");

    auto val = ctx->dsl->validate(rules);
    if (!val.valid) {
      co_return http::Response::error(
          Error{ErrorCode::ValidationFailed, "DSL validation failed", val.to_json()});
    }

    const bool dry_run_llm = body->value("dry_run_llm", true);
    const int max_items = std::clamp(body->value("max_items", 3), 1, 10);

    const bool has_req_custom_ns = body->contains("custom_namespaces");
    std::string req_custom_ns_json = "{}";
    if (has_req_custom_ns) {
      if (auto nr = parse_custom_namespaces_field(*body, req_custom_ns_json); !nr) {
        co_return http::Response::error(nr.error());
      }
    }
    const auto req_custom_ns =
        has_req_custom_ns ? dsl::parse_namespaces_map(req_custom_ns_json)
                          : std::map<std::string, std::string>{};

    std::vector<dsl::ArticleInput> articles;
    std::optional<std::int64_t> feed_id_ctx;

    if (body->contains("article") && (*body)["article"].is_object()) {
      articles.push_back(article_from_json((*body)["article"], req_custom_ns));
    } else if (body->contains("feed_id") && (*body)["feed_id"].is_number_integer()) {
      const auto fid = (*body)["feed_id"].get<std::int64_t>();
      auto feed_res = co_await ctx->db->exec([uid = auth->user.id, fid](db::Repository& repo) {
        return repo.get_feed(uid, fid);
      });
      if (!feed_res) co_return http::Response::error(feed_res.error());
      if (!feed_res->has_value()) {
        co_return http::Response::error(Error{ErrorCode::NotFound, "feed not found"});
      }
      feed_id_ctx = fid;
      auto merged_ns = dsl::parse_namespaces_map((*feed_res)->custom_namespaces_json);
      if (has_req_custom_ns) {
        merged_ns = req_custom_ns;
      }
      auto fetched = co_await ctx->poller->fetch_sample_articles((*feed_res)->feed_url, max_items,
                                                                 std::move(merged_ns));
      if (!fetched) co_return http::Response::error(fetched.error());
      articles = std::move(*fetched);
    } else if (body->contains("feed_url") && (*body)["feed_url"].is_string()) {
      auto fetched = co_await ctx->poller->fetch_sample_articles(
          (*body)["feed_url"].get<std::string>(), max_items, req_custom_ns);
      if (!fetched) co_return http::Response::error(fetched.error());
      articles = std::move(*fetched);
    } else {
      co_return http::Response::error(Error{
          ErrorCode::InvalidArgument,
          "preview requires 'article' object, 'feed_id', or 'feed_url'",
      });
    }

    nlohmann::json results = nlohmann::json::array();
    for (const auto& art : articles) {
      dsl::EvalOptions opts;
      opts.user_id = auth->user.id;
      opts.feed_id = feed_id_ctx;
      opts.dry_run_llm = dry_run_llm;

      auto er = co_await ctx->dsl->evaluate(rules, art, opts);
      nlohmann::json detected_ns = nlohmann::json::object();
      for (const auto& [pfx, uri] : art.feed_namespaces) detected_ns[pfx] = uri;
      for (const auto& [pfx, uri] : art.article_namespaces) detected_ns[pfx] = uri;
      nlohmann::json entry = {
          {"article_title", art.title},
          {"article_link", art.link},
          {"custom_attributes", art.custom_attrs_to_json()},
          {"detected_namespaces", std::move(detected_ns)},
      };
      if (!er) {
        entry["ok"] = false;
        entry["error"] = er.error().message;
      } else {
        entry["ok"] = true;
        entry["matched"] = er->matched;
        entry["title"] = er->title;
        entry["description"] = er->description;
        entry["llm_calls"] = er->llm_calls;
        entry["fetched_article"] = er->fetched_article;
        entry["trace"] = er->trace;
      }
      results.push_back(std::move(entry));
    }

    co_return http::Response::json(200, {
        {"validation", val.to_json()},
        {"dry_run_llm", dry_run_llm},
        {"results", std::move(results)},
    });
  });

  // --- Shared Team Push Channels (non-sensitive view for all authenticated members) ---
  r.add("GET", "/api/v1/channels", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, false);
    if (!auth) co_return http::Response::error(auth.error());
    auto list = co_await ctx->db->exec([](db::Repository& repo) {
      return repo.list_shared_webhooks(true);
    });
    if (!list) co_return http::Response::error(list.error());
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& w : *list) arr.push_back(channel_to_json(w));
    co_return http::Response::json(200, {{"channels", std::move(arr)}});
  });

  // --- Webhooks (static routes BEFORE :id!) ---
  r.add("GET", "/api/v1/webhooks/presets", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, false);
    if (!auth) co_return http::Response::error(auth.error());
    co_return http::Response::json(200, {{"presets", webhook::presets_json()}});
  });

  r.add("GET", "/api/v1/webhooks", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, false);
    if (!auth) co_return http::Response::error(auth.error());
    const int limit = parse_limit(req);
    const int offset = parse_offset(req);
    const bool is_admin = auth->user.role == db::UserRole::Admin;
    auto list = co_await ctx->db->exec([uid = auth->user.id, is_admin, limit, offset](db::Repository& repo) {
      return is_admin ? repo.admin_list_webhooks(uid, limit, offset)
                      : repo.list_webhooks(uid, limit, offset);
    });
    if (!list) co_return http::Response::error(list.error());
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& w : *list) arr.push_back(webhook_to_json(w));
    co_return http::Response::json(200, {{"webhooks", std::move(arr)}});
  });

  r.add("POST", "/api/v1/webhooks", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, true);
    if (!auth) co_return http::Response::error(auth.error());
    auto body = req.parse_json_body();
    if (!body) co_return http::Response::error(body.error());

    const bool is_admin = auth->user.role == db::UserRole::Admin;
    const bool req_shared = body->value("is_shared", false);
    const bool req_default = body->value("is_default", false);
    if ((req_shared || req_default) && !is_admin) {
      co_return http::Response::error(
          Error{ErrorCode::Forbidden, "only admins can configure shared group channels"});
    }

    auto count = co_await ctx->db->exec([uid = auth->user.id](db::Repository& repo) {
      return repo.count_user_webhooks(uid);
    });
    if (!count) co_return http::Response::error(count.error());
    if (!is_admin && *count >= ctx->config.security.max_webhooks_per_user) {
      co_return http::Response::error(
          Error{ErrorCode::RateLimited, "maximum number of webhooks per user reached"});
    }

    const auto now = time_util::now_epoch_sec();
    db::Webhook wh;
    wh.user_id = auth->user.id;
    wh.name = body->value("name", "");
    wh.url = body->value("url", "");
    wh.http_method = body->value("http_method", "POST");
    wh.headers_json = "{}";
    if (auto hr = parse_headers_field(*body, wh.headers_json); !hr) {
      co_return http::Response::error(hr.error());
    }
    wh.body_template = body->value("body_template", webhook::default_body_template());
    wh.signing_secret = body->value("signing_secret", "");
    wh.timeout_ms = body->value("timeout_ms", std::int64_t{10000});
    wh.is_enabled = body->value("is_enabled", true);
    wh.is_default = req_default;
    wh.is_shared = req_shared || req_default;
    wh.created_at = now;
    wh.updated_at = now;

    if (auto v = webhook::validate_webhook(wh); !v) {
      co_return http::Response::error(v.error());
    }

    auto created = co_await ctx->db->exec([wh](db::Repository& repo) {
      return repo.create_webhook(wh);
    });
    if (!created) co_return http::Response::error(created.error());

    if (is_admin && created->is_shared) {
      db::AuditLog log;
      log.actor_user_id = auth->user.id;
      log.action = "admin.channel.create";
      log.target_type = "webhook";
      log.target_id = std::to_string(created->id);
      log.detail_json = nlohmann::json{
          {"name", created->name},
          {"is_default", created->is_default},
          {"is_enabled", created->is_enabled},
      }.dump();
      log.created_at = now;
      (void)co_await ctx->db->exec([log](db::Repository& repo) { return repo.insert_audit_log(log); });
    }

    co_return http::Response::json(201, {{"webhook", webhook_to_json(*created)}});
  });

  r.add("GET", "/api/v1/webhooks/:id", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, false);
    if (!auth) co_return http::Response::error(auth.error());
    const auto id = req.path_int64("id");
    if (!id) co_return http::Response::error(Error{ErrorCode::InvalidArgument, "invalid webhook id"});
    const bool is_admin = auth->user.role == db::UserRole::Admin;
    auto wh = co_await ctx->db->exec([uid = auth->user.id, wid = *id, is_admin](db::Repository& repo) {
      return is_admin ? repo.get_accessible_webhook(uid, wid) : repo.get_webhook(uid, wid);
    });
    if (!wh) co_return http::Response::error(wh.error());
    if (!wh->has_value()) {
      co_return http::Response::error(Error{ErrorCode::NotFound, "webhook not found"});
    }
    co_return http::Response::json(200, {{"webhook", webhook_to_json(**wh)}});
  });

  auto update_webhook_handler = [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, true);
    if (!auth) co_return http::Response::error(auth.error());
    const auto id = req.path_int64("id");
    if (!id) co_return http::Response::error(Error{ErrorCode::InvalidArgument, "invalid webhook id"});
    auto body = req.parse_json_body();
    if (!body) co_return http::Response::error(body.error());

    const bool is_admin = auth->user.role == db::UserRole::Admin;
    if (((body->contains("is_shared") && (*body)["is_shared"].is_boolean() && (*body)["is_shared"].get<bool>()) ||
         (body->contains("is_default") && (*body)["is_default"].is_boolean() && (*body)["is_default"].get<bool>())) &&
        !is_admin) {
      co_return http::Response::error(
          Error{ErrorCode::Forbidden, "only admins can configure shared group channels"});
    }

    auto existing = co_await ctx->db->exec([uid = auth->user.id, wid = *id, is_admin](db::Repository& repo) {
      return is_admin ? repo.get_accessible_webhook(uid, wid) : repo.get_webhook(uid, wid);
    });
    if (!existing) co_return http::Response::error(existing.error());
    if (!existing->has_value()) {
      co_return http::Response::error(Error{ErrorCode::NotFound, "webhook not found"});
    }

    db::Webhook wh = **existing;
    if (body->contains("name") && (*body)["name"].is_string()) wh.name = (*body)["name"].get<std::string>();
    if (body->contains("url") && (*body)["url"].is_string()) wh.url = (*body)["url"].get<std::string>();
    if (body->contains("http_method") && (*body)["http_method"].is_string()) {
      wh.http_method = (*body)["http_method"].get<std::string>();
    }
    if (auto hr = parse_headers_field(*body, wh.headers_json); !hr) {
      co_return http::Response::error(hr.error());
    }
    if (body->contains("body_template") && (*body)["body_template"].is_string()) {
      wh.body_template = (*body)["body_template"].get<std::string>();
    }
    if (body->contains("signing_secret")) {
      if ((*body)["signing_secret"].is_null()) {
        wh.signing_secret.clear();
      } else if ((*body)["signing_secret"].is_string()) {
        wh.signing_secret = (*body)["signing_secret"].get<std::string>();
      }
    }
    if (body->contains("timeout_ms") && (*body)["timeout_ms"].is_number_integer()) {
      wh.timeout_ms = (*body)["timeout_ms"].get<std::int64_t>();
    }
    if (body->contains("is_enabled") && (*body)["is_enabled"].is_boolean()) {
      wh.is_enabled = (*body)["is_enabled"].get<bool>();
    }
    if (is_admin && body->contains("is_shared") && (*body)["is_shared"].is_boolean()) {
      wh.is_shared = (*body)["is_shared"].get<bool>();
      if (!wh.is_shared) wh.is_default = false;
    }
    if (is_admin && body->contains("is_default") && (*body)["is_default"].is_boolean()) {
      wh.is_default = (*body)["is_default"].get<bool>();
      if (wh.is_default) wh.is_shared = true;
    }
    wh.updated_at = time_util::now_epoch_sec();

    if (auto v = webhook::validate_webhook(wh); !v) {
      co_return http::Response::error(v.error());
    }

    auto updated = co_await ctx->db->exec([uid = auth->user.id, wh, is_admin](db::Repository& repo) {
      return repo.update_webhook(uid, wh, is_admin);
    });
    if (!updated) co_return http::Response::error(updated.error());
    if (!updated->has_value()) {
      co_return http::Response::error(Error{ErrorCode::NotFound, "webhook not found"});
    }

    if (is_admin && ((*updated)->is_shared || existing->value().is_shared)) {
      db::AuditLog log;
      log.actor_user_id = auth->user.id;
      log.action = "admin.channel.update";
      log.target_type = "webhook";
      log.target_id = std::to_string((*updated)->id);
      log.detail_json = nlohmann::json{
          {"name", (*updated)->name},
          {"is_shared", (*updated)->is_shared},
          {"is_default", (*updated)->is_default},
          {"is_enabled", (*updated)->is_enabled},
      }.dump();
      log.created_at = time_util::now_epoch_sec();
      (void)co_await ctx->db->exec([log](db::Repository& repo) { return repo.insert_audit_log(log); });
    }

    co_return http::Response::json(200, {{"webhook", webhook_to_json(**updated)}});
  };
  r.add("PUT", "/api/v1/webhooks/:id", update_webhook_handler);
  r.add("PATCH", "/api/v1/webhooks/:id", update_webhook_handler);

  r.add("DELETE", "/api/v1/webhooks/:id", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, true);
    if (!auth) co_return http::Response::error(auth.error());
    const auto id = req.path_int64("id");
    if (!id) co_return http::Response::error(Error{ErrorCode::InvalidArgument, "invalid webhook id"});
    const bool is_admin = auth->user.role == db::UserRole::Admin;
    auto deleted = co_await ctx->db->exec([uid = auth->user.id, wid = *id, is_admin](db::Repository& repo) {
      return repo.delete_webhook(uid, wid, is_admin);
    });
    if (!deleted) co_return http::Response::error(deleted.error());
    if (!*deleted) {
      co_return http::Response::error(Error{ErrorCode::NotFound, "webhook not found"});
    }
    co_return http::Response::no_content();
  });

  r.add("POST", "/api/v1/webhooks/:id/test", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, true);
    if (!auth) co_return http::Response::error(auth.error());
    const auto id = req.path_int64("id");
    if (!id) co_return http::Response::error(Error{ErrorCode::InvalidArgument, "invalid webhook id"});
    const bool is_admin = auth->user.role == db::UserRole::Admin;
    auto wh = co_await ctx->db->exec([uid = auth->user.id, wid = *id, is_admin](db::Repository& repo) {
      return is_admin ? repo.get_accessible_webhook(uid, wid) : repo.get_webhook(uid, wid);
    });
    if (!wh) co_return http::Response::error(wh.error());
    if (!wh->has_value()) {
      co_return http::Response::error(Error{ErrorCode::NotFound, "webhook not found"});
    }
    auto res = co_await ctx->delivery_worker->send_test(**wh);
    if (!res) co_return http::Response::error(res.error());
    co_return http::Response::json(200, {
        {"ok", res->ok},
        {"http_status", res->http_status},
        {"latency_ms", res->latency_ms},
        {"response_snippet", res->response_snippet},
        {"error", res->error},
    });
  });

  // --- Feeds (static routes BEFORE :id!) ---
  r.add("POST", "/api/v1/feeds/discover", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, true);
    if (!auth) co_return http::Response::error(auth.error());
    auto body = req.parse_json_body();
    if (!body) co_return http::Response::error(body.error());
    const std::string url = body->value("url", "");
    if (url.empty()) {
      co_return http::Response::error(Error{ErrorCode::InvalidArgument, "'url' is required"});
    }
    auto disc = co_await ctx->poller->discover(url);
    if (!disc) co_return http::Response::error(disc.error());
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& d : *disc) {
      arr.push_back({
          {"url", d.url},
          {"title", d.title},
          {"format", d.format},
          {"mime_type", d.mime_type},
      });
    }
    co_return http::Response::json(200, {{"feeds", std::move(arr)}});
  });

  r.add("GET", "/api/v1/feeds", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, false);
    if (!auth) co_return http::Response::error(auth.error());
    const int limit = parse_limit(req);
    const int offset = parse_offset(req);
    auto list = co_await ctx->db->exec([uid = auth->user.id, limit, offset](db::Repository& repo) {
      return repo.list_feeds(uid, limit, offset);
    });
    if (!list) co_return http::Response::error(list.error());
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& f : *list) arr.push_back(feed_to_json(f));
    co_return http::Response::json(200, {{"feeds", std::move(arr)}});
  });

  r.add("POST", "/api/v1/feeds", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, true);
    if (!auth) co_return http::Response::error(auth.error());
    auto body = req.parse_json_body();
    if (!body) co_return http::Response::error(body.error());

    auto count = co_await ctx->db->exec([uid = auth->user.id](db::Repository& repo) {
      return repo.count_user_feeds(uid);
    });
    if (!count) co_return http::Response::error(count.error());
    if (*count >= ctx->config.security.max_feeds_per_user) {
      co_return http::Response::error(
          Error{ErrorCode::RateLimited, "maximum number of feeds per user reached"});
    }

    const auto now = time_util::now_epoch_sec();
    db::Feed f;
    f.user_id = auth->user.id;
    f.name = body->value("name", "");
    f.feed_url = body->value("feed_url", "");
    f.site_url = body->value("site_url", "");
    f.interval_seconds =
        body->value("interval_seconds", ctx->config.security.default_poll_interval_seconds);
    f.is_enabled = body->value("is_enabled", true);
    f.skip_initial_items = body->value("skip_initial_items", true);
    f.notify_on_update = body->value("notify_on_update", false);
    f.filter_expr = body->value("filter_expr", "");
    f.title_expr = body->value("title_expr", "");
    f.description_expr = body->value("description_expr", "");
    if (auto nr = parse_custom_namespaces_field(*body, f.custom_namespaces_json); !nr) {
      co_return http::Response::error(nr.error());
    }
    f.next_fetch_at = now;
    f.created_at = now;
    f.updated_at = now;

    if (body->contains("webhook_id")) {
      if (!(*body)["webhook_id"].is_null()) {
        if (!(*body)["webhook_id"].is_number_integer()) {
          co_return http::Response::error(Error{ErrorCode::ValidationFailed, "invalid webhook_id"});
        }
        f.webhook_id = (*body)["webhook_id"].get<std::int64_t>();
        auto wh = co_await ctx->db->exec([uid = auth->user.id, wid = *f.webhook_id](db::Repository& repo) {
          return repo.get_accessible_webhook(uid, wid);
        });
        if (!wh) co_return http::Response::error(wh.error());
        const bool usable = wh->has_value() &&
                            ((*wh)->user_id == auth->user.id || ((*wh)->is_shared && (*wh)->is_enabled));
        if (!usable) {
          co_return http::Response::error(
              Error{ErrorCode::ValidationFailed, "webhook_id does not exist or is not accessible"});
        }
      }
    } else {
      auto def_wh = co_await ctx->db->exec([](db::Repository& repo) {
        return repo.get_default_shared_webhook();
      });
      if (!def_wh) co_return http::Response::error(def_wh.error());
      if (def_wh->has_value()) {
        f.webhook_id = (*def_wh)->id;
      }
    }

    nlohmann::json warnings;
    if (auto v = validate_feed_fields(*ctx, f, warnings); !v) {
      co_return http::Response::error(v.error());
    }

    auto created = co_await ctx->db->exec([f](db::Repository& repo) {
      return repo.create_feed(f);
    });
    if (!created) co_return http::Response::error(created.error());
    if (ctx->poller) ctx->poller->notify();
    co_return http::Response::json(201, {
        {"feed", feed_to_json(*created)},
        {"dsl_warnings", std::move(warnings)},
    });
  });

  r.add("GET", "/api/v1/feeds/:id", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, false);
    if (!auth) co_return http::Response::error(auth.error());
    const auto id = req.path_int64("id");
    if (!id) co_return http::Response::error(Error{ErrorCode::InvalidArgument, "invalid feed id"});
    auto feed = co_await ctx->db->exec([uid = auth->user.id, fid = *id](db::Repository& repo) {
      return repo.get_feed(uid, fid);
    });
    if (!feed) co_return http::Response::error(feed.error());
    if (!feed->has_value()) {
      co_return http::Response::error(Error{ErrorCode::NotFound, "feed not found"});
    }
    co_return http::Response::json(200, {{"feed", feed_to_json(**feed)}});
  });

  auto update_feed_handler = [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, true);
    if (!auth) co_return http::Response::error(auth.error());
    const auto id = req.path_int64("id");
    if (!id) co_return http::Response::error(Error{ErrorCode::InvalidArgument, "invalid feed id"});
    auto body = req.parse_json_body();
    if (!body) co_return http::Response::error(body.error());

    auto existing = co_await ctx->db->exec([uid = auth->user.id, fid = *id](db::Repository& repo) {
      return repo.get_feed(uid, fid);
    });
    if (!existing) co_return http::Response::error(existing.error());
    if (!existing->has_value()) {
      co_return http::Response::error(Error{ErrorCode::NotFound, "feed not found"});
    }

    db::Feed f = **existing;
    if (body->contains("name") && (*body)["name"].is_string()) f.name = (*body)["name"].get<std::string>();
    if (body->contains("feed_url") && (*body)["feed_url"].is_string()) {
      f.feed_url = (*body)["feed_url"].get<std::string>();
    }
    if (body->contains("site_url") && (*body)["site_url"].is_string()) {
      f.site_url = (*body)["site_url"].get<std::string>();
    }
    if (body->contains("interval_seconds") && (*body)["interval_seconds"].is_number_integer()) {
      f.interval_seconds = (*body)["interval_seconds"].get<std::int64_t>();
    }
    if (body->contains("is_enabled") && (*body)["is_enabled"].is_boolean()) {
      f.is_enabled = (*body)["is_enabled"].get<bool>();
    }
    if (body->contains("skip_initial_items") && (*body)["skip_initial_items"].is_boolean()) {
      f.skip_initial_items = (*body)["skip_initial_items"].get<bool>();
    }
    if (body->contains("notify_on_update") && (*body)["notify_on_update"].is_boolean()) {
      f.notify_on_update = (*body)["notify_on_update"].get<bool>();
    }
    if (body->contains("filter_expr") && (*body)["filter_expr"].is_string()) {
      f.filter_expr = (*body)["filter_expr"].get<std::string>();
    }
    if (body->contains("title_expr") && (*body)["title_expr"].is_string()) {
      f.title_expr = (*body)["title_expr"].get<std::string>();
    }
    if (body->contains("description_expr") && (*body)["description_expr"].is_string()) {
      f.description_expr = (*body)["description_expr"].get<std::string>();
    }
    if (auto nr = parse_custom_namespaces_field(*body, f.custom_namespaces_json); !nr) {
      co_return http::Response::error(nr.error());
    }
    if (body->contains("webhook_id")) {
      if ((*body)["webhook_id"].is_null()) {
        f.webhook_id = std::nullopt;
      } else if ((*body)["webhook_id"].is_number_integer()) {
        const auto wid = (*body)["webhook_id"].get<std::int64_t>();
        auto wh = co_await ctx->db->exec([uid = auth->user.id, wid](db::Repository& repo) {
          return repo.get_accessible_webhook(uid, wid);
        });
        if (!wh) co_return http::Response::error(wh.error());
        const bool usable = wh->has_value() &&
                            ((*wh)->user_id == auth->user.id || ((*wh)->is_shared && (*wh)->is_enabled));
        if (!usable) {
          co_return http::Response::error(
              Error{ErrorCode::ValidationFailed, "webhook_id does not exist or is not accessible"});
        }
        f.webhook_id = wid;
      } else {
        co_return http::Response::error(Error{ErrorCode::ValidationFailed, "invalid webhook_id"});
      }
    }
    f.updated_at = time_util::now_epoch_sec();

    nlohmann::json warnings;
    if (auto v = validate_feed_fields(*ctx, f, warnings); !v) {
      co_return http::Response::error(v.error());
    }

    auto updated = co_await ctx->db->exec([uid = auth->user.id, f](db::Repository& repo) {
      return repo.update_feed(uid, f);
    });
    if (!updated) co_return http::Response::error(updated.error());
    if (!updated->has_value()) {
      co_return http::Response::error(Error{ErrorCode::NotFound, "feed not found"});
    }
    co_return http::Response::json(200, {
        {"feed", feed_to_json(**updated)},
        {"dsl_warnings", std::move(warnings)},
    });
  };
  r.add("PUT", "/api/v1/feeds/:id", update_feed_handler);
  r.add("PATCH", "/api/v1/feeds/:id", update_feed_handler);

  r.add("DELETE", "/api/v1/feeds/:id", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, true);
    if (!auth) co_return http::Response::error(auth.error());
    const auto id = req.path_int64("id");
    if (!id) co_return http::Response::error(Error{ErrorCode::InvalidArgument, "invalid feed id"});
    auto deleted = co_await ctx->db->exec([uid = auth->user.id, fid = *id](db::Repository& repo) {
      return repo.delete_feed(uid, fid);
    });
    if (!deleted) co_return http::Response::error(deleted.error());
    if (!*deleted) {
      co_return http::Response::error(Error{ErrorCode::NotFound, "feed not found"});
    }
    co_return http::Response::no_content();
  });

  r.add("POST", "/api/v1/feeds/:id/fetch", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, true);
    if (!auth) co_return http::Response::error(auth.error());
    const auto id = req.path_int64("id");
    if (!id) co_return http::Response::error(Error{ErrorCode::InvalidArgument, "invalid feed id"});

    auto feed = co_await ctx->db->exec([uid = auth->user.id, fid = *id](db::Repository& repo) {
      return repo.get_feed(uid, fid);
    });
    if (!feed) co_return http::Response::error(feed.error());
    if (!feed->has_value()) {
      co_return http::Response::error(Error{ErrorCode::NotFound, "feed not found"});
    }

    const bool sync_mode = (req.query("sync").value_or("false") == "true");
    if (sync_mode) {
      auto summary = co_await ctx->poller->poll_feed(**feed);
      if (!summary) co_return http::Response::error(summary.error());
      co_return http::Response::json(200, {
          {"not_modified", summary->not_modified},
          {"seeded", summary->seeded},
          {"items_parsed", summary->items_parsed},
          {"items_new", summary->items_new},
          {"items_matched", summary->items_matched},
          {"deliveries_enqueued", summary->deliveries_enqueued},
          {"eval_errors", summary->eval_errors},
          {"error", summary->error},
      });
    }

    const auto now = time_util::now_epoch_sec();
    auto sched = co_await ctx->db->exec([uid = auth->user.id, fid = *id, now](db::Repository& repo) {
      return repo.schedule_feed_now(uid, fid, now);
    });
    if (!sched) co_return http::Response::error(sched.error());
    if (ctx->poller) ctx->poller->notify();
    co_return http::Response::json(202, {{"scheduled", true}, {"feed_id", *id}});
  });

  r.add("GET", "/api/v1/feeds/:id/articles", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, false);
    if (!auth) co_return http::Response::error(auth.error());
    const auto id = req.path_int64("id");
    if (!id) co_return http::Response::error(Error{ErrorCode::InvalidArgument, "invalid feed id"});

    auto feed = co_await ctx->db->exec([uid = auth->user.id, fid = *id](db::Repository& repo) {
      return repo.get_feed(uid, fid);
    });
    if (!feed) co_return http::Response::error(feed.error());
    if (!feed->has_value()) {
      co_return http::Response::error(Error{ErrorCode::NotFound, "feed not found"});
    }

    const int limit = parse_limit(req);
    const int offset = parse_offset(req);
    auto arts = co_await ctx->db->exec([uid = auth->user.id, fid = *id, limit, offset](db::Repository& repo) {
      return repo.list_feed_articles(uid, fid, limit, offset);
    });
    if (!arts) co_return http::Response::error(arts.error());
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& a : *arts) arr.push_back(seen_article_to_json(a));
    co_return http::Response::json(200, {{"articles", std::move(arr)}});
  });

  // --- Deliveries ---
  r.add("GET", "/api/v1/deliveries", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, false);
    if (!auth) co_return http::Response::error(auth.error());
    const auto feed_id = req.query_int64("feed_id");
    const auto webhook_id = req.query_int64("webhook_id");
    const auto status = req.query("status");
    const int limit = parse_limit(req);
    const int offset = parse_offset(req);

    auto list = co_await ctx->db->exec(
        [uid = auth->user.id, feed_id, webhook_id, status, limit, offset](db::Repository& repo) {
          return repo.list_deliveries(uid, feed_id, webhook_id, status, limit, offset);
        });
    if (!list) co_return http::Response::error(list.error());
    const bool include_details = auth->user.role == db::UserRole::Admin;
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& d : *list) arr.push_back(delivery_to_json(d, include_details));
    co_return http::Response::json(200, {{"deliveries", std::move(arr)}});
  });

  r.add("GET", "/api/v1/deliveries/:id", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, false);
    if (!auth) co_return http::Response::error(auth.error());
    const auto id = req.path_int64("id");
    if (!id) co_return http::Response::error(Error{ErrorCode::InvalidArgument, "invalid delivery id"});
    auto d = co_await ctx->db->exec([uid = auth->user.id, did = *id](db::Repository& repo) {
      return repo.get_delivery(uid, did);
    });
    if (!d) co_return http::Response::error(d.error());
    if (!d->has_value()) {
      co_return http::Response::error(Error{ErrorCode::NotFound, "delivery not found"});
    }
    const bool include_details = auth->user.role == db::UserRole::Admin;
    co_return http::Response::json(200, {{"delivery", delivery_to_json(**d, include_details)}});
  });

  r.add("POST", "/api/v1/deliveries/:id/retry", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_auth(*ctx, req, true);
    if (!auth) co_return http::Response::error(auth.error());
    const auto id = req.path_int64("id");
    if (!id) co_return http::Response::error(Error{ErrorCode::InvalidArgument, "invalid delivery id"});
    const auto now = time_util::now_epoch_sec();
    auto ok = co_await ctx->db->exec([uid = auth->user.id, did = *id, now](db::Repository& repo) {
      return repo.retry_delivery(uid, did, now);
    });
    if (!ok) co_return http::Response::error(ok.error());
    if (!*ok) {
      co_return http::Response::error(Error{ErrorCode::NotFound, "delivery not found"});
    }
    if (ctx->delivery_worker) ctx->delivery_worker->notify();
    co_return http::Response::json(200, {{"queued", true}, {"delivery_id", *id}});
  });

  // --- Admin Endpoints (strict RBAC: role == admin) ---
  r.add("GET", "/api/v1/admin/users", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_admin(*ctx, req, false);
    if (!auth) co_return http::Response::error(auth.error());
    const std::string q = req.query("q").value_or("");
    const int limit = parse_limit(req);
    const int offset = parse_offset(req);
    const auto now = time_util::now_epoch_sec();

    auto users = co_await ctx->db->exec([q, limit, offset, now](db::Repository& repo) {
      return repo.admin_list_users(q, limit, offset, now);
    });
    if (!users) co_return http::Response::error(users.error());
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& u : *users) arr.push_back(user_admin_summary_to_json(u));
    co_return http::Response::json(200, {{"users", std::move(arr)}});
  });

  r.add("GET", "/api/v1/admin/users/:id", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_admin(*ctx, req, false);
    if (!auth) co_return http::Response::error(auth.error());
    const auto id = req.path_int64("id");
    if (!id) co_return http::Response::error(Error{ErrorCode::InvalidArgument, "invalid user id"});
    const auto now = time_util::now_epoch_sec();

    auto user = co_await ctx->db->exec([uid = *id, now](db::Repository& repo) {
      return repo.admin_get_user(uid, now);
    });
    if (!user) co_return http::Response::error(user.error());
    if (!user->has_value()) {
      co_return http::Response::error(Error{ErrorCode::NotFound, "user not found"});
    }
    co_return http::Response::json(200, {{"user", user_admin_summary_to_json(**user)}});
  });

  r.add("PATCH", "/api/v1/admin/users/:id", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_admin(*ctx, req, true);
    if (!auth) co_return http::Response::error(auth.error());
    const auto id = req.path_int64("id");
    if (!id) co_return http::Response::error(Error{ErrorCode::InvalidArgument, "invalid user id"});
    auto body = req.parse_json_body();
    if (!body) co_return http::Response::error(body.error());

    std::optional<db::UserRole> new_role;
    std::optional<bool> new_active;

    if (body->contains("role")) {
      if (!(*body)["role"].is_string()) {
        co_return http::Response::error(Error{ErrorCode::ValidationFailed, "invalid role"});
      }
      const std::string rs = (*body)["role"].get<std::string>();
      if (rs != "admin" && rs != "user") {
        co_return http::Response::error(
            Error{ErrorCode::ValidationFailed, "role must be 'admin' or 'user'"});
      }
      new_role = db::user_role_from_string(rs);
    }
    if (body->contains("is_active")) {
      if (!(*body)["is_active"].is_boolean()) {
        co_return http::Response::error(Error{ErrorCode::ValidationFailed, "invalid is_active"});
      }
      new_active = (*body)["is_active"].get<bool>();
    }
    if (!new_role && !new_active) {
      co_return http::Response::error(
          Error{ErrorCode::InvalidArgument, "provide 'role' and/or 'is_active'"});
    }

    if (*id == auth->user.id) {
      if ((new_role && *new_role != db::UserRole::Admin) || (new_active && !*new_active)) {
        co_return http::Response::error(
            Error{ErrorCode::InvalidArgument, "admin cannot demote or deactivate themselves"});
      }
    }

    auto updated = co_await ctx->db->exec([uid = *id, new_role, new_active](db::Repository& repo) {
      return repo.admin_update_user(uid, new_role, new_active);
    });
    if (!updated) co_return http::Response::error(updated.error());
    if (!updated->has_value()) {
      co_return http::Response::error(Error{ErrorCode::NotFound, "user not found"});
    }

    if (new_active && !*new_active) {
      (void)co_await ctx->db->exec([uid = *id](db::Repository& repo) {
        return repo.delete_user_sessions(uid);
      });
    }

    db::AuditLog log;
    log.actor_user_id = auth->user.id;
    log.action = "admin.user.update";
    log.target_type = "user";
    log.target_id = std::to_string(*id);
    log.detail_json = body->dump();
    log.created_at = time_util::now_epoch_sec();
    (void)co_await ctx->db->exec([log](db::Repository& repo) { return repo.insert_audit_log(log); });

    co_return http::Response::json(200, {{"user", user_to_json(**updated)}});
  });

  r.add("GET", "/api/v1/admin/feeds", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_admin(*ctx, req, false);
    if (!auth) co_return http::Response::error(auth.error());
    const auto user_id = req.query_int64("user_id");
    const std::string q = req.query("q").value_or("");
    const int limit = parse_limit(req, 100);
    const int offset = parse_offset(req);

    auto feeds = co_await ctx->db->exec([user_id, q, limit, offset](db::Repository& repo) {
      return repo.admin_list_feeds(user_id, q, limit, offset);
    });
    if (!feeds) co_return http::Response::error(feeds.error());
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& f : *feeds) arr.push_back(admin_feed_to_json(f));
    co_return http::Response::json(200, {{"feeds", std::move(arr)}});
  });

  r.add("GET", "/api/v1/admin/feeds/:id", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_admin(*ctx, req, false);
    if (!auth) co_return http::Response::error(auth.error());
    const auto id = req.path_int64("id");
    if (!id) co_return http::Response::error(Error{ErrorCode::InvalidArgument, "invalid feed id"});

    auto feed = co_await ctx->db->exec([fid = *id](db::Repository& repo) {
      return repo.admin_get_feed(fid);
    });
    if (!feed) co_return http::Response::error(feed.error());
    if (!feed->has_value()) {
      co_return http::Response::error(Error{ErrorCode::NotFound, "feed not found"});
    }
    co_return http::Response::json(200, {{"feed", admin_feed_to_json(**feed)}});
  });

  r.add("GET", "/api/v1/admin/feeds/:id/articles",
        [ctx](http::Request& req) -> asio::awaitable<http::Response> {
          auto auth = co_await require_admin(*ctx, req, false);
          if (!auth) co_return http::Response::error(auth.error());
          const auto id = req.path_int64("id");
          if (!id) {
            co_return http::Response::error(Error{ErrorCode::InvalidArgument, "invalid feed id"});
          }

          auto feed = co_await ctx->db->exec([fid = *id](db::Repository& repo) {
            return repo.admin_get_feed(fid);
          });
          if (!feed) co_return http::Response::error(feed.error());
          if (!feed->has_value()) {
            co_return http::Response::error(Error{ErrorCode::NotFound, "feed not found"});
          }

          const int limit = parse_limit(req);
          const int offset = parse_offset(req);
          auto arts = co_await ctx->db->exec([fid = *id, limit, offset](db::Repository& repo) {
            return repo.admin_list_feed_articles(fid, limit, offset);
          });
          if (!arts) co_return http::Response::error(arts.error());
          nlohmann::json arr = nlohmann::json::array();
          for (const auto& a : *arts) arr.push_back(seen_article_to_json(a));
          co_return http::Response::json(200, {{"articles", std::move(arr)}});
        });

  r.add("GET", "/api/v1/admin/stats", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_admin(*ctx, req, false);
    if (!auth) co_return http::Response::error(auth.error());
    const auto now = time_util::now_epoch_sec();
    auto st = co_await ctx->db->exec([now](db::Repository& repo) {
      return repo.admin_get_global_stats(now);
    });
    if (!st) co_return http::Response::error(st.error());
    co_return http::Response::json(200, {
        {"total_users", st->total_users},
        {"active_users", st->active_users},
        {"total_feeds", st->total_feeds},
        {"enabled_feeds", st->enabled_feeds},
        {"failing_feeds", st->failing_feeds},
        {"total_webhooks", st->total_webhooks},
        {"pending_deliveries", st->pending_deliveries},
        {"failed_deliveries_24h", st->failed_deliveries_24h},
        {"succeeded_deliveries_24h", st->succeeded_deliveries_24h},
        {"llm_calls_24h", st->llm_calls_24h},
        {"llm_errors_24h", st->llm_errors_24h},
    });
  });

  r.add("GET", "/api/v1/admin/llm", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_admin(*ctx, req, false);
    if (!auth) co_return http::Response::error(auth.error());
    co_return http::Response::json(200, ctx->llm->presets_metadata_json(true));
  });

  r.add("PUT", "/api/v1/admin/llm", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_admin(*ctx, req, true);
    if (!auth) co_return http::Response::error(auth.error());
    auto body = req.parse_json_body();
    if (!body) co_return http::Response::error(body.error());

    auto next_cfg = ctx->llm->parse_admin_update_json(*body);
    if (!next_cfg) co_return http::Response::error(next_cfg.error());

    auto serialized =
        llm_svc::serialize_llm_config_for_db(*next_cfg, ctx->config.security.session_secret);
    if (!serialized) co_return http::Response::error(serialized.error());

    const auto now = time_util::now_epoch_sec();
    auto saved = co_await ctx->db->exec(
        [payload = std::move(*serialized), actor = auth->user.id, now](db::Repository& repo) {
          return repo.set_app_setting(llm_svc::kDbSettingsKey, payload, actor, now);
        });
    if (!saved) co_return http::Response::error(saved.error());

    const auto provider_count = next_cfg->providers.size();
    const auto preset_count = next_cfg->presets.size();
    const auto default_preset = next_cfg->default_abstract_preset;

    if (auto rr = ctx->llm->reload(std::move(*next_cfg), "database"); !rr) {
      co_return http::Response::error(rr.error());
    }

    db::AuditLog log;
    log.actor_user_id = auth->user.id;
    log.action = "admin.llm.update";
    log.target_type = "llm_config";
    log.target_id = "database";
    log.detail_json = nlohmann::json{
                          {"provider_count", provider_count},
                          {"preset_count", preset_count},
                          {"default_abstract_preset", default_preset},
                      }
                          .dump();
    log.created_at = now;
    (void)co_await ctx->db->exec([log](db::Repository& repo) { return repo.insert_audit_log(log); });

    co_return http::Response::json(200, {
        {"saved", true},
        {"llm", ctx->llm->presets_metadata_json(true)},
    });
  });

  r.add("POST", "/api/v1/admin/llm/test", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_admin(*ctx, req, true);
    if (!auth) co_return http::Response::error(auth.error());
    auto body = req.parse_json_body();
    if (!body) co_return http::Response::error(body.error());

    if (!body->contains("preset") || !(*body)["preset"].is_string()) {
      co_return http::Response::error(
          Error{ErrorCode::InvalidArgument, "preset name is required"});
    }
    const std::string preset = (*body)["preset"].get<std::string>();
    if (preset.empty()) {
      co_return http::Response::error(
          Error{ErrorCode::InvalidArgument, "preset name must not be empty"});
    }
    std::string sample_text;
    if (body->contains("text") && (*body)["text"].is_string()) {
      sample_text = (*body)["text"].get<std::string>();
    }

    auto res = co_await ctx->llm->test_preset(auth->user.id, preset, sample_text);
    if (!res) {
      if (res.error().code == ErrorCode::NotFound) {
        co_return http::Response::error(res.error());
      }
      co_return http::Response::json(200, {
          {"ok", false},
          {"preset", preset},
          {"code", std::string(to_string(res.error().code))},
          {"error", res.error().message},
      });
    }

    nlohmann::json out = {
        {"ok", true},
        {"preset", res->preset},
        {"mode", std::string(config::to_string(res->mode))},
        {"output", res->raw_output},
        {"latency_ms", res->latency_ms},
    };
    if (res->bool_result.has_value()) {
      out["bool_result"] = *res->bool_result;
    }
    co_return http::Response::json(200, std::move(out));
  });

  r.add("POST", "/api/v1/admin/llm/reload", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_admin(*ctx, req, true);
    if (!auth) co_return http::Response::error(auth.error());

    Result<config::LlmConfig> next_cfg = make_error(ErrorCode::ConfigError, "no config source path");
    std::string source = "config";
    std::string target_id = ctx->config.source_path;
    if (ctx->llm_config_loader) {
      next_cfg = ctx->llm_config_loader();
    } else {
      auto db_raw = co_await ctx->db->exec([](db::Repository& repo) {
        return repo.get_app_setting(llm_svc::kDbSettingsKey);
      });
      if (!db_raw) co_return http::Response::error(db_raw.error());
      if (db_raw->has_value()) {
        next_cfg = llm_svc::deserialize_llm_config_from_db(
            **db_raw, ctx->config.security.session_secret);
        source = "database";
        target_id = "database";
      } else if (!ctx->config.source_path.empty()) {
        next_cfg = config::load_llm_config_file(ctx->config.source_path);
      }
    }
    if (!next_cfg) co_return http::Response::error(next_cfg.error());

    if (auto rr = ctx->llm->reload(std::move(*next_cfg), source); !rr) {
      co_return http::Response::error(rr.error());
    }

    db::AuditLog log;
    log.actor_user_id = auth->user.id;
    log.action = "admin.llm.reload";
    log.target_type = "llm_config";
    log.target_id = target_id;
    log.detail_json = nlohmann::json{
                          {"source", source},
                          {"preset_count", ctx->llm->list_presets().size()},
                      }
                          .dump();
    log.created_at = time_util::now_epoch_sec();
    (void)co_await ctx->db->exec([log](db::Repository& repo) { return repo.insert_audit_log(log); });

    co_return http::Response::json(200, {
        {"reloaded", true},
        {"llm", ctx->llm->presets_metadata_json(true)},
    });
  });

  r.add("GET", "/api/v1/admin/audit-logs", [ctx](http::Request& req) -> asio::awaitable<http::Response> {
    auto auth = co_await require_admin(*ctx, req, false);
    if (!auth) co_return http::Response::error(auth.error());
    const int limit = parse_limit(req, 100);
    const int offset = parse_offset(req);
    auto logs = co_await ctx->db->exec([limit, offset](db::Repository& repo) {
      return repo.admin_list_audit_logs(limit, offset);
    });
    if (!logs) co_return http::Response::error(logs.error());
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& l : *logs) arr.push_back(audit_log_to_json(l));
    co_return http::Response::json(200, {{"audit_logs", std::move(arr)}});
  });

  return r;
}

}  // namespace rsscat::api
