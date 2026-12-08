#include <config/config.hpp>

#include <toml++/toml.hpp>

#include <cstdlib>
#include <fstream>
#include <sstream>

namespace rsscat::config {

namespace {

Result<std::string> get_str_expanded(const toml::table& tbl, std::string_view key,
                                     std::string default_val) {
  auto node = tbl[key];
  if (!node) {
    return default_val;
  }
  auto sv = node.value<std::string_view>();
  if (!sv) {
    return make_error(ErrorCode::ConfigError,
                      "expected string for config key '" + std::string(key) + "'");
  }
  return expand_env_vars(*sv);
}

Result<std::vector<std::string>> get_str_array_expanded(const toml::table& tbl,
                                                        std::string_view key,
                                                        std::vector<std::string> default_val) {
  auto node = tbl[key];
  if (!node) {
    return default_val;
  }
  auto* arr = node.as_array();
  if (!arr) {
    return make_error(ErrorCode::ConfigError,
                      "expected array for config key '" + std::string(key) + "'");
  }
  std::vector<std::string> out;
  out.reserve(arr->size());
  for (const auto& elem : *arr) {
    auto sv = elem.value<std::string_view>();
    if (!sv) {
      return make_error(ErrorCode::ConfigError,
                        "expected string element in array '" + std::string(key) + "'");
    }
    auto expanded = expand_env_vars(*sv);
    if (!expanded) {
      return std::unexpected(expanded.error());
    }
    out.push_back(std::move(*expanded));
  }
  return out;
}

template <class IntT>
Result<IntT> get_int(const toml::table& tbl, std::string_view key, IntT default_val) {
  auto node = tbl[key];
  if (!node) {
    return default_val;
  }
  auto v = node.value<std::int64_t>();
  if (!v) {
    return make_error(ErrorCode::ConfigError,
                      "expected integer for config key '" + std::string(key) + "'");
  }
  return static_cast<IntT>(*v);
}

Result<bool> get_bool(const toml::table& tbl, std::string_view key, bool default_val) {
  auto node = tbl[key];
  if (!node) {
    return default_val;
  }
  auto v = node.value<bool>();
  if (!v) {
    return make_error(ErrorCode::ConfigError,
                      "expected boolean for config key '" + std::string(key) + "'");
  }
  return *v;
}

Result<LlmProtocol> parse_protocol(std::string_view s) {
  if (s == "openai_chat") return LlmProtocol::OpenAiChat;
  if (s == "openai_responses") return LlmProtocol::OpenAiResponses;
  if (s == "anthropic") return LlmProtocol::Anthropic;
  if (s == "gemini") return LlmProtocol::Gemini;
  return make_error(ErrorCode::ConfigError, "unknown llm protocol: " + std::string(s));
}

Result<LlmPresetMode> parse_preset_mode(std::string_view s) {
  if (s == "text") return LlmPresetMode::Text;
  if (s == "bool") return LlmPresetMode::Bool;
  return make_error(ErrorCode::ConfigError, "unknown llm preset mode: " + std::string(s));
}

Result<LlmConfig> parse_llm_table(const toml::table& root) {
  LlmConfig llm;
  auto* llm_tbl = root["llm"].as_table();
  if (!llm_tbl) {
    return llm;
  }

  if (auto r = get_str_expanded(*llm_tbl, "default_abstract_preset", llm.default_abstract_preset)) {
    llm.default_abstract_preset = std::move(*r);
  } else {
    return std::unexpected(r.error());
  }
  if (auto r = get_int<std::uint32_t>(*llm_tbl, "max_concurrent_requests", llm.max_concurrent_requests)) {
    llm.max_concurrent_requests = *r;
  } else {
    return std::unexpected(r.error());
  }
  if (auto r = get_int<std::int64_t>(*llm_tbl, "max_calls_per_user_per_hour",
                                     llm.max_calls_per_user_per_hour)) {
    llm.max_calls_per_user_per_hour = *r;
  } else {
    return std::unexpected(r.error());
  }
  if (auto r = get_int<std::int64_t>(*llm_tbl, "max_calls_per_article", llm.max_calls_per_article)) {
    llm.max_calls_per_article = *r;
  } else {
    return std::unexpected(r.error());
  }

  if (auto* providers_tbl = (*llm_tbl)["providers"].as_table()) {
    for (const auto& [k, v] : *providers_tbl) {
      auto* pt = v.as_table();
      if (!pt) {
        return make_error(ErrorCode::ConfigError,
                          "llm.providers." + std::string(k.str()) + " must be a table");
      }
      LlmProviderConfig p;
      p.name = std::string(k.str());
      auto proto_str = get_str_expanded(*pt, "protocol", "openai_chat");
      if (!proto_str) return std::unexpected(proto_str.error());
      auto proto = parse_protocol(*proto_str);
      if (!proto) return std::unexpected(proto.error());
      p.protocol = *proto;

      auto base_url = get_str_expanded(*pt, "base_url", "");
      if (!base_url) return std::unexpected(base_url.error());
      p.base_url = std::move(*base_url);

      auto api_key = get_str_expanded(*pt, "api_key", "");
      if (!api_key) return std::unexpected(api_key.error());
      p.api_key = std::move(*api_key);

      auto timeout_ms = get_int<std::int64_t>(*pt, "timeout_ms", p.timeout_ms);
      if (!timeout_ms) return std::unexpected(timeout_ms.error());
      p.timeout_ms = *timeout_ms;

      auto max_retries = get_int<int>(*pt, "max_retries", p.max_retries);
      if (!max_retries) return std::unexpected(max_retries.error());
      p.max_retries = *max_retries;

      auto prefer_mct =
          get_bool(*pt, "chat_prefer_max_completion_tokens", p.chat_prefer_max_completion_tokens);
      if (!prefer_mct) return std::unexpected(prefer_mct.error());
      p.chat_prefer_max_completion_tokens = *prefer_mct;

      auto or_ext = get_bool(*pt, "openrouter_extensions", p.openrouter_extensions);
      if (!or_ext) return std::unexpected(or_ext.error());
      p.openrouter_extensions = *or_ext;

      if (auto* hdr_tbl = (*pt)["extra_headers"].as_table()) {
        for (const auto& [hk, hv] : *hdr_tbl) {
          auto sv = hv.value<std::string_view>();
          if (!sv) {
            return make_error(ErrorCode::ConfigError,
                              "extra_headers values must be strings in provider " + p.name);
          }
          auto expanded = expand_env_vars(*sv);
          if (!expanded) return std::unexpected(expanded.error());
          p.extra_headers.emplace(std::string(hk.str()), std::move(*expanded));
        }
      }

      llm.providers.emplace(p.name, std::move(p));
    }
  }

  if (auto* presets_tbl = (*llm_tbl)["presets"].as_table()) {
    for (const auto& [k, v] : *presets_tbl) {
      auto* pt = v.as_table();
      if (!pt) {
        return make_error(ErrorCode::ConfigError,
                          "llm.presets." + std::string(k.str()) + " must be a table");
      }
      LlmPresetConfig pr;
      pr.name = std::string(k.str());

      auto provider = get_str_expanded(*pt, "provider", "");
      if (!provider) return std::unexpected(provider.error());
      pr.provider = std::move(*provider);

      auto model = get_str_expanded(*pt, "model", "");
      if (!model) return std::unexpected(model.error());
      pr.model = std::move(*model);

      auto mode_str = get_str_expanded(*pt, "mode", "text");
      if (!mode_str) return std::unexpected(mode_str.error());
      auto mode = parse_preset_mode(*mode_str);
      if (!mode) return std::unexpected(mode.error());
      pr.mode = *mode;

      auto desc = get_str_expanded(*pt, "description", "");
      if (!desc) return std::unexpected(desc.error());
      pr.description = std::move(*desc);

      auto sys = get_str_expanded(*pt, "system_prompt", "");
      if (!sys) return std::unexpected(sys.error());
      pr.system_prompt = std::move(*sys);

      auto user_tmpl = get_str_expanded(*pt, "user_prompt_template", "");
      if (!user_tmpl) return std::unexpected(user_tmpl.error());
      pr.user_prompt_template = std::move(*user_tmpl);

      auto max_tok = get_int<std::int32_t>(*pt, "max_tokens", pr.max_tokens);
      if (!max_tok) return std::unexpected(max_tok.error());
      pr.max_tokens = *max_tok;

      if (auto tnode = (*pt)["temperature"]) {
        if (auto tv = tnode.value<double>()) {
          pr.temperature = *tv;
        } else {
          return make_error(ErrorCode::ConfigError,
                            "temperature must be numeric in preset " + pr.name);
        }
      }

      auto reffort = get_str_expanded(*pt, "reasoning_effort", "");
      if (!reffort) return std::unexpected(reffort.error());
      pr.reasoning_effort = std::move(*reffort);

      auto max_chars = get_int<std::size_t>(*pt, "max_input_chars", pr.max_input_chars);
      if (!max_chars) return std::unexpected(max_chars.error());
      pr.max_input_chars = *max_chars;

      llm.presets.emplace(pr.name, std::move(pr));
    }
  }

  return llm;
}

}  // namespace

std::string_view to_string(LlmProtocol proto) noexcept {
  switch (proto) {
    case LlmProtocol::OpenAiChat:
      return "openai_chat";
    case LlmProtocol::OpenAiResponses:
      return "openai_responses";
    case LlmProtocol::Anthropic:
      return "anthropic";
    case LlmProtocol::Gemini:
      return "gemini";
  }
  return "openai_chat";
}

std::string_view to_string(LlmPresetMode mode) noexcept {
  switch (mode) {
    case LlmPresetMode::Text:
      return "text";
    case LlmPresetMode::Bool:
      return "bool";
  }
  return "text";
}

Result<std::string> expand_env_vars(std::string_view input) {
  std::string out;
  out.reserve(input.size());
  std::size_t i = 0;
  while (i < input.size()) {
    if (input[i] == '$' && i + 1 < input.size() && input[i + 1] == '{') {
      const auto close = input.find('}', i + 2);
      if (close == std::string_view::npos) {
        return make_error(ErrorCode::ConfigError,
                          "unterminated environment variable expansion in config");
      }
      const auto expr = input.substr(i + 2, close - (i + 2));
      const auto def_pos = expr.find(":-");
      const auto var_name = (def_pos == std::string_view::npos) ? expr : expr.substr(0, def_pos);
      if (var_name.empty()) {
        return make_error(ErrorCode::ConfigError, "empty environment variable name in ${}");
      }
      std::string var_key(var_name);
      const char* env_val = std::getenv(var_key.c_str());
      if (env_val != nullptr && env_val[0] != '\0') {
        out.append(env_val);
      } else if (def_pos != std::string_view::npos) {
        out.append(expr.substr(def_pos + 2));
      } else {
        return make_error(ErrorCode::ConfigError,
                          "required environment variable is not set: " + var_key);
      }
      i = close + 1;
    } else {
      out.push_back(input[i]);
      ++i;
    }
  }
  return out;
}

Result<void> validate_llm_config(const LlmConfig& llm) {
  if (llm.max_concurrent_requests == 0) {
    return make_error(ErrorCode::ConfigError, "llm.max_concurrent_requests must be >= 1");
  }
  if (llm.max_calls_per_user_per_hour < 0) {
    return make_error(ErrorCode::ConfigError, "llm.max_calls_per_user_per_hour must be >= 0");
  }
  if (llm.max_calls_per_article <= 0) {
    return make_error(ErrorCode::ConfigError, "llm.max_calls_per_article must be >= 1");
  }
  for (const auto& [name, p] : llm.providers) {
    if (p.base_url.empty()) {
      return make_error(ErrorCode::ConfigError, "llm provider '" + name + "' missing base_url");
    }
    if (auto u = net::parse_http_url(p.base_url); !u) {
      return make_error(ErrorCode::ConfigError,
                        "llm provider '" + name + "' has invalid base_url: " + u.error().message);
    }
    if (p.timeout_ms <= 0) {
      return make_error(ErrorCode::ConfigError, "llm provider '" + name + "' timeout_ms must be > 0");
    }
    if (p.max_retries < 0) {
      return make_error(ErrorCode::ConfigError, "llm provider '" + name + "' max_retries must be >= 0");
    }
  }
  for (const auto& [name, pr] : llm.presets) {
    if (!llm.providers.contains(pr.provider)) {
      return make_error(ErrorCode::ConfigError,
                        "llm preset '" + name + "' references unknown provider '" + pr.provider + "'");
    }
    if (pr.model.empty()) {
      return make_error(ErrorCode::ConfigError, "llm preset '" + name + "' missing model");
    }
    if (pr.max_tokens <= 0) {
      return make_error(ErrorCode::ConfigError, "llm preset '" + name + "' max_tokens must be > 0");
    }
    if (pr.max_input_chars == 0) {
      return make_error(ErrorCode::ConfigError, "llm preset '" + name + "' max_input_chars must be > 0");
    }
    if (!pr.reasoning_effort.empty() && pr.reasoning_effort != "none" &&
        pr.reasoning_effort != "minimal" && pr.reasoning_effort != "low" &&
        pr.reasoning_effort != "medium" && pr.reasoning_effort != "high" &&
        pr.reasoning_effort != "xhigh") {
      return make_error(ErrorCode::ConfigError,
                        "llm preset '" + name + "' has invalid reasoning_effort: " + pr.reasoning_effort);
    }
  }
  if (!llm.presets.empty() && !llm.default_abstract_preset.empty()) {
    auto it = llm.presets.find(llm.default_abstract_preset);
    if (it == llm.presets.end()) {
      return make_error(ErrorCode::ConfigError,
                        "llm.default_abstract_preset '" + llm.default_abstract_preset +
                            "' does not exist in llm.presets");
    }
    if (it->second.mode != LlmPresetMode::Text) {
      return make_error(ErrorCode::ConfigError,
                        "llm.default_abstract_preset '" + llm.default_abstract_preset +
                            "' must have mode = 'text'");
    }
  }
  return {};
}

Result<void> validate_config(AppConfig& cfg) {
  if (cfg.server.bind.empty()) {
    return make_error(ErrorCode::ConfigError, "server.bind must not be empty");
  }
  if (cfg.server.port == 0) {
    return make_error(ErrorCode::ConfigError, "server.port must be > 0");
  }
  if (auto u = net::parse_http_url(cfg.server.public_base_url); !u) {
    return make_error(ErrorCode::ConfigError,
                      "server.public_base_url is invalid: " + u.error().message);
  }
  while (cfg.server.public_base_url.size() > 1 && cfg.server.public_base_url.back() == '/') {
    cfg.server.public_base_url.pop_back();
  }
  if (cfg.server.worker_threads == 0) {
    return make_error(ErrorCode::ConfigError, "server.worker_threads must be >= 1");
  }
  if (cfg.server.database_path.empty()) {
    return make_error(ErrorCode::ConfigError, "server.database_path must not be empty");
  }
  if (cfg.server.session_ttl_hours <= 0) {
    return make_error(ErrorCode::ConfigError, "server.session_ttl_hours must be > 0");
  }

  if (cfg.security.session_secret.size() < 32) {
    return make_error(ErrorCode::ConfigError,
                      "security.session_secret must be at least 32 characters");
  }
  auto webhook_cidrs = net::parse_cidrs(cfg.security.allow_private_webhook_cidrs);
  if (!webhook_cidrs) return std::unexpected(webhook_cidrs.error());
  cfg.security.parsed_webhook_allow_cidrs = std::move(*webhook_cidrs);

  auto feed_cidrs = net::parse_cidrs(cfg.security.allow_private_feed_cidrs);
  if (!feed_cidrs) return std::unexpected(feed_cidrs.error());
  cfg.security.parsed_feed_allow_cidrs = std::move(*feed_cidrs);

  if (cfg.security.min_poll_interval_seconds < 10) {
    return make_error(ErrorCode::ConfigError, "security.min_poll_interval_seconds must be >= 10");
  }
  if (cfg.security.max_poll_interval_seconds < cfg.security.min_poll_interval_seconds) {
    return make_error(ErrorCode::ConfigError,
                      "security.max_poll_interval_seconds must be >= min_poll_interval_seconds");
  }
  if (cfg.security.default_poll_interval_seconds < cfg.security.min_poll_interval_seconds ||
      cfg.security.default_poll_interval_seconds > cfg.security.max_poll_interval_seconds) {
    return make_error(ErrorCode::ConfigError,
                      "security.default_poll_interval_seconds must be within [min, max]");
  }
  if (cfg.security.max_feeds_per_user <= 0 || cfg.security.max_webhooks_per_user <= 0 ||
      cfg.security.max_articles_per_poll <= 0) {
    return make_error(ErrorCode::ConfigError, "security resource limits must be > 0");
  }

  if (cfg.oauth.provider_type != "oidc" && cfg.oauth.provider_type != "oauth2") {
    return make_error(ErrorCode::ConfigError,
                      "oauth.provider_type must be 'oidc' or 'oauth2'");
  }
  if (cfg.oauth.client_id.empty()) {
    return make_error(ErrorCode::ConfigError, "oauth.client_id must not be empty");
  }
  if (cfg.oauth.provider_type == "oidc") {
    if (cfg.oauth.issuer_url.empty()) {
      return make_error(ErrorCode::ConfigError, "oauth.issuer_url is required for oidc");
    }
    if (auto u = net::parse_http_url(cfg.oauth.issuer_url); !u) {
      return make_error(ErrorCode::ConfigError,
                        "oauth.issuer_url is invalid: " + u.error().message);
    }
  } else {
    if (cfg.oauth.authorization_endpoint.empty() || cfg.oauth.token_endpoint.empty() ||
        cfg.oauth.userinfo_endpoint.empty()) {
      return make_error(ErrorCode::ConfigError,
                        "oauth2 requires authorization_endpoint, token_endpoint, and userinfo_endpoint");
    }
  }

  return validate_llm_config(cfg.llm);
}

Result<AppConfig> parse_config_toml(std::string_view toml_content, std::string source_path) {
  toml::table root;
  try {
    root = toml::parse(toml_content);
  } catch (const toml::parse_error& e) {
    return make_error(ErrorCode::ConfigError,
                      std::string("TOML parse error: ") + std::string(e.description()));
  }

  AppConfig cfg;
  cfg.source_path = std::move(source_path);

  if (auto* srv = root["server"].as_table()) {
    auto s = get_str_expanded(*srv, "bind", cfg.server.bind);
    if (!s) return std::unexpected(s.error());
    cfg.server.bind = std::move(*s);

    auto port = get_int<std::uint16_t>(*srv, "port", cfg.server.port);
    if (!port) return std::unexpected(port.error());
    cfg.server.port = *port;

    auto pub = get_str_expanded(*srv, "public_base_url", cfg.server.public_base_url);
    if (!pub) return std::unexpected(pub.error());
    cfg.server.public_base_url = std::move(*pub);

    auto wt = get_int<std::uint32_t>(*srv, "worker_threads", cfg.server.worker_threads);
    if (!wt) return std::unexpected(wt.error());
    cfg.server.worker_threads = *wt;

    auto tph = get_bool(*srv, "trust_proxy_headers", cfg.server.trust_proxy_headers);
    if (!tph) return std::unexpected(tph.error());
    cfg.server.trust_proxy_headers = *tph;

    auto dbp = get_str_expanded(*srv, "database_path", cfg.server.database_path);
    if (!dbp) return std::unexpected(dbp.error());
    cfg.server.database_path = std::move(*dbp);

    auto sdir = get_str_expanded(*srv, "static_dir", cfg.server.static_dir);
    if (!sdir) return std::unexpected(sdir.error());
    cfg.server.static_dir = std::move(*sdir);

    auto ttl = get_int<std::int64_t>(*srv, "session_ttl_hours", cfg.server.session_ttl_hours);
    if (!ttl) return std::unexpected(ttl.error());
    cfg.server.session_ttl_hours = *ttl;

    auto redir =
        get_str_expanded(*srv, "post_login_redirect_url", cfg.server.post_login_redirect_url);
    if (!redir) return std::unexpected(redir.error());
    cfg.server.post_login_redirect_url = std::move(*redir);

    auto cors =
        get_str_array_expanded(*srv, "allowed_cors_origins", cfg.server.allowed_cors_origins);
    if (!cors) return std::unexpected(cors.error());
    cfg.server.allowed_cors_origins = std::move(*cors);

    auto ll = get_str_expanded(*srv, "log_level", cfg.server.log_level);
    if (!ll) return std::unexpected(ll.error());
    cfg.server.log_level = std::move(*ll);
  }

  if (auto* sec = root["security"].as_table()) {
    auto secret = get_str_expanded(*sec, "session_secret", "");
    if (!secret) return std::unexpected(secret.error());
    cfg.security.session_secret = std::move(*secret);

    auto wh_cidrs = get_str_array_expanded(*sec, "allow_private_webhook_cidrs", {});
    if (!wh_cidrs) return std::unexpected(wh_cidrs.error());
    cfg.security.allow_private_webhook_cidrs = std::move(*wh_cidrs);

    auto fd_cidrs = get_str_array_expanded(*sec, "allow_private_feed_cidrs", {});
    if (!fd_cidrs) return std::unexpected(fd_cidrs.error());
    cfg.security.allow_private_feed_cidrs = std::move(*fd_cidrs);

    auto min_p = get_int<std::int64_t>(*sec, "min_poll_interval_seconds",
                                       cfg.security.min_poll_interval_seconds);
    if (!min_p) return std::unexpected(min_p.error());
    cfg.security.min_poll_interval_seconds = *min_p;

    auto max_p = get_int<std::int64_t>(*sec, "max_poll_interval_seconds",
                                       cfg.security.max_poll_interval_seconds);
    if (!max_p) return std::unexpected(max_p.error());
    cfg.security.max_poll_interval_seconds = *max_p;

    auto def_p = get_int<std::int64_t>(*sec, "default_poll_interval_seconds",
                                       cfg.security.default_poll_interval_seconds);
    if (!def_p) return std::unexpected(def_p.error());
    cfg.security.default_poll_interval_seconds = *def_p;

    auto mf = get_int<std::int64_t>(*sec, "max_feeds_per_user", cfg.security.max_feeds_per_user);
    if (!mf) return std::unexpected(mf.error());
    cfg.security.max_feeds_per_user = *mf;

    auto mw =
        get_int<std::int64_t>(*sec, "max_webhooks_per_user", cfg.security.max_webhooks_per_user);
    if (!mw) return std::unexpected(mw.error());
    cfg.security.max_webhooks_per_user = *mw;

    auto ma =
        get_int<std::int64_t>(*sec, "max_articles_per_poll", cfg.security.max_articles_per_poll);
    if (!ma) return std::unexpected(ma.error());
    cfg.security.max_articles_per_poll = *ma;

    auto dr = get_int<std::int64_t>(*sec, "delivery_retention_days",
                                    cfg.security.delivery_retention_days);
    if (!dr) return std::unexpected(dr.error());
    cfg.security.delivery_retention_days = *dr;
  }

  if (auto* oa = root["oauth"].as_table()) {
    auto pt = get_str_expanded(*oa, "provider_type", cfg.oauth.provider_type);
    if (!pt) return std::unexpected(pt.error());
    cfg.oauth.provider_type = std::move(*pt);

    auto iss = get_str_expanded(*oa, "issuer_url", "");
    if (!iss) return std::unexpected(iss.error());
    cfg.oauth.issuer_url = std::move(*iss);

    auto ae = get_str_expanded(*oa, "authorization_endpoint", "");
    if (!ae) return std::unexpected(ae.error());
    cfg.oauth.authorization_endpoint = std::move(*ae);

    auto te = get_str_expanded(*oa, "token_endpoint", "");
    if (!te) return std::unexpected(te.error());
    cfg.oauth.token_endpoint = std::move(*te);

    auto ue = get_str_expanded(*oa, "userinfo_endpoint", "");
    if (!ue) return std::unexpected(ue.error());
    cfg.oauth.userinfo_endpoint = std::move(*ue);

    auto jwks = get_str_expanded(*oa, "jwks_uri", "");
    if (!jwks) return std::unexpected(jwks.error());
    cfg.oauth.jwks_uri = std::move(*jwks);

    auto ese = get_str_expanded(*oa, "end_session_endpoint", "");
    if (!ese) return std::unexpected(ese.error());
    cfg.oauth.end_session_endpoint = std::move(*ese);

    auto cid = get_str_expanded(*oa, "client_id", "");
    if (!cid) return std::unexpected(cid.error());
    cfg.oauth.client_id = std::move(*cid);

    auto csec = get_str_expanded(*oa, "client_secret", "");
    if (!csec) return std::unexpected(csec.error());
    cfg.oauth.client_secret = std::move(*csec);

    auto sc = get_str_array_expanded(*oa, "scopes", cfg.oauth.scopes);
    if (!sc) return std::unexpected(sc.error());
    cfg.oauth.scopes = std::move(*sc);

    auto aem = get_str_array_expanded(*oa, "admin_emails", {});
    if (!aem) return std::unexpected(aem.error());
    cfg.oauth.admin_emails = std::move(*aem);

    auto asub = get_str_array_expanded(*oa, "admin_subjects", {});
    if (!asub) return std::unexpected(asub.error());
    cfg.oauth.admin_subjects = std::move(*asub);

    auto aclaim = get_str_expanded(*oa, "admin_claim", "");
    if (!aclaim) return std::unexpected(aclaim.error());
    cfg.oauth.admin_claim = std::move(*aclaim);

    auto acv = get_str_array_expanded(*oa, "admin_claim_values", {});
    if (!acv) return std::unexpected(acv.error());
    cfg.oauth.admin_claim_values = std::move(*acv);

    auto sf = get_str_expanded(*oa, "subject_field", cfg.oauth.subject_field);
    if (!sf) return std::unexpected(sf.error());
    cfg.oauth.subject_field = std::move(*sf);

    auto ef = get_str_expanded(*oa, "email_field", cfg.oauth.email_field);
    if (!ef) return std::unexpected(ef.error());
    cfg.oauth.email_field = std::move(*ef);

    auto nf = get_str_expanded(*oa, "name_field", cfg.oauth.name_field);
    if (!nf) return std::unexpected(nf.error());
    cfg.oauth.name_field = std::move(*nf);

    auto af = get_str_expanded(*oa, "avatar_field", cfg.oauth.avatar_field);
    if (!af) return std::unexpected(af.error());
    cfg.oauth.avatar_field = std::move(*af);
  }

  auto llm_res = parse_llm_table(root);
  if (!llm_res) return std::unexpected(llm_res.error());
  cfg.llm = std::move(*llm_res);

  if (auto v = validate_config(cfg); !v) {
    return std::unexpected(v.error());
  }
  return cfg;
}

Result<AppConfig> load_config_file(const std::string& path) {
  std::ifstream ifs(path);
  if (!ifs.is_open()) {
    return make_error(ErrorCode::ConfigError, "failed to open config file: " + path);
  }
  std::ostringstream ss;
  ss << ifs.rdbuf();
  return parse_config_toml(ss.str(), path);
}

Result<LlmConfig> load_llm_config_file(const std::string& path) {
  std::ifstream ifs(path);
  if (!ifs.is_open()) {
    return make_error(ErrorCode::ConfigError, "failed to open config file: " + path);
  }
  std::ostringstream ss;
  ss << ifs.rdbuf();
  toml::table root;
  try {
    root = toml::parse(ss.str());
  } catch (const toml::parse_error& e) {
    return make_error(ErrorCode::ConfigError,
                      std::string("TOML parse error: ") + std::string(e.description()));
  }
  auto llm_res = parse_llm_table(root);
  if (!llm_res) return std::unexpected(llm_res.error());
  if (auto v = validate_llm_config(*llm_res); !v) {
    return std::unexpected(v.error());
  }
  return llm_res;
}

}  // namespace rsscat::config
