#pragma once

#include <common/error.hpp>

#include <cstdint>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>

namespace rsscat::auth {

struct JwtHeader {
  std::string alg;
  std::string kid;
  std::string typ;
};

struct VerifiedJwt {
  JwtHeader header;
  nlohmann::json claims;
};

struct JwtValidationOptions {
  std::string expected_issuer;
  std::string expected_audience;
  std::string expected_nonce;
  std::int64_t now_epoch = 0;
  std::int64_t clock_skew_seconds = 60;
};

[[nodiscard]] Result<JwtHeader> peek_jwt_header(std::string_view jwt);

[[nodiscard]] Result<VerifiedJwt> verify_jwt_with_jwks(std::string_view jwt,
                                                       const nlohmann::json& jwks,
                                                       const JwtValidationOptions& opts);

}  // namespace rsscat::auth
