#pragma once

#include <common/error.hpp>
#include <db/models.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rsscat::http {

struct AuthContext {
  db::User user;
  std::string csrf_token;
  std::string raw_session_token;
};

struct Request {
  std::string method;
  std::string raw_target;
  std::string path;
  std::map<std::string, std::string> query_params;
  std::map<std::string, std::string> path_params;
  std::vector<std::pair<std::string, std::string>> headers;
  std::map<std::string, std::string> cookies;
  std::string body;
  std::string remote_ip;
  bool is_https = false;
  std::optional<AuthContext> auth;

  [[nodiscard]] std::string header(std::string_view name) const;
  [[nodiscard]] std::optional<std::string> query(std::string_view key) const;
  [[nodiscard]] std::optional<std::int64_t> query_int64(std::string_view key) const;
  [[nodiscard]] std::optional<std::int64_t> path_int64(std::string_view key) const;
  [[nodiscard]] std::optional<std::string> cookie(std::string_view key) const;
  [[nodiscard]] Result<nlohmann::json> parse_json_body() const;
};

struct Response {
  int status = 200;
  std::string content_type = "application/json; charset=utf-8";
  std::vector<std::pair<std::string, std::string>> headers;
  std::vector<std::string> set_cookies;
  std::string body;

  [[nodiscard]] static Response json(int status, const nlohmann::json& j);
  [[nodiscard]] static Response error(const Error& err);
  [[nodiscard]] static Response redirect(std::string location, int status = 302);
  [[nodiscard]] static Response no_content();
};

using Handler = std::function<boost::asio::awaitable<Response>(Request&)>;
using Middleware =
    std::function<boost::asio::awaitable<Response>(Request&, const Handler& next)>;

class Router {
 public:
  void add(std::string method, std::string pattern, Handler handler);
  void set_fallback(Handler handler);
  [[nodiscard]] boost::asio::awaitable<Response> dispatch(Request& req) const;

 private:
  struct Route {
    std::string method;
    std::vector<std::string> segments;
    Handler handler;
  };
  std::vector<Route> routes_;
  Handler fallback_;
};

struct ServerOptions {
  std::string bind = "127.0.0.1";
  std::uint16_t port = 8080;
  bool trust_proxy_headers = false;
  std::vector<std::string> allowed_cors_origins;
  std::string static_dir;
  std::size_t max_body_bytes = 1024 * 1024;
  std::int64_t io_timeout_ms = 30000;
};

class HttpServer {
 public:
  HttpServer(boost::asio::io_context& io, ServerOptions opts, Router router);
  ~HttpServer();

  HttpServer(const HttpServer&) = delete;
  HttpServer& operator=(const HttpServer&) = delete;

  Result<void> start();
  void stop();
  [[nodiscard]] std::uint16_t bound_port() const noexcept { return bound_port_; }

 private:
  boost::asio::awaitable<void> accept_loop();
  boost::asio::awaitable<void> handle_session(boost::asio::ip::tcp::socket socket);
  void apply_cors(const Request& req, Response& resp) const;
  [[nodiscard]] Response serve_static(const Request& req) const;

  boost::asio::io_context& io_;
  ServerOptions opts_;
  Router router_;
  boost::asio::ip::tcp::acceptor acceptor_;
  std::filesystem::path static_root_;
  std::uint16_t bound_port_ = 0;
  bool running_ = false;
};

[[nodiscard]] std::string url_decode(std::string_view s);
[[nodiscard]] std::string url_encode(std::string_view s);

}  // namespace rsscat::http
