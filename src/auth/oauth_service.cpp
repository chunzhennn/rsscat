#include <auth/oauth_service.hpp>

#include <auth/jwt.hpp>
#include <common/crypto.hpp>
#include <common/time.hpp>

#include <algorithm>
#include <cctype>

namespace rsscat::auth {

namespace {

namespace asio = boost::asio;

std::string to_lower_copy(std::string_view s) {
  std::string out(s);
  std::ranges::transform(out, out.begin(),
                         [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return out;
}

std::string join_scopes(const std::vector<std::string>& scopes) {
  std::string out;
  for (std::size_t i = 0; i < scopes.size(); ++i) {
    if (i > 0) out.push_back(' ');
    out += scopes[i];
  }
  return out;
}

std::string json_str_field(const nlohmann::json& obj, const std::string& key) {
  if (!obj.is_object() || key.empty() || !obj.contains(key)) return {};
  const auto& v = obj[key];
  if (v.is_string()) return v.get<std::string>();
  if (v.is_number_integer()) return std::to_string(v.get<std::int64_t>());
  return {};
}

}  // namespace

OAuthService::OAuthService(config::AppConfig cfg, std::shared_ptr<db::Database> db,
                           std::shared_ptr<http::HttpClient> http_client)
    : cfg_(std::move(cfg)), db_(std::move(db)), http_(std::move(http_client)) {}

std::string OAuthService::redirect_uri() const {
  return cfg_.server.public_base_url + "/api/v1/auth/callback";
}

bool OAuthService::is_secure_cookie() const noexcept {
  return cfg_.server.public_base_url.starts_with("https://");
}

std::string OAuthService::sanitize_redirect(std::string_view redirect_to) const {
  if (redirect_to.empty() || redirect_to[0] != '/' ||
      (redirect_to.size() > 1 && (redirect_to[1] == '/' || redirect_to[1] == '\\'))) {
    return cfg_.server.post_login_redirect_url;
  }
  return std::string(redirect_to);
}

std::string OAuthService::make_clear_session_cookie() const {
  std::string c = std::string(kSessionCookieName) + "=; Path=/; HttpOnly; SameSite=Lax; Max-Age=0";
  if (is_secure_cookie()) c += "; Secure";
  return c;
}

asio::awaitable<Result<OidcMetadata>> OAuthService::resolve_metadata() {
  if (cfg_.oauth.provider_type == "oauth2") {
    OidcMetadata m;
    m.issuer = cfg_.oauth.issuer_url.empty() ? cfg_.oauth.authorization_endpoint : cfg_.oauth.issuer_url;
    m.authorization_endpoint = cfg_.oauth.authorization_endpoint;
    m.token_endpoint = cfg_.oauth.token_endpoint;
    m.userinfo_endpoint = cfg_.oauth.userinfo_endpoint;
    m.jwks_uri = cfg_.oauth.jwks_uri;
    m.end_session_endpoint = cfg_.oauth.end_session_endpoint;
    co_return m;
  }

  const auto now = time_util::now_epoch_sec();
  {
    std::lock_guard lock(cache_mu_);
    if (cached_meta_ && (now - cached_meta_->fetched_at) < 3600) {
      co_return *cached_meta_;
    }
  }

  std::string well_known = cfg_.oauth.issuer_url;
  while (!well_known.empty() && well_known.back() == '/') well_known.pop_back();
  well_known += "/.well-known/openid-configuration";

  http::ClientRequest req;
  req.method = "GET";
  req.url = well_known;
  req.ssrf_check = false;  // Admin-configured trusted IdP endpoint
  req.timeout_ms = 10000;
  req.max_response_bytes = 512 * 1024;

  auto resp = co_await http_->send(std::move(req));
  if (!resp) co_return std::unexpected(resp.error());
  if (resp->status < 200 || resp->status >= 300) {
    co_return make_error(ErrorCode::UpstreamError,
                         "OIDC discovery failed with HTTP " + std::to_string(resp->status));
  }

  nlohmann::json j;
  try {
    j = nlohmann::json::parse(resp->body);
  } catch (const nlohmann::json::exception& e) {
    co_return make_error(ErrorCode::UpstreamError,
                         std::string("invalid OIDC discovery JSON: ") + e.what());
  }

  OidcMetadata m;
  m.issuer = j.value("issuer", cfg_.oauth.issuer_url);
  m.authorization_endpoint =
      cfg_.oauth.authorization_endpoint.empty() ? j.value("authorization_endpoint", "")
                                                : cfg_.oauth.authorization_endpoint;
  m.token_endpoint =
      cfg_.oauth.token_endpoint.empty() ? j.value("token_endpoint", "") : cfg_.oauth.token_endpoint;
  m.userinfo_endpoint = cfg_.oauth.userinfo_endpoint.empty() ? j.value("userinfo_endpoint", "")
                                                             : cfg_.oauth.userinfo_endpoint;
  m.jwks_uri = cfg_.oauth.jwks_uri.empty() ? j.value("jwks_uri", "") : cfg_.oauth.jwks_uri;
  m.end_session_endpoint = cfg_.oauth.end_session_endpoint.empty()
                               ? j.value("end_session_endpoint", "")
                               : cfg_.oauth.end_session_endpoint;
  m.fetched_at = now;

  if (m.authorization_endpoint.empty() || m.token_endpoint.empty() || m.jwks_uri.empty()) {
    co_return make_error(ErrorCode::UpstreamError,
                         "OIDC discovery document missing required endpoints");
  }

  {
    std::lock_guard lock(cache_mu_);
    cached_meta_ = m;
  }
  co_return m;
}

asio::awaitable<Result<nlohmann::json>> OAuthService::fetch_jwks(const std::string& jwks_uri,
                                                                 bool force_refresh) {
  const auto now = time_util::now_epoch_sec();
  if (!force_refresh) {
    std::lock_guard lock(cache_mu_);
    if (cached_jwks_ && (now - jwks_fetched_at_) < 3600) {
      co_return *cached_jwks_;
    }
  }

  http::ClientRequest req;
  req.method = "GET";
  req.url = jwks_uri;
  req.ssrf_check = false;
  req.timeout_ms = 10000;
  req.max_response_bytes = 512 * 1024;

  auto resp = co_await http_->send(std::move(req));
  if (!resp) co_return std::unexpected(resp.error());
  if (resp->status < 200 || resp->status >= 300) {
    co_return make_error(ErrorCode::UpstreamError,
                         "JWKS fetch failed with HTTP " + std::to_string(resp->status));
  }
  try {
    auto j = nlohmann::json::parse(resp->body);
    std::lock_guard lock(cache_mu_);
    cached_jwks_ = j;
    jwks_fetched_at_ = now;
    co_return j;
  } catch (const nlohmann::json::exception& e) {
    co_return make_error(ErrorCode::UpstreamError, std::string("invalid JWKS JSON: ") + e.what());
  }
}

bool OAuthService::evaluate_is_admin(std::string_view subject, std::string_view email,
                                     const nlohmann::json& claims) const {
  if (!subject.empty()) {
    for (const auto& s : cfg_.oauth.admin_subjects) {
      if (s == subject) return true;
    }
  }
  if (!email.empty()) {
    const std::string lower_email = to_lower_copy(email);
    for (const auto& e : cfg_.oauth.admin_emails) {
      if (to_lower_copy(e) == lower_email) return true;
    }
  }
  if (!cfg_.oauth.admin_claim.empty() && claims.is_object() &&
      claims.contains(cfg_.oauth.admin_claim)) {
    const auto& cv = claims[cfg_.oauth.admin_claim];
    if (cv.is_string()) {
      const auto val = cv.get<std::string>();
      for (const auto& target : cfg_.oauth.admin_claim_values) {
        if (val == target) return true;
      }
    } else if (cv.is_array()) {
      for (const auto& elem : cv) {
        if (!elem.is_string()) continue;
        const auto val = elem.get<std::string>();
        for (const auto& target : cfg_.oauth.admin_claim_values) {
          if (val == target) return true;
        }
      }
    }
  }
  return false;
}

asio::awaitable<Result<LoginStartResult>> OAuthService::begin_login(std::string_view redirect_to) {
  auto meta = co_await resolve_metadata();
  if (!meta) co_return std::unexpected(meta.error());

  auto state_tok = crypto::random_base64url(32);
  auto nonce = crypto::random_base64url(24);
  auto code_verifier = crypto::random_base64url(32);
  auto login_csrf = crypto::random_base64url(24);
  if (!state_tok || !nonce || !code_verifier || !login_csrf) {
    co_return make_error(ErrorCode::Internal, "CSPRNG failed during login start");
  }

  const std::string code_challenge = crypto::base64url_encode(crypto::sha256_raw(*code_verifier));

  db::OAuthState st;
  st.state_hash = crypto::sha256_raw(*state_tok);
  st.nonce = *nonce;
  st.code_verifier = *code_verifier;
  st.csrf_cookie_hash = crypto::sha256_raw(*login_csrf);
  st.redirect_to = sanitize_redirect(redirect_to);
  st.expires_at = time_util::now_epoch_sec() + 600;

  auto saved = co_await db_->exec([st = std::move(st)](db::Repository& repo) {
    return repo.save_oauth_state(st);
  });
  if (!saved) co_return std::unexpected(saved.error());

  std::string url = meta->authorization_endpoint;
  url += (url.find('?') == std::string::npos) ? "?" : "&";
  url += "response_type=code";
  url += "&client_id=" + http::url_encode(cfg_.oauth.client_id);
  url += "&redirect_uri=" + http::url_encode(redirect_uri());
  url += "&scope=" + http::url_encode(join_scopes(cfg_.oauth.scopes));
  url += "&state=" + http::url_encode(*state_tok);
  url += "&code_challenge=" + http::url_encode(code_challenge);
  url += "&code_challenge_method=S256";
  if (cfg_.oauth.provider_type == "oidc") {
    url += "&nonce=" + http::url_encode(*nonce);
  }

  std::string cookie = std::string(kLoginCsrfCookieName) + "=" + *login_csrf +
                       "; Path=/api/v1/auth/callback; HttpOnly; SameSite=Lax; Max-Age=600";
  if (is_secure_cookie()) cookie += "; Secure";

  co_return LoginStartResult{
      .authorize_url = std::move(url),
      .login_csrf_cookie_header = std::move(cookie),
  };
}

asio::awaitable<Result<CallbackResult>> OAuthService::complete_callback(
    std::string_view code, std::string_view state, std::optional<std::string> login_csrf_cookie) {
  if (code.empty() || state.empty()) {
    co_return make_error(ErrorCode::Unauthorized, "missing OAuth code or state");
  }
  if (!login_csrf_cookie || login_csrf_cookie->empty()) {
    co_return make_error(ErrorCode::Unauthorized, "missing OAuth login CSRF cookie");
  }

  const auto now = time_util::now_epoch_sec();
  const auto state_hash = crypto::sha256_raw(state);
  auto consumed = co_await db_->exec([&](db::Repository& repo) {
    return repo.consume_oauth_state(state_hash, now);
  });
  if (!consumed) co_return std::unexpected(consumed.error());
  if (!*consumed) {
    co_return make_error(ErrorCode::Unauthorized, "invalid or expired OAuth state");
  }

  const auto cookie_hash = crypto::sha256_raw(*login_csrf_cookie);
  if (cookie_hash.size() != (*consumed)->csrf_cookie_hash.size() ||
      !crypto::constant_time_equals(
          std::string_view(reinterpret_cast<const char*>(cookie_hash.data()), cookie_hash.size()),
          std::string_view(reinterpret_cast<const char*>((*consumed)->csrf_cookie_hash.data()),
                           (*consumed)->csrf_cookie_hash.size()))) {
    co_return make_error(ErrorCode::Unauthorized, "OAuth login CSRF verification failed");
  }

  auto meta = co_await resolve_metadata();
  if (!meta) co_return std::unexpected(meta.error());

  // Exchange authorization code for tokens
  std::string form_body = "grant_type=authorization_code";
  form_body += "&code=" + http::url_encode(code);
  form_body += "&redirect_uri=" + http::url_encode(redirect_uri());
  form_body += "&client_id=" + http::url_encode(cfg_.oauth.client_id);
  if (!cfg_.oauth.client_secret.empty()) {
    form_body += "&client_secret=" + http::url_encode(cfg_.oauth.client_secret);
  }
  form_body += "&code_verifier=" + http::url_encode((*consumed)->code_verifier);

  http::ClientRequest token_req;
  token_req.method = "POST";
  token_req.url = meta->token_endpoint;
  token_req.headers = {
      {"Content-Type", "application/x-www-form-urlencoded"},
      {"Accept", "application/json"},
  };
  token_req.body = std::move(form_body);
  token_req.ssrf_check = false;
  token_req.timeout_ms = 15000;
  token_req.max_response_bytes = 512 * 1024;

  auto token_resp = co_await http_->send(std::move(token_req));
  if (!token_resp) co_return std::unexpected(token_resp.error());
  if (token_resp->status < 200 || token_resp->status >= 300) {
    co_return make_error(ErrorCode::Unauthorized,
                         "OAuth token exchange failed with HTTP " +
                             std::to_string(token_resp->status));
  }

  nlohmann::json token_json;
  try {
    token_json = nlohmann::json::parse(token_resp->body);
  } catch (const nlohmann::json::exception&) {
    co_return make_error(ErrorCode::UpstreamError, "invalid token endpoint JSON response");
  }

  nlohmann::json merged_claims = nlohmann::json::object();
  const std::string access_token = token_json.value("access_token", "");

  if (cfg_.oauth.provider_type == "oidc") {
    const std::string id_token = token_json.value("id_token", "");
    if (id_token.empty()) {
      co_return make_error(ErrorCode::Unauthorized, "OIDC provider did not return id_token");
    }

    JwtValidationOptions vopts;
    vopts.expected_issuer = meta->issuer;
    vopts.expected_audience = cfg_.oauth.client_id;
    vopts.expected_nonce = (*consumed)->nonce;
    vopts.now_epoch = now;

    auto jwks = co_await fetch_jwks(meta->jwks_uri, false);
    if (!jwks) co_return std::unexpected(jwks.error());
    auto verified = verify_jwt_with_jwks(id_token, *jwks, vopts);
    if (!verified) {
      // Refresh JWKS once in case the IdP rotated signing keys
      auto jwks2 = co_await fetch_jwks(meta->jwks_uri, true);
      if (jwks2) {
        verified = verify_jwt_with_jwks(id_token, *jwks2, vopts);
      }
    }
    if (!verified) co_return std::unexpected(verified.error());
    merged_claims = verified->claims;
  }

  // Fetch userinfo if OAuth2 mode OR if OIDC id_token is missing email/name/admin claim
  const bool need_userinfo =
      !meta->userinfo_endpoint.empty() && !access_token.empty() &&
      (cfg_.oauth.provider_type == "oauth2" ||
       json_str_field(merged_claims, cfg_.oauth.email_field).empty() ||
       json_str_field(merged_claims, cfg_.oauth.name_field).empty() ||
       (!cfg_.oauth.admin_claim.empty() && !merged_claims.contains(cfg_.oauth.admin_claim)));

  if (need_userinfo) {
    http::ClientRequest ui_req;
    ui_req.method = "GET";
    ui_req.url = meta->userinfo_endpoint;
    ui_req.headers = {
        {"Authorization", "Bearer " + access_token},
        {"Accept", "application/json"},
    };
    ui_req.ssrf_check = false;
    ui_req.timeout_ms = 10000;
    ui_req.max_response_bytes = 512 * 1024;
    auto ui_resp = co_await http_->send(std::move(ui_req));
    if (ui_resp && ui_resp->status >= 200 && ui_resp->status < 300) {
      try {
        auto ui_json = nlohmann::json::parse(ui_resp->body);
        if (ui_json.is_object()) {
          for (auto& [k, v] : ui_json.items()) {
            if (!merged_claims.contains(k) || merged_claims[k].is_null() ||
                (merged_claims[k].is_string() && merged_claims[k].get<std::string>().empty())) {
              merged_claims[k] = std::move(v);
            }
          }
        }
      } catch (const nlohmann::json::exception&) {
        if (cfg_.oauth.provider_type == "oauth2") {
          co_return make_error(ErrorCode::UpstreamError, "invalid OAuth2 userinfo JSON");
        }
      }
    } else if (cfg_.oauth.provider_type == "oauth2") {
      co_return make_error(ErrorCode::Unauthorized, "failed to fetch OAuth2 userinfo");
    }
  }

  const std::string subject = json_str_field(merged_claims, cfg_.oauth.subject_field);
  if (subject.empty()) {
    co_return make_error(ErrorCode::Unauthorized, "identity provider did not provide user subject");
  }
  const std::string email = json_str_field(merged_claims, cfg_.oauth.email_field);
  std::string display_name = json_str_field(merged_claims, cfg_.oauth.name_field);
  if (display_name.empty()) {
    display_name = json_str_field(merged_claims, "preferred_username");
  }
  if (display_name.empty()) {
    display_name = !email.empty() ? email : subject;
  }
  const std::string avatar_url = json_str_field(merged_claims, cfg_.oauth.avatar_field);
  const bool sso_admin = evaluate_is_admin(subject, email, merged_claims);

  auto user_res = co_await db_->exec([&](db::Repository& repo) {
    return repo.upsert_oauth_user(meta->issuer, subject, email, display_name, avatar_url,
                                  sso_admin, now);
  });
  if (!user_res) co_return std::unexpected(user_res.error());
  if (!user_res->is_active) {
    co_return make_error(ErrorCode::Forbidden, "user account is disabled");
  }

  auto raw_session = crypto::random_base64url(32);
  auto csrf_token = crypto::random_base64url(24);
  if (!raw_session || !csrf_token) {
    co_return make_error(ErrorCode::Internal, "CSPRNG failed creating session");
  }

  const auto session_hash = crypto::sha256_raw(*raw_session);
  const std::int64_t ttl_sec = cfg_.server.session_ttl_hours * 3600;
  const std::int64_t expires_at = now + ttl_sec;

  auto sess_res = co_await db_->exec([&](db::Repository& repo) {
    return repo.create_session(session_hash, user_res->id, *csrf_token, now, expires_at);
  });
  if (!sess_res) co_return std::unexpected(sess_res.error());

  std::string sess_cookie = std::string(kSessionCookieName) + "=" + *raw_session +
                            "; Path=/; HttpOnly; SameSite=Lax; Max-Age=" + std::to_string(ttl_sec);
  if (is_secure_cookie()) sess_cookie += "; Secure";

  std::string clear_login = std::string(kLoginCsrfCookieName) +
                            "=; Path=/api/v1/auth/callback; HttpOnly; SameSite=Lax; Max-Age=0";
  if (is_secure_cookie()) clear_login += "; Secure";

  co_return CallbackResult{
      .user = std::move(*user_res),
      .session_cookie_header = std::move(sess_cookie),
      .clear_login_cookie_header = std::move(clear_login),
      .redirect_to = (*consumed)->redirect_to,
  };
}

asio::awaitable<Result<std::optional<http::AuthContext>>> OAuthService::authenticate(
    const http::Request& req) {
  auto tok = req.cookie(kSessionCookieName);
  if (!tok || tok->empty()) {
    co_return std::optional<http::AuthContext>{std::nullopt};
  }
  const auto hash = crypto::sha256_raw(*tok);
  const auto now = time_util::now_epoch_sec();
  auto swu = co_await db_->exec([&](db::Repository& repo) {
    return repo.get_session_with_user(hash, now);
  });
  if (!swu) co_return std::unexpected(swu.error());
  if (!*swu) {
    co_return std::optional<http::AuthContext>{std::nullopt};
  }
  if (!(*swu)->user.is_active) {
    co_return make_error(ErrorCode::Forbidden, "user account is disabled");
  }
  co_return std::optional<http::AuthContext>{http::AuthContext{
      .user = std::move((*swu)->user),
      .csrf_token = std::move((*swu)->session.csrf_token),
      .raw_session_token = *tok,
  }};
}

Result<void> OAuthService::verify_csrf(const http::Request& req,
                                       const http::AuthContext& auth) const {
  if (req.method == "GET" || req.method == "HEAD" || req.method == "OPTIONS") {
    return {};
  }

  const std::string hdr_token = req.header("x-csrf-token");
  if (!hdr_token.empty() && crypto::constant_time_equals(hdr_token, auth.csrf_token)) {
    return {};
  }

  // Also allow verified same-origin browser/API requests matching public_base_url or CORS allowlist
  const std::string origin = req.header("origin");
  if (!origin.empty()) {
    if (origin == cfg_.server.public_base_url) {
      return {};
    }
    for (const auto& allowed : cfg_.server.allowed_cors_origins) {
      if (origin == allowed) {
        return {};
      }
    }
    return make_error(ErrorCode::Forbidden, "CSRF origin check failed");
  }

  // Non-browser clients sending explicit X-CSRF-Token fail if invalid; browser cross-site check:
  const std::string sfs = req.header("sec-fetch-site");
  if (sfs == "cross-site") {
    return make_error(ErrorCode::Forbidden, "cross-site state-changing request rejected");
  }

  if (hdr_token.empty()) {
    return make_error(ErrorCode::Forbidden, "missing X-CSRF-Token or matching Origin header");
  }
  return make_error(ErrorCode::Forbidden, "invalid X-CSRF-Token");
}

asio::awaitable<Result<std::string>> OAuthService::logout(std::string_view raw_session_token) {
  if (!raw_session_token.empty()) {
    const auto hash = crypto::sha256_raw(raw_session_token);
    auto r = co_await db_->exec([&](db::Repository& repo) { return repo.delete_session(hash); });
    if (!r) co_return std::unexpected(r.error());
  }
  std::string end_session_url = cfg_.oauth.end_session_endpoint;
  if (end_session_url.empty()) {
    std::lock_guard lock(cache_mu_);
    if (cached_meta_) {
      end_session_url = cached_meta_->end_session_endpoint;
    }
  }
  co_return end_session_url;
}

}  // namespace rsscat::auth
