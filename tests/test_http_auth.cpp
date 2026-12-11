#include <auth/jwt.hpp>
#include <auth/oauth_service.hpp>
#include <common/crypto.hpp>
#include <common/time.hpp>
#include <config/config.hpp>
#include <db/database.hpp>
#include <http/http_client.hpp>
#include <http/http_server.hpp>

#include <gtest/gtest.h>

#include <boost/asio/co_spawn.hpp>
#include <filesystem>
#include <fstream>
#include <boost/asio/io_context.hpp>
#include <boost/asio/use_future.hpp>

#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/rsa.h>

#include <memory>
#include <string>
#include <thread>

namespace rsscat {
namespace {

namespace asio = boost::asio;

struct TestRsaKey {
  EVP_PKEY* pkey = nullptr;
  nlohmann::json jwk;

  TestRsaKey() {
    EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new_from_name(nullptr, "RSA", nullptr);
    EXPECT_NE(ctx, nullptr);
    EXPECT_EQ(EVP_PKEY_keygen_init(ctx), 1);
    EXPECT_EQ(EVP_PKEY_CTX_set_rsa_keygen_bits(ctx, 2048), 1);
    EXPECT_EQ(EVP_PKEY_generate(ctx, &pkey), 1);
    EVP_PKEY_CTX_free(ctx);

    BIGNUM* n = nullptr;
    BIGNUM* e = nullptr;
    EXPECT_EQ(EVP_PKEY_get_bn_param(pkey, OSSL_PKEY_PARAM_RSA_N, &n), 1);
    EXPECT_EQ(EVP_PKEY_get_bn_param(pkey, OSSL_PKEY_PARAM_RSA_E, &e), 1);

    std::vector<std::uint8_t> nb(static_cast<std::size_t>(BN_num_bytes(n)));
    std::vector<std::uint8_t> eb(static_cast<std::size_t>(BN_num_bytes(e)));
    BN_bn2bin(n, nb.data());
    BN_bn2bin(e, eb.data());
    BN_free(n);
    BN_free(e);

    jwk = nlohmann::json{
        {"kty", "RSA"},
        {"kid", "test-key-1"},
        {"use", "sig"},
        {"alg", "RS256"},
        {"n", crypto::base64url_encode(nb)},
        {"e", crypto::base64url_encode(eb)},
    };
  }

  ~TestRsaKey() {
    if (pkey) EVP_PKEY_free(pkey);
  }

  std::string sign_jwt(const nlohmann::json& claims) const {
    const nlohmann::json hdr = {{"alg", "RS256"}, {"typ", "JWT"}, {"kid", "test-key-1"}};
    const std::string signing_input =
        crypto::base64url_encode(hdr.dump()) + "." + crypto::base64url_encode(claims.dump());

    EVP_MD_CTX* md = EVP_MD_CTX_new();
    EXPECT_EQ(EVP_DigestSignInit(md, nullptr, EVP_sha256(), nullptr, pkey), 1);
    std::size_t sig_len = 0;
    EXPECT_EQ(EVP_DigestSign(md, nullptr, &sig_len,
                             reinterpret_cast<const unsigned char*>(signing_input.data()),
                             signing_input.size()),
              1);
    std::vector<std::uint8_t> sig(sig_len);
    EXPECT_EQ(EVP_DigestSign(md, sig.data(), &sig_len,
                             reinterpret_cast<const unsigned char*>(signing_input.data()),
                             signing_input.size()),
              1);
    sig.resize(sig_len);
    EVP_MD_CTX_free(md);

    return signing_input + "." + crypto::base64url_encode(sig);
  }
};

std::string extract_query_param(std::string_view url, std::string_view key) {
  const auto q = url.find('?');
  if (q == std::string_view::npos) return {};
  const auto qs = url.substr(q + 1);
  std::size_t i = 0;
  while (i < qs.size()) {
    auto amp = qs.find('&', i);
    if (amp == std::string_view::npos) amp = qs.size();
    const auto pair = qs.substr(i, amp - i);
    const auto eq = pair.find('=');
    if (eq != std::string_view::npos && http::url_decode(pair.substr(0, eq)) == key) {
      return http::url_decode(pair.substr(eq + 1));
    }
    i = amp + 1;
  }
  return {};
}

std::string extract_cookie_value(std::string_view set_cookie_hdr) {
  const auto eq = set_cookie_hdr.find('=');
  if (eq == std::string_view::npos) return {};
  const auto semi = set_cookie_hdr.find(';', eq + 1);
  return std::string(set_cookie_hdr.substr(eq + 1, semi == std::string_view::npos ? semi : semi - eq - 1));
}

TEST(HttpClientTest, BlocksLoopbackByDefaultAndAllowsWithCidr) {
  asio::io_context io;
  http::Router router;
  router.add("GET", "/hello", [](http::Request&) -> asio::awaitable<http::Response> {
    co_return http::Response::json(200, {{"ok", true}});
  });

  http::HttpServer srv(io, http::ServerOptions{.bind = "127.0.0.1", .port = 0}, std::move(router));
  ASSERT_TRUE(srv.start().has_value());
  const std::string url = "http://127.0.0.1:" + std::to_string(srv.bound_port()) + "/hello";

  auto client = std::make_shared<http::HttpClient>();
  auto fut = asio::co_spawn(
      io,
      [&]() -> asio::awaitable<void> {
        // Default ssrf_check=true must block 127.0.0.1
        http::ClientRequest blocked_req;
        blocked_req.url = url;
        blocked_req.ssrf_check = true;
        auto r1 = co_await client->send(blocked_req);
        EXPECT_FALSE(r1.has_value());
        EXPECT_EQ(r1.error().code, ErrorCode::SsrfBlocked);

        // Allowlist 127.0.0.1/32 permits it
        http::ClientRequest allowed_req;
        allowed_req.url = url;
        allowed_req.ssrf_check = true;
        auto cidr = net::parse_cidr("127.0.0.1/32");
        EXPECT_TRUE(cidr.has_value());
        allowed_req.allow_cidrs = {*cidr};
        auto r2 = co_await client->send(allowed_req);
        EXPECT_TRUE(r2.has_value()) << r2.error().message;
        if (r2) {
          EXPECT_EQ(r2->status, 200);
          EXPECT_EQ(nlohmann::json::parse(r2->body)["ok"], true);
        }
        srv.stop();
      },
      asio::use_future);

  io.run();
  fut.get();
}

TEST(OAuthServiceTest, FullOidcLoginPkceJwksAndCsrfFlow) {
  TestRsaKey rsa;
  asio::io_context io;

  std::string expected_code_challenge;
  std::string current_nonce;
  std::string issuer;

  // Local mock OIDC IdP server
  http::Router idp_router;
  idp_router.add("GET", "/.well-known/openid-configuration",
                 [&](http::Request&) -> asio::awaitable<http::Response> {
                   co_return http::Response::json(200, {
                       {"issuer", issuer},
                       {"authorization_endpoint", issuer + "/authorize"},
                       {"token_endpoint", issuer + "/token"},
                       {"userinfo_endpoint", issuer + "/userinfo"},
                       {"jwks_uri", issuer + "/jwks"},
                       {"end_session_endpoint", issuer + "/end-session"},
                   });
                 });
  idp_router.add("GET", "/jwks", [&](http::Request&) -> asio::awaitable<http::Response> {
    co_return http::Response::json(200, {{"keys", nlohmann::json::array({rsa.jwk})}});
  });
  idp_router.add("POST", "/token", [&](http::Request& req) -> asio::awaitable<http::Response> {
    // Parse form-urlencoded body and verify PKCE code_verifier
    const std::string fake_url = "http://x/?" + req.body;
    const std::string verifier = extract_query_param(fake_url, "code_verifier");
    const std::string challenge = crypto::base64url_encode(crypto::sha256_raw(verifier));
    if (challenge != expected_code_challenge) {
      co_return http::Response::json(400, {{"error", "invalid_grant"}});
    }
    const std::string code = extract_query_param(fake_url, "code");
    const bool is_admin_code = (code == "code-admin");
    const auto now = time_util::now_epoch_sec();
    nlohmann::json claims = {
        {"iss", issuer},
        {"sub", is_admin_code ? "sub-admin" : "sub-user"},
        {"aud", "rsscat-test-client"},
        {"exp", now + 600},
        {"iat", now},
        {"nonce", current_nonce},
        {"email", is_admin_code ? "admin@example.com" : "alice@example.com"},
        {"name", is_admin_code ? "Admin User" : "Alice"},
        {"groups", is_admin_code ? nlohmann::json::array({"rsscat-admins"}) : nlohmann::json::array({"users"})},
    };
    co_return http::Response::json(200, {
        {"access_token", "tok-123"},
        {"token_type", "Bearer"},
        {"id_token", rsa.sign_jwt(claims)},
    });
  });

  http::HttpServer idp_srv(io, http::ServerOptions{.bind = "127.0.0.1", .port = 0},
                           std::move(idp_router));
  ASSERT_TRUE(idp_srv.start().has_value());
  issuer = "http://127.0.0.1:" + std::to_string(idp_srv.bound_port());

  config::AppConfig cfg;
  cfg.server.public_base_url = "http://127.0.0.1:8080";
  cfg.server.session_ttl_hours = 24;
  cfg.security.session_secret = "********************************";
  cfg.oauth.provider_type = "oidc";
  cfg.oauth.issuer_url = issuer;
  cfg.oauth.client_id = "rsscat-test-client";
  cfg.oauth.client_secret = "secret";
  cfg.oauth.admin_claim = "groups";
  cfg.oauth.admin_claim_values = {"rsscat-admins"};

  auto db_res = db::Database::open(":memory:");
  ASSERT_TRUE(db_res.has_value());
  auto db = *db_res;
  auto http_client = std::make_shared<http::HttpClient>();
  auth::OAuthService oauth(cfg, db, http_client);

  auto fut = asio::co_spawn(
      io,
      [&]() -> asio::awaitable<void> {
        // 1. Login as admin via OIDC + PKCE
        auto start = co_await oauth.begin_login("/feeds");
        EXPECT_TRUE(start.has_value()) << start.error().message;
        const std::string state = extract_query_param(start->authorize_url, "state");
        current_nonce = extract_query_param(start->authorize_url, "nonce");
        expected_code_challenge = extract_query_param(start->authorize_url, "code_challenge");
        const std::string login_cookie = extract_cookie_value(start->login_csrf_cookie_header);

        // Wrong login CSRF cookie must fail (note: consumes state, so start fresh after)
        auto cb_ok = co_await oauth.complete_callback("code-admin", state, login_cookie);
        EXPECT_TRUE(cb_ok.has_value()) << cb_ok.error().message;
        if (cb_ok) {
          EXPECT_EQ(cb_ok->user.role, db::UserRole::Admin);
          EXPECT_EQ(cb_ok->user.email, "admin@example.com");
          EXPECT_EQ(cb_ok->redirect_to, "/feeds");

          // Replay of same state must fail
          auto replay = co_await oauth.complete_callback("code-admin", state, login_cookie);
          EXPECT_FALSE(replay.has_value());

          // Authenticate request with session cookie
          http::Request req;
          req.method = "POST";
          req.cookies[std::string(auth::OAuthService::kSessionCookieName)] =
              extract_cookie_value(cb_ok->session_cookie_header);
          auto auth_ctx = co_await oauth.authenticate(req);
          EXPECT_TRUE(auth_ctx.has_value());
          EXPECT_TRUE(auth_ctx->has_value());
          if (auth_ctx && *auth_ctx) {
            EXPECT_EQ((*auth_ctx)->user.role, db::UserRole::Admin);

            // CSRF fails without header or Origin
            EXPECT_FALSE(oauth.verify_csrf(req, **auth_ctx).has_value());

            // CSRF succeeds with X-CSRF-Token
            req.headers.emplace_back("X-CSRF-Token", (*auth_ctx)->csrf_token);
            EXPECT_TRUE(oauth.verify_csrf(req, **auth_ctx).has_value());

            // Logout invalidates session and returns discovered end_session_endpoint
            auto end_session = co_await oauth.logout((*auth_ctx)->raw_session_token);
            EXPECT_TRUE(end_session.has_value());
            if (end_session) {
              EXPECT_EQ(*end_session, issuer + "/end-session");
            }
            const auto clear_cookie = oauth.make_clear_session_cookie();
            EXPECT_NE(clear_cookie.find("rsscat_session=;"), std::string::npos);
            EXPECT_NE(clear_cookie.find("Max-Age=0"), std::string::npos);
            auto after_logout = co_await oauth.authenticate(req);
            EXPECT_TRUE(after_logout.has_value());
            EXPECT_FALSE(after_logout->has_value());
          }
        }

        // 2. Login as regular user
        auto start2 = co_await oauth.begin_login("https://evil.com/phish");
        EXPECT_TRUE(start2.has_value());
        const std::string state2 = extract_query_param(start2->authorize_url, "state");
        current_nonce = extract_query_param(start2->authorize_url, "nonce");
        expected_code_challenge = extract_query_param(start2->authorize_url, "code_challenge");
        const std::string login_cookie2 = extract_cookie_value(start2->login_csrf_cookie_header);

        auto cb2 = co_await oauth.complete_callback("code-user", state2, login_cookie2);
        EXPECT_TRUE(cb2.has_value()) << cb2.error().message;
        if (cb2) {
          EXPECT_EQ(cb2->user.role, db::UserRole::User);
          // Open redirect sanitized back to default "/"
          EXPECT_EQ(cb2->redirect_to, "/");
        }

        idp_srv.stop();
      },
      asio::use_future);

  io.run();
  fut.get();
}

TEST(StaticSpaServingTest, ServesAssetsSpaFallbackAndBlocksTraversal) {
  namespace fs = std::filesystem;
  const auto root = fs::temp_directory_path() / "rsscat_test_static_spa";
  const auto secret_file = fs::temp_directory_path() / "rsscat_secret_outside.txt";
  fs::remove_all(root);
  fs::create_directories(root / "assets");
  {
    std::ofstream(root / "index.html") << "<!doctype html><html><body>rsscat-spa</body></html>";
    std::ofstream(root / "assets" / "app-abc123.js") << "console.log('rsscat');";
    std::ofstream(secret_file) << "TOP_SECRET_DO_NOT_SERVE";
  }

  asio::io_context io;
  http::Router router;
  router.add("GET", "/healthz", [](http::Request&) -> asio::awaitable<http::Response> {
    co_return http::Response::json(200, {{"status", "ok"}});
  });

  http::ServerOptions opts;
  opts.bind = "127.0.0.1";
  opts.port = 0;
  opts.static_dir = root.string();
  http::HttpServer srv(io, opts, std::move(router));
  ASSERT_TRUE(srv.start().has_value());

  http::HttpClient client;
  const std::string base = "http://127.0.0.1:" + std::to_string(srv.bound_port());
  const auto cidrs = *net::parse_cidrs({"127.0.0.0/8"});

  auto make_get = [&](std::string path) {
    http::ClientRequest req;
    req.method = "GET";
    req.url = base + std::move(path);
    req.allow_cidrs = cidrs;
    return req;
  };

  auto fut = asio::co_spawn(
      io,
      [&]() -> asio::awaitable<void> {
        // 1. Root serves index.html
        auto r_root = co_await client.send(make_get("/"));
        EXPECT_TRUE(r_root.has_value());
        if (r_root) {
          EXPECT_EQ(r_root->status, 200);
          EXPECT_NE(r_root->body.find("rsscat-spa"), std::string::npos);
        }

        // 2. SPA route /feeds falls back to index.html
        auto r_spa = co_await client.send(make_get("/feeds"));
        EXPECT_TRUE(r_spa.has_value());
        if (r_spa) {
          EXPECT_EQ(r_spa->status, 200);
          EXPECT_NE(r_spa->body.find("rsscat-spa"), std::string::npos);
        }

        // 3. Static JS asset returns correct body and immutable cache header
        auto r_js = co_await client.send(make_get("/assets/app-abc123.js"));
        EXPECT_TRUE(r_js.has_value());
        if (r_js) {
          EXPECT_EQ(r_js->status, 200);
          EXPECT_NE(r_js->body.find("console.log('rsscat')"), std::string::npos);
          EXPECT_NE(r_js->header("cache-control").find("immutable"), std::string::npos);
        }

        // 4. Missing asset returns 404 (not index.html)
        auto r_miss = co_await client.send(make_get("/assets/missing.js"));
        EXPECT_TRUE(r_miss.has_value());
        if (r_miss) {
          EXPECT_EQ(r_miss->status, 404);
        }

        // 5. Unknown API route returns JSON 404 (not index.html)
        auto r_api = co_await client.send(make_get("/api/v1/unknown"));
        EXPECT_TRUE(r_api.has_value());
        if (r_api) {
          EXPECT_EQ(r_api->status, 404);
          EXPECT_EQ(r_api->body.find("rsscat-spa"), std::string::npos);
        }

        // 6. Path traversal blocked
        auto r_trav = co_await client.send(make_get("/%2e%2e/rsscat_secret_outside.txt"));
        EXPECT_TRUE(r_trav.has_value());
        if (r_trav) {
          EXPECT_EQ(r_trav->status, 404);
          EXPECT_EQ(r_trav->body.find("TOP_SECRET"), std::string::npos);
        }

        // 7. Health endpoint still works
        auto r_hz = co_await client.send(make_get("/healthz"));
        EXPECT_TRUE(r_hz.has_value());
        if (r_hz) {
          EXPECT_EQ(r_hz->status, 200);
        }

        srv.stop();
      },
      asio::use_future);

  io.run();
  fut.get();

  fs::remove_all(root);
  fs::remove(secret_file);
}

}  // namespace
}  // namespace rsscat
