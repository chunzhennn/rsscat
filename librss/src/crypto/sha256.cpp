#include "crypto/sha256.hpp"

#include <bit>
#include <cstring>

namespace librss::detail {
namespace {

constexpr std::array<std::uint32_t, 64> kRoundConstants = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U,
    0xab1c5ed5U, 0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU,
    0x9bdc06a7U, 0xc19bf174U, 0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU,
    0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU, 0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
    0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U, 0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU,
    0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U, 0xa2bfe8a1U, 0xa81a664bU,
    0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U, 0x19a4c116U,
    0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U,
    0xc67178f2U,
};

[[nodiscard]] constexpr std::uint32_t load_be32(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint32_t>(p[0]) << 24U) | (static_cast<std::uint32_t>(p[1]) << 16U) |
           (static_cast<std::uint32_t>(p[2]) << 8U) | static_cast<std::uint32_t>(p[3]);
}

constexpr void store_be32(std::uint8_t* p, std::uint32_t v) noexcept {
    p[0] = static_cast<std::uint8_t>((v >> 24U) & 0xFFU);
    p[1] = static_cast<std::uint8_t>((v >> 16U) & 0xFFU);
    p[2] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
    p[3] = static_cast<std::uint8_t>(v & 0xFFU);
}

constexpr void store_be64(std::uint8_t* p, std::uint64_t v) noexcept {
    for (std::size_t i = 0; i < 8; ++i) {
        p[i] = static_cast<std::uint8_t>((v >> (56U - i * 8U)) & 0xFFU);
    }
}

} // namespace

void Sha256::transform(const std::uint8_t block[64]) noexcept {
    std::array<std::uint32_t, 64> w{};
    for (std::size_t i = 0; i < 16; ++i) {
        w[i] = load_be32(block + i * 4U);
    }
    for (std::size_t i = 16; i < 64; ++i) {
        const std::uint32_t s0 =
            std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ (w[i - 15] >> 3U);
        const std::uint32_t s1 =
            std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ (w[i - 2] >> 10U);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    std::uint32_t a = state_[0];
    std::uint32_t b = state_[1];
    std::uint32_t c = state_[2];
    std::uint32_t d = state_[3];
    std::uint32_t e = state_[4];
    std::uint32_t f = state_[5];
    std::uint32_t g = state_[6];
    std::uint32_t h = state_[7];

    for (std::size_t i = 0; i < 64; ++i) {
        const std::uint32_t s1 = std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25);
        const std::uint32_t ch = (e & f) ^ ((~e) & g);
        const std::uint32_t temp1 = h + s1 + ch + kRoundConstants[i] + w[i];
        const std::uint32_t s0 = std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22);
        const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const std::uint32_t temp2 = s0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }

    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
}

void Sha256::update(std::span<const std::byte> data) noexcept {
    if (data.empty()) {
        return;
    }
    const auto* ptr = reinterpret_cast<const std::uint8_t*>(data.data());
    std::size_t remaining = data.size();
    total_bits_ += static_cast<std::uint64_t>(remaining) * 8U;

    if (buffer_len_ > 0) {
        const std::size_t take = std::min(remaining, 64U - buffer_len_);
        std::memcpy(buffer_.data() + buffer_len_, ptr, take);
        buffer_len_ += take;
        ptr += take;
        remaining -= take;
        if (buffer_len_ == 64U) {
            transform(buffer_.data());
            buffer_len_ = 0;
        }
    }

    while (remaining >= 64U) {
        transform(ptr);
        ptr += 64U;
        remaining -= 64U;
    }

    if (remaining > 0) {
        std::memcpy(buffer_.data(), ptr, remaining);
        buffer_len_ = remaining;
    }
}

void Sha256::update(std::string_view text) noexcept {
    update(std::as_bytes(std::span{text.data(), text.size()}));
}

void Sha256::update_length_prefixed(std::string_view text) noexcept {
    std::array<std::uint8_t, 8> len_buf{};
    store_be64(len_buf.data(), static_cast<std::uint64_t>(text.size()));
    update(std::as_bytes(std::span{len_buf}));
    update(text);
}

std::array<std::uint8_t, 32> Sha256::finalize() noexcept {
    buffer_[buffer_len_++] = 0x80U;
    if (buffer_len_ > 56U) {
        std::memset(buffer_.data() + buffer_len_, 0, 64U - buffer_len_);
        transform(buffer_.data());
        buffer_len_ = 0;
    }
    std::memset(buffer_.data() + buffer_len_, 0, 56U - buffer_len_);
    store_be64(buffer_.data() + 56U, total_bits_);
    transform(buffer_.data());

    std::array<std::uint8_t, 32> digest{};
    for (std::size_t i = 0; i < 8; ++i) {
        store_be32(digest.data() + i * 4U, state_[i]);
    }
    return digest;
}

std::string Sha256::finalize_hex() {
    static constexpr char kHex[] = "0123456789abcdef";
    const auto digest = finalize();
    std::string out;
    out.resize_and_overwrite(64U, [&digest](char* buf, std::size_t) noexcept -> std::size_t {
        for (std::size_t i = 0; i < 32U; ++i) {
            buf[i * 2U] = kHex[(digest[i] >> 4U) & 0x0FU];
            buf[i * 2U + 1U] = kHex[digest[i] & 0x0FU];
        }
        return 64U;
    });
    return out;
}

std::string sha256_hex(std::string_view data) {
    Sha256 hasher;
    hasher.update(data);
    return hasher.finalize_hex();
}

} // namespace librss::detail
