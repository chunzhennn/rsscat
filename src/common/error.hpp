#pragma once

#include <expected>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <utility>

namespace rsscat {

enum class ErrorCode {
  InvalidArgument,
  NotFound,
  Unauthorized,
  Forbidden,
  Conflict,
  RateLimited,
  ValidationFailed,
  ConfigError,
  DatabaseError,
  NetworkError,
  SsrfBlocked,
  Timeout,
  UpstreamError,
  LlmError,
  DslSyntaxError,
  DslRuntimeError,
  Internal,
};

[[nodiscard]] constexpr std::string_view to_string(ErrorCode code) noexcept {
  switch (code) {
    case ErrorCode::InvalidArgument:
      return "invalid_argument";
    case ErrorCode::NotFound:
      return "not_found";
    case ErrorCode::Unauthorized:
      return "unauthorized";
    case ErrorCode::Forbidden:
      return "forbidden";
    case ErrorCode::Conflict:
      return "conflict";
    case ErrorCode::RateLimited:
      return "rate_limited";
    case ErrorCode::ValidationFailed:
      return "validation_failed";
    case ErrorCode::ConfigError:
      return "config_error";
    case ErrorCode::DatabaseError:
      return "database_error";
    case ErrorCode::NetworkError:
      return "network_error";
    case ErrorCode::SsrfBlocked:
      return "ssrf_blocked";
    case ErrorCode::Timeout:
      return "timeout";
    case ErrorCode::UpstreamError:
      return "upstream_error";
    case ErrorCode::LlmError:
      return "llm_error";
    case ErrorCode::DslSyntaxError:
      return "dsl_syntax_error";
    case ErrorCode::DslRuntimeError:
      return "dsl_runtime_error";
    case ErrorCode::Internal:
      return "internal_error";
  }
  return "internal_error";
}

[[nodiscard]] constexpr int http_status_for(ErrorCode code) noexcept {
  switch (code) {
    case ErrorCode::InvalidArgument:
    case ErrorCode::ValidationFailed:
    case ErrorCode::DslSyntaxError:
    case ErrorCode::SsrfBlocked:
      return 400;
    case ErrorCode::Unauthorized:
      return 401;
    case ErrorCode::Forbidden:
      return 403;
    case ErrorCode::NotFound:
      return 404;
    case ErrorCode::Conflict:
      return 409;
    case ErrorCode::RateLimited:
      return 429;
    case ErrorCode::DslRuntimeError:
      return 422;
    case ErrorCode::Timeout:
      return 504;
    case ErrorCode::NetworkError:
    case ErrorCode::UpstreamError:
    case ErrorCode::LlmError:
      return 502;
    case ErrorCode::ConfigError:
    case ErrorCode::DatabaseError:
    case ErrorCode::Internal:
      return 500;
  }
  return 500;
}

struct Error {
  ErrorCode code = ErrorCode::Internal;
  std::string message;
  nlohmann::json details = nullptr;

  [[nodiscard]] nlohmann::json to_json() const {
    nlohmann::json err = {
        {"code", std::string(to_string(code))},
        {"message", message},
    };
    if (!details.is_null()) {
      err["details"] = details;
    }
    return nlohmann::json{{"error", std::move(err)}};
  }
};

template <class T>
using Result = std::expected<T, Error>;

[[nodiscard]] inline std::unexpected<Error> make_error(ErrorCode code, std::string message,
                                                       nlohmann::json details = nullptr) {
  return std::unexpected(Error{code, std::move(message), std::move(details)});
}

}  // namespace rsscat
