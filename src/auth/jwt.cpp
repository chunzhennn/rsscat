#include <auth/jwt.hpp>

#include <common/crypto.hpp>
#include <common/time.hpp>

#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>

#include <memory>

namespace rsscat::auth {

namespace {

struct EvpPkeyDeleter {
  void operator()(EVP_PKEY* p) const noexcept { EVP_PKEY_free(p); }
};
using UniquePkey = std::unique_ptr<EVP_PKEY, EvpPkeyDeleter>;

struct EvpPkeyCtxDeleter {
  void operator()(EVP_PKEY_CTX* p) const noexcept { EVP_PKEY_CTX_free(p); }
};
using UniquePkeyCtx = std::unique_ptr<EVP_PKEY_CTX, EvpPkeyCtxDeleter>;

struct EvpMdCtxDeleter {
  void operator()(EVP_MD_CTX* p) const noexcept { EVP_MD_CTX_free(p); }
};
using UniqueMdCtx = std::unique_ptr<EVP_MD_CTX, EvpMdCtxDeleter>;

struct BignumDeleter {
  void operator()(BIGNUM* p) const noexcept { BN_free(p); }
};
using UniqueBn = std::unique_ptr<BIGNUM, BignumDeleter>;

struct OsslParamBldDeleter {
  void operator()(OSSL_PARAM_BLD* p) const noexcept { OSSL_PARAM_BLD_free(p); }
};
using UniqueParamBld = std::unique_ptr<OSSL_PARAM_BLD, OsslParamBldDeleter>;

struct OsslParamDeleter {
  void operator()(OSSL_PARAM* p) const noexcept { OSSL_PARAM_free(p); }
};
using UniqueParam = std::unique_ptr<OSSL_PARAM, OsslParamDeleter>;

struct EcdsaSigDeleter {
  void operator()(ECDSA_SIG* p) const noexcept { ECDSA_SIG_free(p); }
};
using UniqueEcdsaSig = std::unique_ptr<ECDSA_SIG, EcdsaSigDeleter>;

const EVP_MD* md_for_alg(std::string_view alg) noexcept {
  if (alg == "RS256" || alg == "ES256") return EVP_sha256();
  if (alg == "RS384" || alg == "ES384") return EVP_sha384();
  if (alg == "RS512" || alg == "ES512") return EVP_sha512();
  return nullptr;
}

Result<UniquePkey> build_rsa_pkey(const nlohmann::json& jwk) {
  if (!jwk.contains("n") || !jwk.contains("e") || !jwk["n"].is_string() || !jwk["e"].is_string()) {
    return make_error(ErrorCode::Unauthorized, "RSA JWK missing n/e");
  }
  auto n_bytes = crypto::base64url_decode(jwk["n"].get<std::string>());
  auto e_bytes = crypto::base64url_decode(jwk["e"].get<std::string>());
  if (!n_bytes || !e_bytes) {
    return make_error(ErrorCode::Unauthorized, "invalid base64url in RSA JWK");
  }

  UniqueBn n(BN_bin2bn(n_bytes->data(), static_cast<int>(n_bytes->size()), nullptr));
  UniqueBn e(BN_bin2bn(e_bytes->data(), static_cast<int>(e_bytes->size()), nullptr));
  if (!n || !e) {
    return make_error(ErrorCode::Internal, "BN_bin2bn failed");
  }

  UniqueParamBld bld(OSSL_PARAM_BLD_new());
  if (!bld) return make_error(ErrorCode::Internal, "OSSL_PARAM_BLD_new failed");
  if (!OSSL_PARAM_BLD_push_BN(bld.get(), OSSL_PKEY_PARAM_RSA_N, n.get()) ||
      !OSSL_PARAM_BLD_push_BN(bld.get(), OSSL_PKEY_PARAM_RSA_E, e.get())) {
    return make_error(ErrorCode::Internal, "OSSL_PARAM_BLD_push_BN failed");
  }
  UniqueParam params(OSSL_PARAM_BLD_to_param(bld.get()));
  if (!params) return make_error(ErrorCode::Internal, "OSSL_PARAM_BLD_to_param failed");

  UniquePkeyCtx ctx(EVP_PKEY_CTX_new_from_name(nullptr, "RSA", nullptr));
  if (!ctx) return make_error(ErrorCode::Internal, "EVP_PKEY_CTX_new_from_name(RSA) failed");
  if (EVP_PKEY_fromdata_init(ctx.get()) <= 0) {
    return make_error(ErrorCode::Internal, "EVP_PKEY_fromdata_init failed");
  }
  EVP_PKEY* raw = nullptr;
  if (EVP_PKEY_fromdata(ctx.get(), &raw, EVP_PKEY_PUBLIC_KEY, params.get()) <= 0 || !raw) {
    return make_error(ErrorCode::Unauthorized, "EVP_PKEY_fromdata(RSA) failed");
  }
  return UniquePkey(raw);
}

Result<UniquePkey> build_ec_pkey(const nlohmann::json& jwk) {
  if (!jwk.contains("crv") || !jwk.contains("x") || !jwk.contains("y")) {
    return make_error(ErrorCode::Unauthorized, "EC JWK missing crv/x/y");
  }
  const std::string crv = jwk["crv"].get<std::string>();
  const char* group_name = nullptr;
  std::size_t coord_len = 0;
  if (crv == "P-256") {
    group_name = "prime256v1";
    coord_len = 32;
  } else if (crv == "P-384") {
    group_name = "secp384r1";
    coord_len = 48;
  } else if (crv == "P-521") {
    group_name = "secp521r1";
    coord_len = 66;
  } else {
    return make_error(ErrorCode::Unauthorized, "unsupported EC curve: " + crv);
  }

  auto x_bytes = crypto::base64url_decode(jwk["x"].get<std::string>());
  auto y_bytes = crypto::base64url_decode(jwk["y"].get<std::string>());
  if (!x_bytes || !y_bytes || x_bytes->size() > coord_len || y_bytes->size() > coord_len) {
    return make_error(ErrorCode::Unauthorized, "invalid EC JWK coordinates");
  }

  // Uncompressed point format: 0x04 || pad(x) || pad(y)
  std::vector<std::uint8_t> pub(1 + 2 * coord_len, 0);
  pub[0] = 0x04;
  std::copy(x_bytes->begin(), x_bytes->end(),
            pub.begin() + static_cast<std::ptrdiff_t>(1 + (coord_len - x_bytes->size())));
  std::copy(y_bytes->begin(), y_bytes->end(),
            pub.begin() + static_cast<std::ptrdiff_t>(1 + coord_len + (coord_len - y_bytes->size())));

  UniqueParamBld bld(OSSL_PARAM_BLD_new());
  if (!bld) return make_error(ErrorCode::Internal, "OSSL_PARAM_BLD_new failed");
  if (!OSSL_PARAM_BLD_push_utf8_string(bld.get(), OSSL_PKEY_PARAM_GROUP_NAME, group_name, 0) ||
      !OSSL_PARAM_BLD_push_octet_string(bld.get(), OSSL_PKEY_PARAM_PUB_KEY, pub.data(),
                                        pub.size())) {
    return make_error(ErrorCode::Internal, "OSSL_PARAM_BLD_push failed for EC");
  }
  UniqueParam params(OSSL_PARAM_BLD_to_param(bld.get()));
  if (!params) return make_error(ErrorCode::Internal, "OSSL_PARAM_BLD_to_param failed");

  UniquePkeyCtx ctx(EVP_PKEY_CTX_new_from_name(nullptr, "EC", nullptr));
  if (!ctx) return make_error(ErrorCode::Internal, "EVP_PKEY_CTX_new_from_name(EC) failed");
  if (EVP_PKEY_fromdata_init(ctx.get()) <= 0) {
    return make_error(ErrorCode::Internal, "EVP_PKEY_fromdata_init(EC) failed");
  }
  EVP_PKEY* raw = nullptr;
  if (EVP_PKEY_fromdata(ctx.get(), &raw, EVP_PKEY_PUBLIC_KEY, params.get()) <= 0 || !raw) {
    return make_error(ErrorCode::Unauthorized, "EVP_PKEY_fromdata(EC) failed");
  }
  return UniquePkey(raw);
}

Result<std::vector<std::uint8_t>> jose_ecdsa_to_der(std::span<const std::uint8_t> raw_sig) {
  if (raw_sig.empty() || raw_sig.size() % 2 != 0) {
    return make_error(ErrorCode::Unauthorized, "invalid ECDSA JWT signature length");
  }
  const std::size_t half = raw_sig.size() / 2;
  BIGNUM* r = BN_bin2bn(raw_sig.data(), static_cast<int>(half), nullptr);
  BIGNUM* s = BN_bin2bn(raw_sig.data() + half, static_cast<int>(half), nullptr);
  if (!r || !s) {
    BN_free(r);
    BN_free(s);
    return make_error(ErrorCode::Internal, "BN_bin2bn failed for ECDSA sig");
  }
  UniqueEcdsaSig sig(ECDSA_SIG_new());
  if (!sig || ECDSA_SIG_set0(sig.get(), r, s) != 1) {
    BN_free(r);
    BN_free(s);
    return make_error(ErrorCode::Internal, "ECDSA_SIG_set0 failed");
  }
  const int der_len = i2d_ECDSA_SIG(sig.get(), nullptr);
  if (der_len <= 0) {
    return make_error(ErrorCode::Internal, "i2d_ECDSA_SIG length failed");
  }
  std::vector<std::uint8_t> der(static_cast<std::size_t>(der_len));
  unsigned char* p = der.data();
  if (i2d_ECDSA_SIG(sig.get(), &p) != der_len) {
    return make_error(ErrorCode::Internal, "i2d_ECDSA_SIG encoding failed");
  }
  return der;
}

bool verify_evp_signature(EVP_PKEY* pkey, const EVP_MD* md, std::string_view signing_input,
                          std::span<const std::uint8_t> sig) {
  UniqueMdCtx ctx(EVP_MD_CTX_new());
  if (!ctx) return false;
  if (EVP_DigestVerifyInit(ctx.get(), nullptr, md, nullptr, pkey) != 1) return false;
  return EVP_DigestVerify(ctx.get(), sig.data(), sig.size(),
                          reinterpret_cast<const unsigned char*>(signing_input.data()),
                          signing_input.size()) == 1;
}

bool audience_matches(const nlohmann::json& aud, std::string_view expected) {
  if (aud.is_string()) {
    return aud.get<std::string>() == expected;
  }
  if (aud.is_array()) {
    for (const auto& elem : aud) {
      if (elem.is_string() && elem.get<std::string>() == expected) {
        return true;
      }
    }
  }
  return false;
}

std::string strip_trailing_slash(std::string_view s) {
  while (s.size() > 1 && s.back() == '/') s.remove_suffix(1);
  return std::string(s);
}

}  // namespace

Result<JwtHeader> peek_jwt_header(std::string_view jwt) {
  const auto dot1 = jwt.find('.');
  if (dot1 == std::string_view::npos) {
    return make_error(ErrorCode::Unauthorized, "malformed JWT");
  }
  auto hdr_str = crypto::base64url_decode_string(jwt.substr(0, dot1));
  if (!hdr_str) return make_error(ErrorCode::Unauthorized, "invalid JWT header base64url");
  try {
    auto j = nlohmann::json::parse(*hdr_str);
    JwtHeader h;
    h.alg = j.value("alg", "");
    h.kid = j.value("kid", "");
    h.typ = j.value("typ", "");
    return h;
  } catch (const nlohmann::json::exception&) {
    return make_error(ErrorCode::Unauthorized, "invalid JWT header JSON");
  }
}

Result<VerifiedJwt> verify_jwt_with_jwks(std::string_view jwt, const nlohmann::json& jwks,
                                         const JwtValidationOptions& opts) {
  const auto dot1 = jwt.find('.');
  if (dot1 == std::string_view::npos) {
    return make_error(ErrorCode::Unauthorized, "malformed JWT");
  }
  const auto dot2 = jwt.find('.', dot1 + 1);
  if (dot2 == std::string_view::npos || jwt.find('.', dot2 + 1) != std::string_view::npos) {
    return make_error(ErrorCode::Unauthorized, "malformed JWT segments");
  }

  auto header = peek_jwt_header(jwt);
  if (!header) return std::unexpected(header.error());

  const EVP_MD* md = md_for_alg(header->alg);
  if (!md) {
    return make_error(ErrorCode::Unauthorized, "unsupported JWT algorithm: " + header->alg);
  }
  const bool is_rsa = header->alg.starts_with("RS");
  const bool is_ec = header->alg.starts_with("ES");

  auto sig_bytes = crypto::base64url_decode(jwt.substr(dot2 + 1));
  if (!sig_bytes) return make_error(ErrorCode::Unauthorized, "invalid JWT signature encoding");

  std::vector<std::uint8_t> verify_sig;
  if (is_ec) {
    auto der = jose_ecdsa_to_der(*sig_bytes);
    if (!der) return std::unexpected(der.error());
    verify_sig = std::move(*der);
  } else {
    verify_sig = std::move(*sig_bytes);
  }

  if (!jwks.is_object() || !jwks.contains("keys") || !jwks["keys"].is_array()) {
    return make_error(ErrorCode::UpstreamError, "invalid JWKS document");
  }

  const std::string_view signing_input = jwt.substr(0, dot2);
  bool verified = false;
  bool found_candidate = false;

  for (const auto& jwk : jwks["keys"]) {
    if (!jwk.is_object()) continue;
    const std::string kty = jwk.value("kty", "");
    if (is_rsa && kty != "RSA") continue;
    if (is_ec && kty != "EC") continue;
    if (!header->kid.empty() && jwk.contains("kid") && jwk["kid"].is_string() &&
        jwk["kid"].get<std::string>() != header->kid) {
      continue;
    }
    if (jwk.contains("use") && jwk["use"].is_string() && jwk["use"].get<std::string>() != "sig") {
      continue;
    }
    found_candidate = true;
    auto pkey = is_rsa ? build_rsa_pkey(jwk) : build_ec_pkey(jwk);
    if (!pkey) continue;
    if (verify_evp_signature(pkey->get(), md, signing_input, verify_sig)) {
      verified = true;
      break;
    }
  }

  if (!found_candidate) {
    return make_error(ErrorCode::Unauthorized, "no matching JWK found for token kid");
  }
  if (!verified) {
    return make_error(ErrorCode::Unauthorized, "JWT signature verification failed");
  }

  auto payload_str = crypto::base64url_decode_string(jwt.substr(dot1 + 1, dot2 - dot1 - 1));
  if (!payload_str) return make_error(ErrorCode::Unauthorized, "invalid JWT payload encoding");

  nlohmann::json claims;
  try {
    claims = nlohmann::json::parse(*payload_str);
    if (!claims.is_object()) {
      return make_error(ErrorCode::Unauthorized, "JWT payload must be JSON object");
    }
  } catch (const nlohmann::json::exception&) {
    return make_error(ErrorCode::Unauthorized, "invalid JWT payload JSON");
  }

  const std::int64_t now = opts.now_epoch > 0 ? opts.now_epoch : time_util::now_epoch_sec();

  if (!opts.expected_issuer.empty()) {
    if (!claims.contains("iss") || !claims["iss"].is_string() ||
        strip_trailing_slash(claims["iss"].get<std::string>()) !=
            strip_trailing_slash(opts.expected_issuer)) {
      return make_error(ErrorCode::Unauthorized, "JWT issuer mismatch");
    }
  }

  if (!opts.expected_audience.empty()) {
    if (!claims.contains("aud") || !audience_matches(claims["aud"], opts.expected_audience)) {
      return make_error(ErrorCode::Unauthorized, "JWT audience mismatch");
    }
  }

  if (!claims.contains("exp") || !claims["exp"].is_number_integer()) {
    return make_error(ErrorCode::Unauthorized, "JWT missing exp claim");
  }
  if (claims["exp"].get<std::int64_t>() + opts.clock_skew_seconds < now) {
    return make_error(ErrorCode::Unauthorized, "JWT has expired");
  }

  if (claims.contains("nbf") && claims["nbf"].is_number_integer()) {
    if (claims["nbf"].get<std::int64_t>() - opts.clock_skew_seconds > now) {
      return make_error(ErrorCode::Unauthorized, "JWT is not valid yet");
    }
  }

  if (!opts.expected_nonce.empty()) {
    if (!claims.contains("nonce") || !claims["nonce"].is_string() ||
        claims["nonce"].get<std::string>() != opts.expected_nonce) {
      return make_error(ErrorCode::Unauthorized, "JWT nonce mismatch");
    }
  }

  return VerifiedJwt{.header = std::move(*header), .claims = std::move(claims)};
}

}  // namespace rsscat::auth
