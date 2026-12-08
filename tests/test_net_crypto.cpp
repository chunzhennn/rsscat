#include <common/crypto.hpp>
#include <common/net.hpp>

#include <gtest/gtest.h>

namespace rsscat {
namespace {

TEST(CryptoTest, RandomSha256HmacAndBase64Url) {
  auto r1 = crypto::random_hex(16);
  auto r2 = crypto::random_hex(16);
  ASSERT_TRUE(r1.has_value());
  ASSERT_TRUE(r2.has_value());
  EXPECT_EQ(r1->size(), 32U);
  EXPECT_NE(*r1, *r2);

  EXPECT_EQ(crypto::sha256_hex("hello"),
            "2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824");

  const std::string sig = crypto::hmac_sha256_hex("secret", "payload");
  EXPECT_EQ(sig.size(), 64U);
  EXPECT_TRUE(crypto::constant_time_equals(sig, crypto::hmac_sha256_hex("secret", "payload")));
  EXPECT_FALSE(crypto::constant_time_equals(sig, crypto::hmac_sha256_hex("other", "payload")));

  const std::string raw("\x00\xff\xfehello+world/=?", 17);
  const std::string b64 = crypto::base64url_encode(raw);
  EXPECT_EQ(b64.find('+'), std::string::npos);
  EXPECT_EQ(b64.find('/'), std::string::npos);
  EXPECT_EQ(b64.find('='), std::string::npos);
  auto dec = crypto::base64url_decode_string(b64);
  ASSERT_TRUE(dec.has_value());
  EXPECT_EQ(*dec, raw);
}

TEST(CryptoTest, Aes256GcmRoundTripTamperAndWrongKey) {
  const std::string key = "session-secret-material-at-least-32-chars-long";
  const std::string plain = "sk-live-secret-token-value-1234567890";

  auto enc1 = crypto::encrypt_aes256_gcm(key, plain);
  auto enc2 = crypto::encrypt_aes256_gcm(key, plain);
  ASSERT_TRUE(enc1.has_value()) << enc1.error().message;
  ASSERT_TRUE(enc2.has_value()) << enc2.error().message;
  EXPECT_TRUE(enc1->starts_with("enc:v1:"));
  EXPECT_EQ(enc1->find(plain), std::string::npos);
  EXPECT_NE(*enc1, *enc2);  // random IV each time

  auto dec = crypto::decrypt_aes256_gcm(key, *enc1);
  ASSERT_TRUE(dec.has_value()) << dec.error().message;
  EXPECT_EQ(*dec, plain);

  // Empty string round-trip
  auto empty_enc = crypto::encrypt_aes256_gcm(key, "");
  ASSERT_TRUE(empty_enc.has_value());
  EXPECT_TRUE(empty_enc->empty());
  auto empty_dec = crypto::decrypt_aes256_gcm(key, "");
  ASSERT_TRUE(empty_dec.has_value());
  EXPECT_TRUE(empty_dec->empty());

  // Wrong key fails authentication
  EXPECT_FALSE(crypto::decrypt_aes256_gcm("wrong-key-material-0000000000000000", *enc1).has_value());

  // Tampered ciphertext fails authentication
  std::string tampered = *enc1;
  tampered.back() = (tampered.back() == 'A') ? 'B' : 'A';
  EXPECT_FALSE(crypto::decrypt_aes256_gcm(key, tampered).has_value());
}

TEST(NetTest, SsrfBlockingAndAllowCidrs) {
  namespace ip = boost::asio::ip;
  EXPECT_TRUE(net::is_blocked_ssrf_ip(ip::make_address("127.0.0.1")));
  EXPECT_TRUE(net::is_blocked_ssrf_ip(ip::make_address("10.1.2.3")));
  EXPECT_TRUE(net::is_blocked_ssrf_ip(ip::make_address("172.16.0.1")));
  EXPECT_TRUE(net::is_blocked_ssrf_ip(ip::make_address("192.168.1.50")));
  EXPECT_TRUE(net::is_blocked_ssrf_ip(ip::make_address("169.254.169.254")));
  EXPECT_TRUE(net::is_blocked_ssrf_ip(ip::make_address("100.64.0.1")));
  EXPECT_TRUE(net::is_blocked_ssrf_ip(ip::make_address("::1")));
  EXPECT_TRUE(net::is_blocked_ssrf_ip(ip::make_address("fe80::1")));
  EXPECT_TRUE(net::is_blocked_ssrf_ip(ip::make_address("fc00::1234")));
  EXPECT_TRUE(net::is_blocked_ssrf_ip(ip::make_address("::ffff:127.0.0.1")));
  EXPECT_TRUE(net::is_blocked_ssrf_ip(ip::make_address("::ffff:169.254.169.254")));
  EXPECT_TRUE(net::is_blocked_ssrf_ip(ip::make_address("64:ff9b::10.0.0.1")));

  EXPECT_FALSE(net::is_blocked_ssrf_ip(ip::make_address("93.184.216.34")));
  EXPECT_FALSE(net::is_blocked_ssrf_ip(ip::make_address("1.1.1.1")));
  EXPECT_FALSE(net::is_blocked_ssrf_ip(ip::make_address("2606:2800:220:1:248:1893:25c8:1946")));

  std::vector<std::string> cidrs = {"10.10.0.0/16", "127.0.0.1/32"};
  auto parsed = net::parse_cidrs(cidrs);
  ASSERT_TRUE(parsed.has_value());
  EXPECT_TRUE(net::is_ip_allowed(ip::make_address("10.10.5.7"), *parsed));
  EXPECT_FALSE(net::is_ip_allowed(ip::make_address("10.11.5.7"), *parsed));
  EXPECT_TRUE(net::is_ip_allowed(ip::make_address("127.0.0.1"), *parsed));
  EXPECT_TRUE(net::is_ip_allowed(ip::make_address("::ffff:127.0.0.1"), *parsed));
}

TEST(NetTest, ParseHttpUrl) {
  auto u1 = net::parse_http_url("HTTPS://Example.com:8443/feed.xml?a=1#frag");
  ASSERT_TRUE(u1.has_value());
  EXPECT_EQ(u1->scheme, "https");
  EXPECT_EQ(u1->host, "Example.com");
  EXPECT_EQ(u1->port, 8443);
  EXPECT_EQ(u1->target, "/feed.xml?a=1");
  EXPECT_EQ(u1->normalized, "https://Example.com:8443/feed.xml?a=1");

  auto u2 = net::parse_http_url("http://[::1]:8080/test");
  ASSERT_TRUE(u2.has_value());
  EXPECT_EQ(u2->host, "::1");
  EXPECT_EQ(u2->port, 8080);

  EXPECT_FALSE(net::parse_http_url("ftp://example.com/a").has_value());
  EXPECT_FALSE(net::parse_http_url("http://user:pass@example.com/").has_value());
  EXPECT_FALSE(net::parse_http_url("https://").has_value());
}

}  // namespace
}  // namespace rsscat
