#include <http/http_server.hpp>

#include <boost/asio/as_tuple.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <fstream>

namespace rsscat::http {

namespace {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace bhttp = beast::http;
using tcp = asio::ip::tcp;

bool iequals(std::string_view a, std::string_view b) noexcept {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) !=
        std::tolower(static_cast<unsigned char>(b[i]))) {
      return false;
    }
  }
  return true;
}

std::string_view trim_sv(std::string_view s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
  return s;
}

std::vector<std::string> split_path(std::string_view path) {
  std::vector<std::string> parts;
  std::size_t i = 0;
  while (i < path.size()) {
    while (i < path.size() && path[i] == '/') ++i;
    if (i >= path.size()) break;
    std::size_t j = path.find('/', i);
    if (j == std::string_view::npos) j = path.size();
    parts.emplace_back(path.substr(i, j - i));
    i = j;
  }
  return parts;
}

std::map<std::string, std::string> parse_query_string(std::string_view qs) {
  std::map<std::string, std::string> out;
  std::size_t i = 0;
  while (i < qs.size()) {
    std::size_t amp = qs.find('&', i);
    if (amp == std::string_view::npos) amp = qs.size();
    const auto pair = qs.substr(i, amp - i);
    if (!pair.empty()) {
      const auto eq = pair.find('=');
      if (eq == std::string_view::npos) {
        out[url_decode(pair)] = "";
      } else {
        out[url_decode(pair.substr(0, eq))] = url_decode(pair.substr(eq + 1));
      }
    }
    i = amp + 1;
  }
  return out;
}

std::string percent_decode_path(std::string_view s) {
  auto hex_val = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  std::string out;
  out.reserve(s.size());
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size()) {
      const int hi = hex_val(s[i + 1]);
      const int lo = hex_val(s[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
        continue;
      }
    }
    out.push_back(s[i]);
  }
  return out;
}

bool is_within_root(const std::filesystem::path& candidate,
                    const std::filesystem::path& root) {
  auto rit = root.begin();
  auto cit = candidate.begin();
  for (; rit != root.end(); ++rit, ++cit) {
    if (cit == candidate.end() || *cit != *rit) return false;
  }
  return true;
}

std::string content_type_for_path(const std::filesystem::path& p) {
  std::string ext = p.extension().string();
  std::ranges::transform(ext, ext.begin(),
                         [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (ext == ".html" || ext == ".htm") return "text/html; charset=utf-8";
  if (ext == ".js" || ext == ".mjs") return "application/javascript; charset=utf-8";
  if (ext == ".css") return "text/css; charset=utf-8";
  if (ext == ".json") return "application/json; charset=utf-8";
  if (ext == ".png") return "image/png";
  if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
  if (ext == ".webp") return "image/webp";
  if (ext == ".gif") return "image/gif";
  if (ext == ".svg") return "image/svg+xml";
  if (ext == ".ico") return "image/x-icon";
  if (ext == ".woff2") return "font/woff2";
  if (ext == ".woff") return "font/woff";
  if (ext == ".txt") return "text/plain; charset=utf-8";
  if (ext == ".map") return "application/json; charset=utf-8";
  return "application/octet-stream";
}

bool read_file_bytes(const std::filesystem::path& p, std::string& out) {
  std::ifstream ifs(p, std::ios::binary | std::ios::ate);
  if (!ifs) return false;
  const auto sz = ifs.tellg();
  if (sz < 0) return false;
  out.resize(static_cast<std::size_t>(sz));
  ifs.seekg(0, std::ios::beg);
  if (sz > 0 && !ifs.read(out.data(), sz)) return false;
  return true;
}

std::map<std::string, std::string> parse_cookies(std::string_view header_val) {
  std::map<std::string, std::string> out;
  std::size_t i = 0;
  while (i < header_val.size()) {
    std::size_t semi = header_val.find(';', i);
    if (semi == std::string_view::npos) semi = header_val.size();
    const auto part = trim_sv(header_val.substr(i, semi - i));
    const auto eq = part.find('=');
    if (eq != std::string_view::npos) {
      out[std::string(trim_sv(part.substr(0, eq)))] =
          std::string(trim_sv(part.substr(eq + 1)));
    }
    i = semi + 1;
  }
  return out;
}

}  // namespace

std::string url_decode(std::string_view s) {
  auto hex_val = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  std::string out;
  out.reserve(s.size());
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '+') {
      out.push_back(' ');
    } else if (s[i] == '%' && i + 2 < s.size()) {
      const int hi = hex_val(s[i + 1]);
      const int lo = hex_val(s[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
      } else {
        out.push_back(s[i]);
      }
    } else {
      out.push_back(s[i]);
    }
  }
  return out;
}

std::string url_encode(std::string_view s) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(s.size() * 3);
  for (char raw_c : s) {
    const auto c = static_cast<unsigned char>(raw_c);
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(kHex[c >> 4]);
      out.push_back(kHex[c & 0x0F]);
    }
  }
  return out;
}

std::string Request::header(std::string_view name) const {
  for (const auto& [k, v] : headers) {
    if (iequals(k, name)) return v;
  }
  return {};
}

std::optional<std::string> Request::query(std::string_view key) const {
  auto it = query_params.find(std::string(key));
  if (it == query_params.end()) return std::nullopt;
  return it->second;
}

std::optional<std::int64_t> Request::query_int64(std::string_view key) const {
  auto q = query(key);
  if (!q || q->empty()) return std::nullopt;
  std::int64_t val = 0;
  auto [ptr, ec] = std::from_chars(q->data(), q->data() + q->size(), val);
  if (ec != std::errc{} || ptr != q->data() + q->size()) return std::nullopt;
  return val;
}

std::optional<std::int64_t> Request::path_int64(std::string_view key) const {
  auto it = path_params.find(std::string(key));
  if (it == path_params.end() || it->second.empty()) return std::nullopt;
  std::int64_t val = 0;
  auto [ptr, ec] =
      std::from_chars(it->second.data(), it->second.data() + it->second.size(), val);
  if (ec != std::errc{} || ptr != it->second.data() + it->second.size()) return std::nullopt;
  return val;
}

std::optional<std::string> Request::cookie(std::string_view key) const {
  auto it = cookies.find(std::string(key));
  if (it == cookies.end()) return std::nullopt;
  return it->second;
}

Result<nlohmann::json> Request::parse_json_body() const {
  if (body.empty()) {
    return make_error(ErrorCode::InvalidArgument, "request body is empty");
  }
  try {
    auto j = nlohmann::json::parse(body);
    if (!j.is_object()) {
      return make_error(ErrorCode::InvalidArgument, "JSON body must be an object");
    }
    return j;
  } catch (const nlohmann::json::exception& e) {
    return make_error(ErrorCode::InvalidArgument, std::string("invalid JSON body: ") + e.what());
  }
}

Response Response::json(int status, const nlohmann::json& j) {
  Response r;
  r.status = status;
  r.content_type = "application/json; charset=utf-8";
  r.body = j.dump();
  return r;
}

Response Response::error(const Error& err) {
  return Response::json(http_status_for(err.code), err.to_json());
}

Response Response::redirect(std::string location, int status) {
  Response r;
  r.status = status;
  r.content_type = "text/plain; charset=utf-8";
  r.headers.emplace_back("Location", std::move(location));
  return r;
}

Response Response::no_content() {
  Response r;
  r.status = 204;
  r.content_type.clear();
  return r;
}

void Router::add(std::string method, std::string pattern, Handler handler) {
  routes_.push_back(Route{
      .method = std::move(method),
      .segments = split_path(pattern),
      .handler = std::move(handler),
  });
}

void Router::set_fallback(Handler handler) {
  fallback_ = std::move(handler);
}

asio::awaitable<Response> Router::dispatch(Request& req) const {
  const auto req_segs = split_path(req.path);
  bool path_matched = false;

  for (const auto& route : routes_) {
    if (route.segments.size() != req_segs.size()) continue;
    std::map<std::string, std::string> params;
    bool ok = true;
    for (std::size_t i = 0; i < route.segments.size(); ++i) {
      if (!route.segments[i].empty() && route.segments[i][0] == ':') {
        params[route.segments[i].substr(1)] = url_decode(req_segs[i]);
      } else if (route.segments[i] != req_segs[i]) {
        ok = false;
        break;
      }
    }
    if (!ok) continue;
    path_matched = true;
    if (route.method != req.method) continue;

    req.path_params = std::move(params);
    try {
      co_return co_await route.handler(req);
    } catch (const std::exception& e) {
      spdlog::error("Unhandled exception in {} {}: {}", req.method, req.path, e.what());
      co_return Response::error(Error{ErrorCode::Internal, "internal server error"});
    }
  }

  if (path_matched) {
    co_return Response::error(Error{ErrorCode::InvalidArgument, "method not allowed"});
  }
  if (fallback_) {
    try {
      co_return co_await fallback_(req);
    } catch (const std::exception& e) {
      spdlog::error("Unhandled exception in fallback {} {}: {}", req.method, req.path, e.what());
      co_return Response::error(Error{ErrorCode::Internal, "internal server error"});
    }
  }
  co_return Response::error(Error{ErrorCode::NotFound, "route not found"});
}

HttpServer::HttpServer(asio::io_context& io, ServerOptions opts, Router router)
    : io_(io), opts_(std::move(opts)), router_(std::move(router)), acceptor_(io) {}

HttpServer::~HttpServer() {
  stop();
}

Response HttpServer::serve_static(const Request& req) const {
  if (static_root_.empty() || (req.method != "GET" && req.method != "HEAD")) {
    return Response::error(Error{ErrorCode::NotFound, "route not found"});
  }
  if (req.path == "/api" || req.path.starts_with("/api/") || req.path == "/healthz") {
    return Response::error(Error{ErrorCode::NotFound, "route not found"});
  }
  const std::string decoded = percent_decode_path(req.path);
  if (decoded.find('\0') != std::string::npos || decoded.find('\\') != std::string::npos) {
    return Response::error(Error{ErrorCode::NotFound, "not found"});
  }

  std::string rel = decoded;
  while (!rel.empty() && rel.front() == '/') rel.erase(rel.begin());

  std::filesystem::path rel_path(rel);
  for (const auto& part : rel_path) {
    if (part == "..") {
      return Response::error(Error{ErrorCode::NotFound, "not found"});
    }
  }

  auto make_file_response = [&](const std::filesystem::path& file_path,
                                std::string_view cache_control) -> Response {
    std::string body;
    if (!read_file_bytes(file_path, body)) {
      return Response::error(Error{ErrorCode::NotFound, "not found"});
    }
    Response r;
    r.status = 200;
    r.content_type = content_type_for_path(file_path);
    r.headers.emplace_back("Cache-Control", std::string(cache_control));
    r.body = std::move(body);
    return r;
  };

  std::error_code fs_ec;
  if (!rel.empty()) {
    const auto candidate = std::filesystem::weakly_canonical(static_root_ / rel_path, fs_ec);
    if (!fs_ec && is_within_root(candidate, static_root_) &&
        std::filesystem::is_regular_file(candidate, fs_ec) && !fs_ec) {
      std::string_view cache = "public, max-age=3600";
      if (rel.starts_with("assets/")) {
        cache = "public, max-age=31536000, immutable";
      } else if (candidate.extension() == ".html") {
        cache = "no-cache";
      }
      return make_file_response(candidate, cache);
    }

    // Missing concrete asset path (e.g. /assets/foo.js or /favicon.ico) -> real 404
    const bool has_ext = rel_path.has_filename() && rel_path.filename().has_extension();
    if (rel.starts_with("assets/") || has_ext) {
      Response r;
      r.status = 404;
      r.content_type = "text/plain; charset=utf-8";
      r.body = "Not Found";
      return r;
    }
  }

  // SPA client-side route fallback -> index.html
  const auto index_path = static_root_ / "index.html";
  if (std::filesystem::is_regular_file(index_path, fs_ec) && !fs_ec) {
    return make_file_response(index_path, "no-cache");
  }
  return Response::error(Error{ErrorCode::NotFound, "route not found"});
}

Result<void> HttpServer::start() {
  if (!opts_.static_dir.empty()) {
    std::error_code fs_ec;
    auto canon = std::filesystem::weakly_canonical(opts_.static_dir, fs_ec);
    if (!fs_ec && std::filesystem::is_directory(canon, fs_ec) && !fs_ec) {
      static_root_ = std::move(canon);
      router_.set_fallback([this](Request& req) -> asio::awaitable<Response> {
        co_return serve_static(req);
      });
    } else {
      spdlog::warn("Configured static_dir '{}' does not exist or is not a directory; static UI serving disabled",
                   opts_.static_dir);
    }
  }

  boost::system::error_code ec;
  auto addr = asio::ip::make_address(opts_.bind, ec);
  if (ec) {
    return make_error(ErrorCode::ConfigError,
                      "invalid server bind address '" + opts_.bind + "': " + ec.message());
  }
  tcp::endpoint ep(addr, opts_.port);
  acceptor_.open(ep.protocol(), ec);
  if (ec) return make_error(ErrorCode::Internal, "acceptor open failed: " + ec.message());
  acceptor_.set_option(asio::socket_base::reuse_address(true), ec);
  acceptor_.bind(ep, ec);
  if (ec) return make_error(ErrorCode::Internal, "acceptor bind failed: " + ec.message());
  acceptor_.listen(asio::socket_base::max_listen_connections, ec);
  if (ec) return make_error(ErrorCode::Internal, "acceptor listen failed: " + ec.message());

  bound_port_ = acceptor_.local_endpoint().port();
  running_ = true;
  asio::co_spawn(io_, accept_loop(), asio::detached);
  return {};
}

void HttpServer::stop() {
  if (!running_) return;
  running_ = false;
  boost::system::error_code ec;
  acceptor_.cancel(ec);
  acceptor_.close(ec);
}

void HttpServer::apply_cors(const Request& req, Response& resp) const {
  const std::string origin = req.header("origin");
  if (origin.empty()) return;
  if (std::ranges::find(opts_.allowed_cors_origins, origin) != opts_.allowed_cors_origins.end()) {
    resp.headers.emplace_back("Access-Control-Allow-Origin", origin);
    resp.headers.emplace_back("Access-Control-Allow-Credentials", "true");
    resp.headers.emplace_back("Vary", "Origin");
  }
}

asio::awaitable<void> HttpServer::accept_loop() {
  while (running_) {
    auto [ec, socket] = co_await acceptor_.async_accept(asio::as_tuple(asio::use_awaitable));
    if (ec) {
      if (running_) {
        spdlog::warn("HTTP accept error: {}", ec.message());
      }
      break;
    }
    asio::co_spawn(io_, handle_session(std::move(socket)), asio::detached);
  }
}

asio::awaitable<void> HttpServer::handle_session(tcp::socket socket) {
  beast::tcp_stream stream(std::move(socket));
  beast::flat_buffer buffer;

  boost::system::error_code peer_ec;
  const auto remote_ep = stream.socket().remote_endpoint(peer_ec);
  const std::string peer_ip = peer_ec ? "" : remote_ep.address().to_string();

  for (;;) {
    stream.expires_after(std::chrono::milliseconds(opts_.io_timeout_ms));
    bhttp::request_parser<bhttp::string_body> parser;
    parser.body_limit(opts_.max_body_bytes);
    parser.header_limit(64 * 1024);

    auto [rec, bytes] =
        co_await bhttp::async_read(stream, buffer, parser, asio::as_tuple(asio::use_awaitable));
    (void)bytes;
    if (rec == bhttp::error::end_of_stream || rec == asio::error::operation_aborted ||
        rec == beast::error::timeout) {
      break;
    }
    if (rec) {
      bhttp::response<bhttp::string_body> err_resp{bhttp::status::bad_request, 11};
      err_resp.set(bhttp::field::content_type, "application/json; charset=utf-8");
      err_resp.body() =
          Error{ErrorCode::InvalidArgument, "malformed HTTP request: " + rec.message()}
              .to_json()
              .dump();
      err_resp.keep_alive(false);
      err_resp.prepare_payload();
      (void)co_await bhttp::async_write(stream, err_resp, asio::as_tuple(asio::use_awaitable));
      break;
    }

    auto breq = parser.release();
    const bool keep_alive = breq.keep_alive();

    Request req;
    req.method = std::string(breq.method_string());
    req.raw_target = std::string(breq.target());
    const auto qpos = req.raw_target.find('?');
    if (qpos == std::string::npos) {
      req.path = req.raw_target;
    } else {
      req.path = req.raw_target.substr(0, qpos);
      req.query_params = parse_query_string(std::string_view(req.raw_target).substr(qpos + 1));
    }
    for (const auto& f : breq) {
      req.headers.emplace_back(std::string(f.name_string()), std::string(f.value()));
    }
    if (const std::string ck = req.header("cookie"); !ck.empty()) {
      req.cookies = parse_cookies(ck);
    }
    req.body = std::move(breq.body());
    req.remote_ip = peer_ip;
    if (opts_.trust_proxy_headers) {
      if (const auto xff = req.header("x-forwarded-for"); !xff.empty()) {
        const auto comma = xff.find(',');
        req.remote_ip = std::string(trim_sv(std::string_view(xff).substr(0, comma)));
      }
      if (iequals(req.header("x-forwarded-proto"), "https")) {
        req.is_https = true;
      }
    }

    Response resp;
    if (req.method == "OPTIONS") {
      resp = Response::no_content();
      apply_cors(req, resp);
      resp.headers.emplace_back("Access-Control-Allow-Methods",
                                "GET, POST, PUT, PATCH, DELETE, OPTIONS");
      resp.headers.emplace_back("Access-Control-Allow-Headers",
                                "Content-Type, X-CSRF-Token");
      resp.headers.emplace_back("Access-Control-Max-Age", "600");
    } else {
      resp = co_await router_.dispatch(req);
      apply_cors(req, resp);
    }

    bhttp::response<bhttp::string_body> bresp{
        static_cast<bhttp::status>(resp.status), breq.version()};
    bresp.set(bhttp::field::server, "rsscat/0.1");
    bresp.set("X-Content-Type-Options", "nosniff");
    bresp.set("X-Frame-Options", "DENY");
    bresp.set("Cache-Control", "no-store");
    if (!resp.content_type.empty()) {
      bresp.set(bhttp::field::content_type, resp.content_type);
    }
    for (const auto& [k, v] : resp.headers) {
      bresp.set(k, v);
    }
    for (const auto& ck : resp.set_cookies) {
      bresp.insert(bhttp::field::set_cookie, ck);
    }
    bresp.keep_alive(keep_alive);
    if (req.method == "HEAD") {
      bresp.content_length(resp.body.size());
      bresp.body().clear();
    } else {
      bresp.body() = std::move(resp.body);
      bresp.prepare_payload();
    }

    auto [wec, wbytes] =
        co_await bhttp::async_write(stream, bresp, asio::as_tuple(asio::use_awaitable));
    (void)wbytes;
    if (wec || !keep_alive) {
      break;
    }
  }

  beast::error_code sec;
  (void)stream.socket().shutdown(tcp::socket::shutdown_send, sec);
}

}  // namespace rsscat::http
