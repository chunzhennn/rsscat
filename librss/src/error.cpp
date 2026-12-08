#include <librss/error.hpp>

#include <format>

namespace librss {

std::string format_error(const Error& err) {
    return std::format("{}", err);
}

std::string format_diagnostic(const Diagnostic& diag) {
    return std::format("{}", diag);
}

} // namespace librss
