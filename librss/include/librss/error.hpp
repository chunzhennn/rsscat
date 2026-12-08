#pragma once

#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace librss {

enum class ErrorCode {
    EmptyInput,
    InputTooLarge,
    UnsupportedEncoding,
    InvalidEncoding,
    MalformedXml,
    NestingTooDeep,
    LimitExceeded,
    UnsupportedFormat,
    MissingRequiredField,
    InvalidTimestamp,
    InvalidFormatTarget,
};

[[nodiscard]] constexpr std::string_view to_string(ErrorCode code) noexcept {
    switch (code) {
    case ErrorCode::EmptyInput:
        return "EmptyInput";
    case ErrorCode::InputTooLarge:
        return "InputTooLarge";
    case ErrorCode::UnsupportedEncoding:
        return "UnsupportedEncoding";
    case ErrorCode::InvalidEncoding:
        return "InvalidEncoding";
    case ErrorCode::MalformedXml:
        return "MalformedXml";
    case ErrorCode::NestingTooDeep:
        return "NestingTooDeep";
    case ErrorCode::LimitExceeded:
        return "LimitExceeded";
    case ErrorCode::UnsupportedFormat:
        return "UnsupportedFormat";
    case ErrorCode::MissingRequiredField:
        return "MissingRequiredField";
    case ErrorCode::InvalidTimestamp:
        return "InvalidTimestamp";
    case ErrorCode::InvalidFormatTarget:
        return "InvalidFormatTarget";
    }
    return "UnknownError";
}

struct SourceLocation {
    std::size_t line = 1;
    std::size_t column = 1;
    std::size_t offset = 0;

    constexpr bool operator==(const SourceLocation&) const = default;
};

struct Error {
    ErrorCode code = ErrorCode::MalformedXml;
    std::string message{};
    std::optional<SourceLocation> location = std::nullopt;

    bool operator==(const Error&) const = default;
};

enum class DiagnosticSeverity {
    Info,
    Warning,
};

[[nodiscard]] constexpr std::string_view to_string(DiagnosticSeverity severity) noexcept {
    switch (severity) {
    case DiagnosticSeverity::Info:
        return "info";
    case DiagnosticSeverity::Warning:
        return "warning";
    }
    return "unknown";
}

struct Diagnostic {
    DiagnosticSeverity severity = DiagnosticSeverity::Warning;
    std::string message{};
    std::optional<SourceLocation> location = std::nullopt;

    bool operator==(const Diagnostic&) const = default;
};

[[nodiscard]] std::string format_error(const Error& err);
[[nodiscard]] std::string format_diagnostic(const Diagnostic& diag);

} // namespace librss

template <>
struct std::formatter<librss::ErrorCode> : std::formatter<std::string_view> {
    auto format(librss::ErrorCode code, std::format_context& ctx) const {
        return std::formatter<std::string_view>::format(librss::to_string(code), ctx);
    }
};

template <>
struct std::formatter<librss::DiagnosticSeverity> : std::formatter<std::string_view> {
    auto format(librss::DiagnosticSeverity severity, std::format_context& ctx) const {
        return std::formatter<std::string_view>::format(librss::to_string(severity), ctx);
    }
};

template <>
struct std::formatter<librss::SourceLocation> {
    constexpr auto parse(std::format_parse_context& ctx) { return ctx.begin(); }

    auto format(const librss::SourceLocation& loc, std::format_context& ctx) const {
        return std::format_to(ctx.out(), "{}:{}", loc.line, loc.column);
    }
};

template <>
struct std::formatter<librss::Error> {
    constexpr auto parse(std::format_parse_context& ctx) { return ctx.begin(); }

    auto format(const librss::Error& err, std::format_context& ctx) const {
        if (err.location) {
            return std::format_to(ctx.out(), "[{} at {}] {}", err.code, *err.location, err.message);
        }
        return std::format_to(ctx.out(), "[{}] {}", err.code, err.message);
    }
};

template <>
struct std::formatter<librss::Diagnostic> {
    constexpr auto parse(std::format_parse_context& ctx) { return ctx.begin(); }

    auto format(const librss::Diagnostic& diag, std::format_context& ctx) const {
        if (diag.location) {
            return std::format_to(
                ctx.out(), "[{} at {}] {}", diag.severity, *diag.location, diag.message);
        }
        return std::format_to(ctx.out(), "[{}] {}", diag.severity, diag.message);
    }
};
