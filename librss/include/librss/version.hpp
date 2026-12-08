#pragma once

#include <cstdint>
#include <string_view>

#define LIBRSS_VERSION_MAJOR 0
#define LIBRSS_VERSION_MINOR 1
#define LIBRSS_VERSION_PATCH 0

namespace librss {

struct Version {
    std::uint32_t major = LIBRSS_VERSION_MAJOR;
    std::uint32_t minor = LIBRSS_VERSION_MINOR;
    std::uint32_t patch = LIBRSS_VERSION_PATCH;

    constexpr bool operator==(const Version&) const = default;
    constexpr auto operator<=>(const Version&) const = default;
};

[[nodiscard]] constexpr Version version() noexcept {
    return Version{};
}

[[nodiscard]] constexpr std::string_view version_string() noexcept {
    return "0.1.0";
}

} // namespace librss
