#pragma once

#include <librss/error.hpp>
#include <librss/options.hpp>

#include "diagnostic_sink.hpp"

#include <cstddef>
#include <expected>
#include <string>
#include <string_view>

namespace librss::detail::xml {

[[nodiscard]] std::expected<std::string, Error>
decode_entities(std::string_view raw,
                ParseMode mode,
                SourceLocation location,
                std::size_t max_output_bytes,
                const DiagnosticSink& diag);

[[nodiscard]] std::string escape_xml_text(std::string_view text);
[[nodiscard]] std::string escape_xml_attr(std::string_view text);

} // namespace librss::detail::xml
