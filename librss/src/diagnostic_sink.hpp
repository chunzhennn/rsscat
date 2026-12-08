#pragma once

#include <librss/error.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <string>

namespace librss::detail {

class DiagnosticSink {
public:
    DiagnosticSink() noexcept = default;
    explicit DiagnosticSink(std::function_ref<void(const Diagnostic&)> cb,
                            std::size_t max_diagnostics = 256U) noexcept
        : callback_(cb), max_diagnostics_(max_diagnostics) {}

    void emit(DiagnosticSeverity severity,
              std::string message,
              std::optional<SourceLocation> location = std::nullopt) const {
        if (!callback_ || emitted_ >= max_diagnostics_) {
            return;
        }
        ++emitted_;
        (*callback_)(Diagnostic{severity, std::move(message), location});
    }

    void warn(std::string message, std::optional<SourceLocation> location = std::nullopt) const {
        emit(DiagnosticSeverity::Warning, std::move(message), location);
    }

    void info(std::string message, std::optional<SourceLocation> location = std::nullopt) const {
        emit(DiagnosticSeverity::Info, std::move(message), location);
    }

private:
    std::optional<std::function_ref<void(const Diagnostic&)>> callback_;
    std::size_t max_diagnostics_ = 256U;
    mutable std::size_t emitted_ = 0U;
};

} // namespace librss::detail
