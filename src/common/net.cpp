#include <common/net.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>

namespace rsscat::net {

namespace {

namespace ip = boost::asio::ip;

bool match_bytes_prefix(const unsigned char* a, const unsigned char* b,
                        std::uint8_t prefix_len) noexcept {
  const std::size_t full_bytes = prefix_len / 8;
  const std::uint8_t rem_bits = static_cast<std::uint8_t>(prefix_len % 8);
  for (std::size_t i = 0; i < full_bytes; ++i) {
    if (a[i] != b[i]) {
      return false;
    }
  }
  if (rem_bits > 0) {
    const unsigned char mask = static_cast<unsigned char>(0xFFU << (8U - rem_bits));
    if ((a[full_bytes] & mask) != (b[full_bytes] & mask)) {
      return false;
    }
  }
  return true;
}

bool is_blocked_v4(const ip::address_v4& v4) noexcept {
  const auto b = v4.to_bytes();
  // 0.0.0.0/8 (unspecified / "this" network)
  if (b[0] == 0) return true;
  // 10.0.0.0/8 (RFC1918)
  if (b[0] == 10) return true;
  // 100.64.0.0/10 (CGNAT / RFC6598)
  if (b[0] == 100 && (b[1] & 0xC0) == 64) return true;
  // 127.0.0.0/8 (loopback)
  if (b[0] == 127) return true;
  // 169.254.0.0/16 (link-local & cloud metadata 169.254.169.254)
  if (b[0] == 169 && b[1] == 254) return true;
  // 172.16.0.0/12 (RFC1918)
  if (b[0] == 172 && (b[1] & 0xF0) == 16) return true;
  // 192.0.0.0/24 (IETF protocol assignments)
  if (b[0] == 192 && b[1] == 0 && b[2] == 0) return true;
  // 192.0.2.0/24, 198.51.100.0/24, 203.0.113.0/24 (TEST-NET)
  if (b[0] == 192 && b[1] == 0 && b[2] == 2) return true;
  if (b[0] == 198 && b[1] == 51 && b[2] == 100) return true;
  if (b[0] == 203 && b[1] == 0 && b[2] == 113) return true;
  // 192.168.0.0/16 (RFC1918)
  if (b[0] == 192 && b[1] == 168) return true;
  // 198.18.0.0/15 (benchmarking)
  if (b[0] == 198 && (b[1] & 0xFE) == 18) return true;
  // 224.0.0.0/4 (multicast) & 240.0.0.0/4 (reserved/broadcast)
  if (b[0] >= 224) return true;
  return false;
}

bool is_blocked_v6(const ip::address_v6& v6) noexcept {
  if (v6.is_v4_mapped()) {
    return is_blocked_v4(ip::make_address_v4(ip::v4_mapped, v6));
  }
  if (v6.is_unspecified() || v6.is_loopback() || v6.is_link_local() || v6.is_multicast() ||
      v6.is_site_local()) {
    return true;
  }
  const auto b = v6.to_bytes();
  // fc00::/7 (Unique Local Addresses)
  if ((b[0] & 0xFE) == 0xFC) return true;
  // 64:ff9b::/96 (NAT64 well-known prefix -> check embedded IPv4)
  if (b[0] == 0x00 && b[1] == 0x64 && b[2] == 0xFF && b[3] == 0x9B &&
      b[4] == 0 && b[5] == 0 && b[6] == 0 && b[7] == 0 &&
      b[8] == 0 && b[9] == 0 && b[10] == 0 && b[11] == 0) {
    ip::address_v4::bytes_type embedded{b[12], b[13], b[14], b[15]};
    return is_blocked_v4(ip::address_v4(embedded));
  }
  // 2001:db8::/32 (documentation)
  if (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0x0D && b[3] == 0xB8) return true;
  return false;
}

}  // namespace

bool CidrBlock::contains(const ip::address& addr) const noexcept {
  ip::address norm_addr = addr;
  if (norm_addr.is_v6() && norm_addr.to_v6().is_v4_mapped()) {
    norm_addr = ip::make_address_v4(ip::v4_mapped, norm_addr.to_v6());
  }
  if (network.is_v4() && norm_addr.is_v4()) {
    const auto nb = network.to_v4().to_bytes();
    const auto ab = norm_addr.to_v4().to_bytes();
    return match_bytes_prefix(nb.data(), ab.data(), prefix_len);
  }
  if (network.is_v6() && norm_addr.is_v6()) {
    const auto nb = network.to_v6().to_bytes();
    const auto ab = norm_addr.to_v6().to_bytes();
    return match_bytes_prefix(nb.data(), ab.data(), prefix_len);
  }
  return false;
}

Result<CidrBlock> parse_cidr(std::string_view text) {
  const auto slash = text.find('/');
  const auto addr_part = (slash == std::string_view::npos) ? text : text.substr(0, slash);
  boost::system::error_code ec;
  auto addr = ip::make_address(std::string(addr_part), ec);
  if (ec) {
    return make_error(ErrorCode::ConfigError, "invalid IP/CIDR address: " + std::string(text));
  }
  const std::uint8_t max_prefix = addr.is_v4() ? 32 : 128;
  std::uint8_t prefix = max_prefix;
  if (slash != std::string_view::npos) {
    const auto pref_part = text.substr(slash + 1);
    unsigned int parsed = 0;
    auto [ptr, perr] =
        std::from_chars(pref_part.data(), pref_part.data() + pref_part.size(), parsed);
    if (perr != std::errc{} || ptr != pref_part.data() + pref_part.size() || parsed > max_prefix) {
      return make_error(ErrorCode::ConfigError, "invalid CIDR prefix length: " + std::string(text));
    }
    prefix = static_cast<std::uint8_t>(parsed);
  }
  return CidrBlock{addr, prefix};
}

Result<std::vector<CidrBlock>> parse_cidrs(std::span<const std::string> list) {
  std::vector<CidrBlock> out;
  out.reserve(list.size());
  for (const auto& s : list) {
    auto block = parse_cidr(s);
    if (!block) {
      return std::unexpected(block.error());
    }
    out.push_back(*block);
  }
  return out;
}

bool is_blocked_ssrf_ip(const ip::address& addr) noexcept {
  if (addr.is_v4()) {
    return is_blocked_v4(addr.to_v4());
  }
  return is_blocked_v6(addr.to_v6());
}

bool is_ip_allowed(const ip::address& addr, std::span<const CidrBlock> allow_cidrs) noexcept {
  for (const auto& cidr : allow_cidrs) {
    if (cidr.contains(addr)) {
      return true;
    }
  }
  return !is_blocked_ssrf_ip(addr);
}

Result<ParsedUrl> parse_http_url(std::string_view url) {
  const auto scheme_pos = url.find("://");
  if (scheme_pos == std::string_view::npos) {
    return make_error(ErrorCode::InvalidArgument, "URL must include http:// or https://");
  }
  std::string scheme(url.substr(0, scheme_pos));
  std::ranges::transform(scheme, scheme.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  if (scheme != "http" && scheme != "https") {
    return make_error(ErrorCode::InvalidArgument, "only http and https URLs are supported");
  }

  const auto rest = url.substr(scheme_pos + 3);
  if (rest.empty()) {
    return make_error(ErrorCode::InvalidArgument, "URL missing host");
  }

  // Strip fragment (#...)
  const auto hash_pos = rest.find('#');
  const auto no_frag = (hash_pos == std::string_view::npos) ? rest : rest.substr(0, hash_pos);

  // Split authority and path/query
  const auto path_pos = no_frag.find_first_of("/?");
  const auto authority = (path_pos == std::string_view::npos) ? no_frag : no_frag.substr(0, path_pos);
  std::string target;
  if (path_pos == std::string_view::npos) {
    target = "/";
  } else if (no_frag[path_pos] == '?') {
    target = "/" + std::string(no_frag.substr(path_pos));
  } else {
    target = std::string(no_frag.substr(path_pos));
  }

  if (authority.empty()) {
    return make_error(ErrorCode::InvalidArgument, "URL missing host");
  }
  if (authority.find('@') != std::string_view::npos) {
    return make_error(ErrorCode::InvalidArgument, "URL userinfo is not allowed");
  }
  for (char c : authority) {
    if (static_cast<unsigned char>(c) <= 0x20 || c == '\\') {
      return make_error(ErrorCode::InvalidArgument, "URL contains invalid characters");
    }
  }

  std::string host;
  std::uint16_t port = (scheme == "https") ? 443 : 80;
  if (authority.front() == '[') {
    const auto close = authority.find(']');
    if (close == std::string_view::npos) {
      return make_error(ErrorCode::InvalidArgument, "malformed IPv6 host in URL");
    }
    host = std::string(authority.substr(1, close - 1));
    if (close + 1 < authority.size()) {
      if (authority[close + 1] != ':') {
        return make_error(ErrorCode::InvalidArgument, "invalid port delimiter after IPv6 host");
      }
      const auto port_sv = authority.substr(close + 2);
      unsigned int p = 0;
      auto [ptr, perr] = std::from_chars(port_sv.data(), port_sv.data() + port_sv.size(), p);
      if (perr != std::errc{} || ptr != port_sv.data() + port_sv.size() || p == 0 || p > 65535) {
        return make_error(ErrorCode::InvalidArgument, "invalid URL port");
      }
      port = static_cast<std::uint16_t>(p);
    }
  } else {
    const auto colon = authority.rfind(':');
    if (colon != std::string_view::npos) {
      host = std::string(authority.substr(0, colon));
      const auto port_sv = authority.substr(colon + 1);
      unsigned int p = 0;
      auto [ptr, perr] = std::from_chars(port_sv.data(), port_sv.data() + port_sv.size(), p);
      if (perr != std::errc{} || ptr != port_sv.data() + port_sv.size() || p == 0 || p > 65535) {
        return make_error(ErrorCode::InvalidArgument, "invalid URL port");
      }
      port = static_cast<std::uint16_t>(p);
    } else {
      host = std::string(authority);
    }
  }

  if (host.empty()) {
    return make_error(ErrorCode::InvalidArgument, "URL host is empty");
  }

  std::string normalized = scheme + "://";
  if (host.find(':') != std::string::npos) {
    normalized += "[" + host + "]";
  } else {
    normalized += host;
  }
  const bool is_default_port =
      (scheme == "http" && port == 80) || (scheme == "https" && port == 443);
  if (!is_default_port) {
    normalized += ":" + std::to_string(port);
  }
  normalized += target;

  return ParsedUrl{
      .scheme = std::move(scheme),
      .host = std::move(host),
      .port = port,
      .target = std::move(target),
      .normalized = std::move(normalized),
  };
}

}  // namespace rsscat::net
