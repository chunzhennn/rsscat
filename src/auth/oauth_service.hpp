#pragma once

#include <common/error.hpp>
#include <config/config.hpp>
#include <db/database.hpp>
#include <http/http_client.hpp>
#include <http/http_server.hpp>

#include <boost/asio/awaitable.hpp>
#include <nlohmann/json.hpp>

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace rsscat::auth {

struct OidcMetadata {
  std::string issuer;
  std::string authorization_endpoint;
  std::string token_endpoint;
  std::string userinfo_endpoint;
  std::string jwks_uri;
  std::string end_session_endpoint;
  std::int64_t fetched_at = 0;
};

struct LoginStartResult {
  std::string authorize_url;
  std::string login_csrf_cookie_header;
};

struct CallbackResult {
  db::User user;
  std::string session_cookie_header;
  std::string clear_login_cookie_header;
  std::string redirect_to;
};

class OAuthService {
 public:
  OAuthService(config::AppConfig cfg, std::shared_ptr<db::Database> db,
               std::shared_ptr<http::HttpClient> http_client);

  [[nodiscard]] boost::asio::awaitable<Result<LoginStartResult>> begin_login(
      std::string_view redirect_to);

  [[nodiscard]] boost::asio::awaitable<Result<CallbackResult>> complete_callback(
      std::string_view code, std::string_view state, std::optional<std::string> login_csrf_cookie);

  [[nodiscard]] boost::asio::awaitable<Result<std::optional<http::AuthContext>>> authenticate(
      const http::Request& req);

  [[nodiscard]] Result<void> verify_csrf(const http::Request& req,
                                         const http::AuthContext& auth) const;

  [[nodiscard]] boost::asio::awaitable<Result<std::string>> logout(
      std::string_view raw_session_token);

  [[nodiscard]] std::string make_clear_session_cookie() const;

  static constexpr std::string_view kSessionCookieName = "rsscat_session";
  static constexpr std::string_view kLoginCsrfCookieName = "rsscat_oauth_csrf";

 private:
  [[nodiscard]] boost::asio::awaitable<Result<OidcMetadata>> resolve_metadata();
  [[nodiscard]] boost::asio::awaitable<Result<nlohmann::json>> fetch_jwks(
      const std::string& jwks_uri, bool force_refresh);
  [[nodiscard]] bool evaluate_is_admin(std::string_view subject, std::string_view email,
                                       const nlohmann::json& claims) const;
  [[nodiscard]] std::string redirect_uri() const;
  [[nodiscard]] bool is_secure_cookie() const noexcept;
  [[nodiscard]] std::string sanitize_redirect(std::string_view redirect_to) const;

  config::AppConfig cfg_;
  std::shared_ptr<db::Database> db_;
  std::shared_ptr<http::HttpClient> http_;

  std::mutex cache_mu_;
  std::optional<OidcMetadata> cached_meta_;
  std::optional<nlohmann::json> cached_jwks_;
  std::int64_t jwks_fetched_at_ = 0;
};

}  // namespace rsscat::auth
