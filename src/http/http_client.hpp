#pragma once

#include <common/error.hpp>
#include <common/net.hpp>

#include <boost/asio/awaitable.hpp>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rsscat::http {

struct ClientRequest {
  std::string method = "GET";
  std::string url;
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
  std::int64_t timeout_ms = 15000;
  std::size_t max_response_bytes = 16U * 1024U * 1024U;
  int max_redirects = 5;
  bool ssrf_check = true;
  std::vector<net::CidrBlock> allow_cidrs;
  bool accept_gzip = true;
  bool verify_tls = true;
};

struct ClientResponse {
  int status = 0;
  std::string final_url;
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;

  [[nodiscard]] std::string header(std::string_view name) const;
};

class HttpClient {
 public:
  HttpClient() = default;

  [[nodiscard]] boost::asio::awaitable<Result<ClientResponse>> send(ClientRequest req) const;
};

}  // namespace rsscat::http
