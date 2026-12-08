#pragma once

#include <common/error.hpp>

#include <boost/asio/ip/address.hpp>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rsscat::net {

struct CidrBlock {
  boost::asio::ip::address network;
  std::uint8_t prefix_len = 0;

  [[nodiscard]] bool contains(const boost::asio::ip::address& addr) const noexcept;
};

[[nodiscard]] Result<CidrBlock> parse_cidr(std::string_view text);
[[nodiscard]] Result<std::vector<CidrBlock>> parse_cidrs(std::span<const std::string> list);

/// Returns true if `addr` is loopback, private (RFC1918), link-local/metadata (169.254/16, fe80::/10),
/// CGNAT (100.64/10), ULA (fc00::/7), multicast, unspecified, or an IPv4-mapped IPv6 address of one.
[[nodiscard]] bool is_blocked_ssrf_ip(const boost::asio::ip::address& addr) noexcept;

/// Returns true if `addr` is allowed given the optional admin allowlist CIDRs.
[[nodiscard]] bool is_ip_allowed(const boost::asio::ip::address& addr,
                                 std::span<const CidrBlock> allow_cidrs) noexcept;

struct ParsedUrl {
  std::string scheme;  // lowercase "http" or "https"
  std::string host;
  std::uint16_t port = 0;
  std::string target;  // path + optional ?query (starts with '/')
  std::string normalized;
};

[[nodiscard]] Result<ParsedUrl> parse_http_url(std::string_view url);

}  // namespace rsscat::net
