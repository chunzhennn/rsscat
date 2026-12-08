#pragma once

#include <librss/error.hpp>
#include <librss/feed.hpp>
#include <librss/options.hpp>

#include <cstddef>
#include <expected>
#include <functional>
#include <span>
#include <string_view>
#include <vector>

namespace librss {

struct ParseOutput {
    Feed feed;
    std::vector<Diagnostic> diagnostics;
};

using DiagnosticCallback = std::function_ref<void(const Diagnostic&)>;
using ItemStreamCallback = std::function_ref<bool(Item&&)>;

[[nodiscard]] std::expected<Feed, Error>
parse(std::string_view input, const ParseOptions& options = {});

[[nodiscard]] std::expected<Feed, Error>
parse(std::span<const std::byte> bytes, const ParseOptions& options = {});

[[nodiscard]] std::expected<Feed, Error>
parse(std::string_view input, DiagnosticCallback on_diagnostic, const ParseOptions& options = {});

[[nodiscard]] std::expected<Feed, Error>
parse(std::span<const std::byte> bytes,
      DiagnosticCallback on_diagnostic,
      const ParseOptions& options = {});

std::expected<Feed, Error> parse(std::nullptr_t, const ParseOptions& = {}) =
    delete("pass a valid std::string_view or std::span<const std::byte>");

[[nodiscard]] std::expected<ParseOutput, Error>
parse_with_diagnostics(std::string_view input, const ParseOptions& options = {});

[[nodiscard]] std::expected<ParseOutput, Error>
parse_with_diagnostics(std::span<const std::byte> bytes, const ParseOptions& options = {});

[[nodiscard]] std::expected<FeedMetadata, Error>
parse_stream(std::string_view input,
             ItemStreamCallback on_item,
             const ParseOptions& options = {});

[[nodiscard]] std::expected<FeedMetadata, Error>
parse_stream(std::span<const std::byte> bytes,
             ItemStreamCallback on_item,
             const ParseOptions& options = {});

[[nodiscard]] std::expected<FeedMetadata, Error>
parse_stream(std::string_view input,
             ItemStreamCallback on_item,
             DiagnosticCallback on_diagnostic,
             const ParseOptions& options = {});

[[nodiscard]] std::expected<Timestamp, Error>
parse_timestamp(std::string_view text);

} // namespace librss
