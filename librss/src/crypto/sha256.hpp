#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace librss::detail {

class Sha256 {
public:
    Sha256() noexcept = default;

    void update(std::span<const std::byte> data) noexcept;
    void update(std::string_view text) noexcept;
    void update_length_prefixed(std::string_view text) noexcept;

    [[nodiscard]] std::array<std::uint8_t, 32> finalize() noexcept;
    [[nodiscard]] std::string finalize_hex();

private:
    void transform(const std::uint8_t block[64]) noexcept;

    std::array<std::uint32_t, 8> state_ = {
        0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
        0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U,
    };
    std::array<std::uint8_t, 64> buffer_{};
    std::size_t buffer_len_ = 0;
    std::uint64_t total_bits_ = 0;
};

[[nodiscard]] std::string sha256_hex(std::string_view data);

} // namespace librss::detail
