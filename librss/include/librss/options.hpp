#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace librss {

enum class ParseMode {
    Lenient,
    Strict,
};

struct ParseLimits {
    std::size_t max_input_bytes = 16U * 1024U * 1024U; // 16 MiB
    std::size_t max_nesting_depth = 64U;
    std::size_t max_items = 10'000U;
    std::size_t max_attributes_per_element = 64U;
    std::size_t max_text_bytes = 4U * 1024U * 1024U; // 4 MiB

    constexpr bool operator==(const ParseLimits&) const = default;
};

struct ParseOptions {
    ParseMode mode = ParseMode::Lenient;
    ParseLimits limits{};
    std::string base_url;
    bool preserve_extensions = true;
    bool resolve_relative_urls = true;

    bool operator==(const ParseOptions&) const = default;
};

struct SerializeOptions {
    bool pretty_print = true;
    std::uint8_t indent_spaces = 2U;
    bool include_xml_declaration = true;
    bool include_extensions = true;

    constexpr bool operator==(const SerializeOptions&) const = default;
};

} // namespace librss
