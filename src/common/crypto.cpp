#include <common/crypto.hpp>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

#include <array>
#include <cstring>

namespace rsscat::crypto {

namespace {

constexpr char kHexDigits[] = "0123456789abcdef";
constexpr char kBase64UrlTable[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

}  // namespace

Result<std::vector<std::uint8_t>> random_bytes(std::size_t count) {
  std::vector<std::uint8_t> out(count);
  if (count == 0) {
    return out;
  }
  if (RAND_bytes(out.data(), static_cast<int>(count)) != 1) {
    return make_error(ErrorCode::Internal, "OpenSSL RAND_bytes failed");
  }
  return out;
}

Result<std::string> random_hex(std::size_t num_bytes) {
  auto bytes = random_bytes(num_bytes);
  if (!bytes) {
    return std::unexpected(bytes.error());
  }
  return hex_encode(*bytes);
}

Result<std::string> random_base64url(std::size_t num_bytes) {
  auto bytes = random_bytes(num_bytes);
  if (!bytes) {
    return std::unexpected(bytes.error());
  }
  return base64url_encode(*bytes);
}

std::vector<std::uint8_t> sha256_raw(std::string_view input) {
  std::vector<std::uint8_t> digest(SHA256_DIGEST_LENGTH);
  SHA256(reinterpret_cast<const unsigned char*>(input.data()), input.size(), digest.data());
  return digest;
}

std::string sha256_hex(std::string_view input) {
  return hex_encode(sha256_raw(input));
}

std::string hmac_sha256_hex(std::string_view key, std::string_view data) {
  std::array<std::uint8_t, EVP_MAX_MD_SIZE> md{};
  unsigned int md_len = 0;
  HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()),
       reinterpret_cast<const unsigned char*>(data.data()), data.size(), md.data(), &md_len);
  return hex_encode(std::span<const std::uint8_t>(md.data(), md_len));
}

std::string hex_encode(std::span<const std::uint8_t> bytes) {
  std::string out;
  out.reserve(bytes.size() * 2);
  for (std::uint8_t b : bytes) {
    out.push_back(kHexDigits[b >> 4]);
    out.push_back(kHexDigits[b & 0x0F]);
  }
  return out;
}

std::string base64url_encode(std::span<const std::uint8_t> bytes) {
  std::string out;
  out.reserve(((bytes.size() + 2) / 3) * 4);
  std::size_t i = 0;
  while (i + 3 <= bytes.size()) {
    const std::uint32_t n = (static_cast<std::uint32_t>(bytes[i]) << 16) |
                            (static_cast<std::uint32_t>(bytes[i + 1]) << 8) |
                            static_cast<std::uint32_t>(bytes[i + 2]);
    out.push_back(kBase64UrlTable[(n >> 18) & 0x3F]);
    out.push_back(kBase64UrlTable[(n >> 12) & 0x3F]);
    out.push_back(kBase64UrlTable[(n >> 6) & 0x3F]);
    out.push_back(kBase64UrlTable[n & 0x3F]);
    i += 3;
  }
  const std::size_t rem = bytes.size() - i;
  if (rem == 1) {
    const std::uint32_t n = static_cast<std::uint32_t>(bytes[i]) << 16;
    out.push_back(kBase64UrlTable[(n >> 18) & 0x3F]);
    out.push_back(kBase64UrlTable[(n >> 12) & 0x3F]);
  } else if (rem == 2) {
    const std::uint32_t n = (static_cast<std::uint32_t>(bytes[i]) << 16) |
                            (static_cast<std::uint32_t>(bytes[i + 1]) << 8);
    out.push_back(kBase64UrlTable[(n >> 18) & 0x3F]);
    out.push_back(kBase64UrlTable[(n >> 12) & 0x3F]);
    out.push_back(kBase64UrlTable[(n >> 6) & 0x3F]);
  }
  return out;
}

std::string base64url_encode(std::string_view bytes) {
  return base64url_encode(std::span<const std::uint8_t>(
      reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()));
}

Result<std::vector<std::uint8_t>> base64url_decode(std::string_view input) {
  auto decode_char = [](unsigned char c) -> int {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '-' || c == '+') return 62;
    if (c == '_' || c == '/') return 63;
    return -1;
  };

  while (!input.empty() && input.back() == '=') {
    input.remove_suffix(1);
  }
  if (input.size() % 4 == 1) {
    return make_error(ErrorCode::InvalidArgument, "invalid base64url length");
  }

  std::vector<std::uint8_t> out;
  out.reserve((input.size() * 3) / 4);

  std::uint32_t buf = 0;
  int bits = 0;
  for (char ch : input) {
    const int val = decode_char(static_cast<unsigned char>(ch));
    if (val < 0) {
      return make_error(ErrorCode::InvalidArgument, "invalid base64url character");
    }
    buf = (buf << 6) | static_cast<std::uint32_t>(val);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<std::uint8_t>((buf >> bits) & 0xFF));
    }
  }
  return out;
}

Result<std::string> base64url_decode_string(std::string_view input) {
  auto bytes = base64url_decode(input);
  if (!bytes) {
    return std::unexpected(bytes.error());
  }
  return std::string(reinterpret_cast<const char*>(bytes->data()), bytes->size());
}

bool constant_time_equals(std::string_view a, std::string_view b) noexcept {
  if (a.size() != b.size()) {
    return false;
  }
  if (a.empty()) {
    return true;
  }
  return CRYPTO_memcmp(a.data(), b.data(), a.size()) == 0;
}

}  // namespace rsscat::crypto
