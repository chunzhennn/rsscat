#pragma once

#include <librss/error.hpp>
#include <librss/options.hpp>

#include "diagnostic_sink.hpp"

#include <cstddef>
#include <expected>
#include <span>
#include <string>

namespace librss::detail::xml {

[[nodiscard]] std::expected<std::string, Error>
decode_to_utf8(std::span<const std::byte> raw_bytes,
               const ParseOptions& options,
               const DiagnosticSink& diag);

} // namespace librss::detail::xml
