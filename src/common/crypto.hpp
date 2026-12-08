#pragma once

#include <common/error.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rsscat::crypto {

[[nodiscard]] Result<std::vector<std::uint8_t>> random_bytes(std::size_t count);
[[nodiscard]] Result<std::string> random_hex(std::size_t num_bytes);
[[nodiscard]] Result<std::string> random_base64url(std::size_t num_bytes);

[[nodiscard]] std::vector<std::uint8_t> sha256_raw(std::string_view input);
[[nodiscard]] std::string sha256_hex(std::string_view input);
[[nodiscard]] std::string hmac_sha256_hex(std::string_view key, std::string_view data);

[[nodiscard]] std::string hex_encode(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::string base64url_encode(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::string base64url_encode(std::string_view bytes);
[[nodiscard]] Result<std::vector<std::uint8_t>> base64url_decode(std::string_view input);
[[nodiscard]] Result<std::string> base64url_decode_string(std::string_view input);

[[nodiscard]] bool constant_time_equals(std::string_view a, std::string_view b) noexcept;

/// Encrypts plaintext using AES-256-GCM with a key derived from key_material.
/// Empty plaintext returns an empty string. Encoded format: "enc:v1:<base64url(iv||ct||tag)>".
[[nodiscard]] Result<std::string> encrypt_aes256_gcm(std::string_view key_material,
                                                     std::string_view plaintext);

/// Decrypts a string produced by encrypt_aes256_gcm. Empty input returns an empty string.
[[nodiscard]] Result<std::string> decrypt_aes256_gcm(std::string_view key_material,
                                                     std::string_view encoded);

}  // namespace rsscat::crypto
