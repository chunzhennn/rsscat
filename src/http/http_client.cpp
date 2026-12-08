#include <http/http_client.hpp>

#include <librss/discovery.hpp>

#include <boost/asio/as_tuple.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/asio/this_coro.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/ssl.hpp>

#include <openssl/ssl.h>
#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <chrono>

namespace rsscat::http {

namespace {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace bhttp = beast::http;
namespace ssl = asio::ssl;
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

Result<std::string> decompress_gzip_or_deflate(std::string_view input, std::size_t max_out) {
  if (input.empty()) return std::string{};
  z_stream zs{};
  if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK) {
    return make_error(ErrorCode::NetworkError, "zlib inflateInit2 failed");
  }
  struct Guard {
    z_stream* s;
    ~Guard() { inflateEnd(s); }
  } guard{&zs};

  zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(input.data()));
  zs.avail_in = static_cast<uInt>(input.size());

  std::string out;
  char buf[16384];
  int ret = Z_OK;
  while (ret != Z_STREAM_END) {
    zs.next_out = reinterpret_cast<Bytef*>(buf);
    zs.avail_out = sizeof(buf);
    ret = inflate(&zs, Z_NO_FLUSH);
    if (ret != Z_OK && ret != Z_STREAM_END) {
      return make_error(ErrorCode::NetworkError, "gzip decompression failed");
    }
    const std::size_t produced = sizeof(buf) - zs.avail_out;
    if (out.size() + produced > max_out) {
      return make_error(ErrorCode::NetworkError, "decompressed HTTP response exceeds size limit");
    }
    out.append(buf, produced);
    if (ret == Z_OK && zs.avail_in == 0 && produced == 0) {
      break;
    }
  }
  return out;
}

bhttp::verb parse_verb(std::string_view m) {
  if (iequals(m, "GET")) return bhttp::verb::get;
  if (iequals(m, "POST")) return bhttp::verb::post;
  if (iequals(m, "PUT")) return bhttp::verb::put;
  if (iequals(m, "PATCH")) return bhttp::verb::patch;
  if (iequals(m, "DELETE")) return bhttp::verb::delete_;
  if (iequals(m, "HEAD")) return bhttp::verb::head;
  return bhttp::verb::get;
}

bool is_redirect_status(int status) noexcept {
  return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

Error map_beast_error(const boost::system::error_code& ec, std::string_view context) {
  if (ec == beast::error::timeout || ec == asio::error::timed_out) {
    return Error{ErrorCode::Timeout, std::string(context) + ": timeout"};
  }
  return Error{ErrorCode::NetworkError, std::string(context) + ": " + ec.message()};
}

template <class Stream>
asio::awaitable<Result<ClientResponse>> exchange_http(Stream& stream,
                                                      const bhttp::request<bhttp::string_body>& req,
                                                      std::size_t max_response_bytes,
                                                      std::string final_url) {
  auto [wec, written] =
      co_await bhttp::async_write(stream, req, asio::as_tuple(asio::use_awaitable));
  (void)written;
  if (wec) {
    co_return std::unexpected(map_beast_error(wec, "HTTP write failed"));
  }

  beast::flat_buffer buffer;
  bhttp::response_parser<bhttp::string_body> parser;
  parser.body_limit(max_response_bytes);
  parser.header_limit(64 * 1024);

  auto [rec, read_bytes] =
      co_await bhttp::async_read(stream, buffer, parser, asio::as_tuple(asio::use_awaitable));
  (void)read_bytes;
  if (rec) {
    if (rec == bhttp::error::body_limit) {
      co_return make_error(ErrorCode::NetworkError, "HTTP response body exceeds size limit");
    }
    co_return std::unexpected(map_beast_error(rec, "HTTP read failed"));
  }

  auto msg = parser.release();
  ClientResponse out;
  out.status = static_cast<int>(msg.result_int());
  out.final_url = std::move(final_url);
  for (const auto& f : msg) {
    out.headers.emplace_back(std::string(f.name_string()), std::string(f.value()));
  }
  out.body = std::move(msg.body());

  const std::string ce = out.header("content-encoding");
  if (iequals(ce, "gzip") || iequals(ce, "x-gzip")) {
    auto dec = decompress_gzip_or_deflate(out.body, max_response_bytes);
    if (!dec) co_return std::unexpected(dec.error());
    out.body = std::move(*dec);
  }
  co_return out;
}

}  // namespace

std::string ClientResponse::header(std::string_view name) const {
  for (const auto& [k, v] : headers) {
    if (iequals(k, name)) return v;
  }
  return {};
}

asio::awaitable<Result<ClientResponse>> HttpClient::send(ClientRequest req) const {
  auto ex = co_await asio::this_coro::executor;
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max<std::int64_t>(req.timeout_ms, 500));

  std::string current_url = req.url;
  std::string current_method = req.method;
  std::string current_body = req.body;
  int redirects_left = std::max(0, req.max_redirects);

  while (true) {
    const auto now = std::chrono::steady_clock::now();
    if (now >= deadline) {
      co_return make_error(ErrorCode::Timeout, "HTTP request timed out");
    }
    const auto remaining =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);

    auto parsed = net::parse_http_url(current_url);
    if (!parsed) {
      co_return std::unexpected(parsed.error());
    }

    // Resolve DNS (or validate directly if host is already an IP literal)
    std::vector<tcp::endpoint> validated_endpoints;
    boost::system::error_code ip_ec;
    const auto literal_ip = asio::ip::make_address(parsed->host, ip_ec);
    if (!ip_ec) {
      if (req.ssrf_check && !net::is_ip_allowed(literal_ip, req.allow_cidrs)) {
        co_return make_error(ErrorCode::SsrfBlocked,
                             "blocked request to restricted IP address " + literal_ip.to_string());
      }
      validated_endpoints.emplace_back(literal_ip, parsed->port);
    } else {
      tcp::resolver resolver(ex);
      auto [res_ec, results] = co_await resolver.async_resolve(
          parsed->host, std::to_string(parsed->port), asio::as_tuple(asio::use_awaitable));
      if (res_ec) {
        co_return make_error(ErrorCode::NetworkError,
                             "DNS resolution failed for " + parsed->host + ": " + res_ec.message());
      }
      for (const auto& entry : results) {
        const auto ep = entry.endpoint();
        if (req.ssrf_check && !net::is_ip_allowed(ep.address(), req.allow_cidrs)) {
          co_return make_error(ErrorCode::SsrfBlocked,
                               "blocked request to restricted IP address " + ep.address().to_string());
        }
        validated_endpoints.push_back(ep);
      }
    }
    if (validated_endpoints.empty()) {
      co_return make_error(ErrorCode::NetworkError, "DNS returned no endpoints for " + parsed->host);
    }

    // Build HTTP/1.1 request
    bhttp::request<bhttp::string_body> breq;
    breq.version(11);
    breq.method(parse_verb(current_method));
    breq.target(parsed->target);

    std::string host_hdr = parsed->host;
    if (host_hdr.find(':') != std::string::npos) {
      host_hdr = "[" + host_hdr + "]";
    }
    const bool default_port = (parsed->scheme == "http" && parsed->port == 80) ||
                              (parsed->scheme == "https" && parsed->port == 443);
    if (!default_port) {
      host_hdr += ":" + std::to_string(parsed->port);
    }
    breq.set(bhttp::field::host, host_hdr);
    breq.set(bhttp::field::connection, "close");

    bool has_ua = false;
    bool has_ae = false;
    for (const auto& [k, v] : req.headers) {
      if (iequals(k, "host") || iequals(k, "connection") || iequals(k, "content-length")) {
        continue;
      }
      if (iequals(k, "user-agent")) has_ua = true;
      if (iequals(k, "accept-encoding")) has_ae = true;
      breq.set(k, v);
    }
    if (!has_ua) {
      breq.set(bhttp::field::user_agent, "rsscat/0.1");
    }
    if (req.accept_gzip && !has_ae) {
      breq.set(bhttp::field::accept_encoding, "gzip");
    }
    if (!current_body.empty()) {
      breq.body() = current_body;
      breq.prepare_payload();
    }

    Result<ClientResponse> resp = make_error(ErrorCode::Internal, "uninitialized");
    if (parsed->scheme == "https") {
      ssl::context ssl_ctx(ssl::context::tls_client);
      if (req.verify_tls) {
        ssl_ctx.set_default_verify_paths();
        ssl_ctx.set_verify_mode(ssl::verify_peer);
      } else {
        ssl_ctx.set_verify_mode(ssl::verify_none);
      }

      beast::ssl_stream<beast::tcp_stream> stream(ex, ssl_ctx);
      beast::get_lowest_layer(stream).expires_after(remaining);

      if (!SSL_set_tlsext_host_name(stream.native_handle(), parsed->host.c_str())) {
        co_return make_error(ErrorCode::NetworkError, "failed to set TLS SNI hostname");
      }
      if (req.verify_tls) {
        stream.set_verify_callback(ssl::host_name_verification(parsed->host));
      }

      auto [cec, ep] = co_await beast::get_lowest_layer(stream).async_connect(
          validated_endpoints, asio::as_tuple(asio::use_awaitable));
      (void)ep;
      if (cec) {
        co_return std::unexpected(map_beast_error(cec, "TCP connect failed"));
      }

      auto [hec] =
          co_await stream.async_handshake(ssl::stream_base::client, asio::as_tuple(asio::use_awaitable));
      if (hec) {
        co_return std::unexpected(map_beast_error(hec, "TLS handshake failed"));
      }

      resp = co_await exchange_http(stream, breq, req.max_response_bytes, parsed->normalized);
      beast::error_code sec;
      (void)stream.lowest_layer().close(sec);
    } else {
      beast::tcp_stream stream(ex);
      stream.expires_after(remaining);
      auto [cec, ep] =
          co_await stream.async_connect(validated_endpoints, asio::as_tuple(asio::use_awaitable));
      (void)ep;
      if (cec) {
        co_return std::unexpected(map_beast_error(cec, "TCP connect failed"));
      }

      resp = co_await exchange_http(stream, breq, req.max_response_bytes, parsed->normalized);
      beast::error_code sec;
      (void)stream.socket().close(sec);
    }

    if (!resp) {
      co_return std::unexpected(resp.error());
    }

    if (is_redirect_status(resp->status) && redirects_left > 0) {
      const std::string loc = resp->header("location");
      if (!loc.empty()) {
        current_url = librss::resolve_url(parsed->normalized, loc);
        if (resp->status == 303 ||
            ((resp->status == 301 || resp->status == 302) && iequals(current_method, "POST"))) {
          current_method = "GET";
          current_body.clear();
        }
        --redirects_left;
        continue;
      }
    }

    co_return resp;
  }
}

}  // namespace rsscat::http
