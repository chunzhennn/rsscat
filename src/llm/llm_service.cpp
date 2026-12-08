#include <llm/llm_service.hpp>

#include <article/article_fetcher.hpp>
#include <common/crypto.hpp>
#include <common/time.hpp>

#include <spdlog/spdlog.h>

#include <boost/asio/async_result.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/this_coro.hpp>
#include <boost/asio/use_awaitable.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>

namespace rsscat::llm_svc {

namespace {

namespace asio = boost::asio;

llm::protocol_kind map_protocol(config::LlmProtocol p) noexcept {
  switch (p) {
    case config::LlmProtocol::OpenAiChat:
      return llm::protocol_kind::openai_chat;
    case config::LlmProtocol::OpenAiResponses:
      return llm::protocol_kind::openai_responses;
    case config::LlmProtocol::Anthropic:
      return llm::protocol_kind::anthropic;
    case config::LlmProtocol::Gemini:
      return llm::protocol_kind::gemini;
  }
  return llm::protocol_kind::openai_chat;
}

std::optional<llm::reasoning_effort> parse_reasoning(std::string_view s) noexcept {
  if (s == "none") return llm::reasoning_effort::none;
  if (s == "minimal") return llm::reasoning_effort::minimal;
  if (s == "low") return llm::reasoning_effort::low;
  if (s == "medium") return llm::reasoning_effort::medium;
  if (s == "high") return llm::reasoning_effort::high;
  if (s == "xhigh") return llm::reasoning_effort::xhigh;
  return std::nullopt;
}

std::string join_parts(std::span<const std::string> parts) {
  std::string out;
  for (const auto& p : parts) {
    if (p.empty()) continue;
    if (!out.empty()) out += "\n\n";
    out += p;
  }
  return out;
}

std::string render_user_prompt(const config::LlmPresetConfig& preset, const std::string& content) {
  if (preset.user_prompt_template.empty()) {
    return content;
  }
  std::string out = preset.user_prompt_template;
  const std::string placeholder = "{{input}}";
  std::size_t pos = 0;
  bool replaced = false;
  while ((pos = out.find(placeholder, pos)) != std::string::npos) {
    out.replace(pos, placeholder.size(), content);
    pos += content.size();
    replaced = true;
  }
  if (!replaced) {
    out += "\n\n" + content;
  }
  return out;
}

std::string trim_copy(std::string_view s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
  return std::string(s);
}

bool parse_llm_bool_output(std::string_view raw) {
  std::string s = trim_copy(raw);
  std::ranges::transform(s, s.begin(),
                         [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (s.starts_with("true") || s.starts_with("yes") || s == "1") return true;
  if (s.starts_with("false") || s.starts_with("no") || s == "0") return false;
  // Also accept JSON {"match": true}
  try {
    auto j = nlohmann::json::parse(s);
    if (j.is_boolean()) return j.get<bool>();
    if (j.is_object()) {
      for (const char* k : {"match", "result", "accept", "yes"}) {
        if (j.contains(k) && j[k].is_boolean()) return j[k].get<bool>();
      }
    }
  } catch (...) {
  }
  return false;
}

}  // namespace

AsyncSemaphore::AsyncSemaphore(std::uint32_t max_permits)
    : max_permits_(std::max<std::uint32_t>(1, max_permits)) {}

asio::awaitable<AsyncSemaphore::Guard> AsyncSemaphore::acquire() {
  {
    std::lock_guard lock(mu_);
    if (in_use_ < max_permits_) {
      ++in_use_;
      co_return Guard(this);
    }
  }

  auto ex = co_await asio::this_coro::executor;
  co_await asio::async_initiate<decltype(asio::use_awaitable), void()>(
      [this, ex](auto handler) mutable {
        auto shared_h = std::make_shared<decltype(handler)>(std::move(handler));
        bool acquired_now = false;
        {
          std::lock_guard lock(mu_);
          if (in_use_ < max_permits_) {
            ++in_use_;
            acquired_now = true;
          } else {
            waiters_.push_back(Waiter{
                .ex = ex,
                .resume = [shared_h]() mutable { std::move (*shared_h)(); },
            });
          }
        }
        if (acquired_now) {
          asio::post(ex, [shared_h]() mutable { std::move (*shared_h)(); });
        }
      },
      asio::use_awaitable);

  co_return Guard(this);
}

void AsyncSemaphore::release() noexcept {
  std::optional<Waiter> next;
  {
    std::lock_guard lock(mu_);
    if (!waiters_.empty() && in_use_ <= max_permits_) {
      next = std::move(waiters_.front());
      waiters_.pop_front();
    } else if (in_use_ > 0) {
      --in_use_;
    }
  }
  if (next) {
    asio::post(next->ex, std::move(next->resume));
  }
}

void AsyncSemaphore::set_limit(std::uint32_t new_limit) {
  std::vector<Waiter> to_wake;
  {
    std::lock_guard lock(mu_);
    max_permits_ = std::max<std::uint32_t>(1, new_limit);
    while (in_use_ < max_permits_ && !waiters_.empty()) {
      ++in_use_;
      to_wake.push_back(std::move(waiters_.front()));
      waiters_.pop_front();
    }
  }
  for (auto& w : to_wake) {
    asio::post(w.ex, std::move(w.resume));
  }
}

namespace {

bool is_valid_identifier(std::string_view s) {
  if (s.empty() || s.size() > 64) return false;
  for (char ch : s) {
    const auto c = static_cast<unsigned char>(ch);
    const bool ok = std::isalnum(c) != 0 || c == '_' || c == '-' || c == '.';
    if (!ok) return false;
  }
  return true;
}

bool contains_crlf(std::string_view s) {
  return s.find('\r') != std::string_view::npos || s.find('\n') != std::string_view::npos;
}

Result<config::LlmProtocol> parse_protocol_str(std::string_view s) {
  if (s == "openai_chat") return config::LlmProtocol::OpenAiChat;
  if (s == "openai_responses") return config::LlmProtocol::OpenAiResponses;
  if (s == "anthropic") return config::LlmProtocol::Anthropic;
  if (s == "gemini") return config::LlmProtocol::Gemini;
  return make_error(ErrorCode::ValidationFailed, "unknown llm protocol: " + std::string(s));
}

Result<config::LlmPresetMode> parse_preset_mode_str(std::string_view s) {
  if (s == "text") return config::LlmPresetMode::Text;
  if (s == "bool") return config::LlmPresetMode::Bool;
  return make_error(ErrorCode::ValidationFailed, "unknown llm preset mode: " + std::string(s));
}

Result<config::LlmConfig> parse_llm_config_json(
    const nlohmann::json& body,
    const std::map<std::string, config::LlmProviderConfig>* existing_providers,
    std::optional<std::string_view> decrypt_secret) {
  if (!body.is_object()) {
    return make_error(ErrorCode::ValidationFailed, "LLM config must be a JSON object");
  }

  config::LlmConfig cfg;
  cfg.default_abstract_preset.clear();

  if (body.contains("default_abstract_preset") && !body["default_abstract_preset"].is_null()) {
    if (!body["default_abstract_preset"].is_string()) {
      return make_error(ErrorCode::ValidationFailed, "default_abstract_preset must be a string");
    }
    cfg.default_abstract_preset = trim_copy(body["default_abstract_preset"].get<std::string>());
  }
  if (body.contains("max_concurrent_requests")) {
    if (!body["max_concurrent_requests"].is_number_integer()) {
      return make_error(ErrorCode::ValidationFailed, "max_concurrent_requests must be an integer");
    }
    const auto v = body["max_concurrent_requests"].get<std::int64_t>();
    if (v < 1 || v > 128) {
      return make_error(ErrorCode::ValidationFailed,
                        "max_concurrent_requests must be between 1 and 128");
    }
    cfg.max_concurrent_requests = static_cast<std::uint32_t>(v);
  }
  if (body.contains("max_calls_per_user_per_hour")) {
    if (!body["max_calls_per_user_per_hour"].is_number_integer()) {
      return make_error(ErrorCode::ValidationFailed,
                        "max_calls_per_user_per_hour must be an integer");
    }
    const auto v = body["max_calls_per_user_per_hour"].get<std::int64_t>();
    if (v < 0 || v > 100000) {
      return make_error(ErrorCode::ValidationFailed,
                        "max_calls_per_user_per_hour must be between 0 and 100000");
    }
    cfg.max_calls_per_user_per_hour = v;
  }
  if (body.contains("max_calls_per_article")) {
    if (!body["max_calls_per_article"].is_number_integer()) {
      return make_error(ErrorCode::ValidationFailed, "max_calls_per_article must be an integer");
    }
    const auto v = body["max_calls_per_article"].get<std::int64_t>();
    if (v < 1 || v > 50) {
      return make_error(ErrorCode::ValidationFailed,
                        "max_calls_per_article must be between 1 and 50");
    }
    cfg.max_calls_per_article = v;
  }

  if (body.contains("providers")) {
    if (!body["providers"].is_array()) {
      return make_error(ErrorCode::ValidationFailed, "providers must be an array");
    }
    for (const auto& item : body["providers"]) {
      if (!item.is_object()) {
        return make_error(ErrorCode::ValidationFailed, "each provider must be an object");
      }
      if (!item.contains("name") || !item["name"].is_string()) {
        return make_error(ErrorCode::ValidationFailed, "provider.name is required");
      }
      config::LlmProviderConfig p;
      p.name = trim_copy(item["name"].get<std::string>());
      if (!is_valid_identifier(p.name)) {
        return make_error(ErrorCode::ValidationFailed,
                          "invalid provider name '" + p.name +
                              "' (use 1-64 chars from A-Z, a-z, 0-9, '_', '-', '.')");
      }
      if (cfg.providers.contains(p.name)) {
        return make_error(ErrorCode::ValidationFailed, "duplicate provider name '" + p.name + "'");
      }

      if (item.contains("protocol") && !item["protocol"].is_null()) {
        if (!item["protocol"].is_string()) {
          return make_error(ErrorCode::ValidationFailed,
                            "provider '" + p.name + "' protocol must be a string");
        }
        auto proto = parse_protocol_str(item["protocol"].get<std::string>());
        if (!proto) return std::unexpected(proto.error());
        p.protocol = *proto;
      }

      if (!item.contains("base_url") || !item["base_url"].is_string()) {
        return make_error(ErrorCode::ValidationFailed,
                          "provider '" + p.name + "' base_url is required");
      }
      p.base_url = trim_copy(item["base_url"].get<std::string>());

      if (decrypt_secret.has_value()) {
        if (item.contains("api_key_enc") && item["api_key_enc"].is_string()) {
          const auto enc = item["api_key_enc"].get<std::string>();
          if (!enc.empty()) {
            auto dec = crypto::decrypt_aes256_gcm(*decrypt_secret, enc);
            if (!dec) {
              spdlog::warn(
                  "Failed to decrypt stored API key for LLM provider '{}': {}; leaving empty",
                  p.name, dec.error().message);
            } else {
              p.api_key = std::move(*dec);
            }
          }
        }
      } else {
        const bool clear_key = item.contains("clear_api_key") && item["clear_api_key"].is_boolean() &&
                               item["clear_api_key"].get<bool>();
        std::string provided_key;
        if (item.contains("api_key") && !item["api_key"].is_null()) {
          if (!item["api_key"].is_string()) {
            return make_error(ErrorCode::ValidationFailed,
                              "provider '" + p.name + "' api_key must be a string");
          }
          provided_key = item["api_key"].get<std::string>();
        }
        if (clear_key) {
          p.api_key.clear();
        } else if (!provided_key.empty()) {
          p.api_key = std::move(provided_key);
        } else if (existing_providers != nullptr) {
          std::string lookup_name = p.name;
          if (item.contains("previous_name") && item["previous_name"].is_string()) {
            const auto prev = trim_copy(item["previous_name"].get<std::string>());
            if (!prev.empty()) lookup_name = prev;
          }
          if (auto it = existing_providers->find(lookup_name); it != existing_providers->end()) {
            p.api_key = it->second.api_key;
          }
        }
      }

      if (item.contains("timeout_ms") && !item["timeout_ms"].is_null()) {
        if (!item["timeout_ms"].is_number_integer()) {
          return make_error(ErrorCode::ValidationFailed,
                            "provider '" + p.name + "' timeout_ms must be an integer");
        }
        p.timeout_ms = item["timeout_ms"].get<std::int64_t>();
        if (p.timeout_ms < 1000 || p.timeout_ms > 600000) {
          return make_error(ErrorCode::ValidationFailed,
                            "provider '" + p.name + "' timeout_ms must be between 1000 and 600000");
        }
      }
      if (item.contains("max_retries") && !item["max_retries"].is_null()) {
        if (!item["max_retries"].is_number_integer()) {
          return make_error(ErrorCode::ValidationFailed,
                            "provider '" + p.name + "' max_retries must be an integer");
        }
        p.max_retries = item["max_retries"].get<int>();
        if (p.max_retries < 0 || p.max_retries > 10) {
          return make_error(ErrorCode::ValidationFailed,
                            "provider '" + p.name + "' max_retries must be between 0 and 10");
        }
      }
      if (item.contains("chat_prefer_max_completion_tokens") &&
          !item["chat_prefer_max_completion_tokens"].is_null()) {
        if (!item["chat_prefer_max_completion_tokens"].is_boolean()) {
          return make_error(
              ErrorCode::ValidationFailed,
              "provider '" + p.name + "' chat_prefer_max_completion_tokens must be a boolean");
        }
        p.chat_prefer_max_completion_tokens =
            item["chat_prefer_max_completion_tokens"].get<bool>();
      }
      if (item.contains("openrouter_extensions") && !item["openrouter_extensions"].is_null()) {
        if (!item["openrouter_extensions"].is_boolean()) {
          return make_error(ErrorCode::ValidationFailed,
                            "provider '" + p.name + "' openrouter_extensions must be a boolean");
        }
        p.openrouter_extensions = item["openrouter_extensions"].get<bool>();
      }
      if (item.contains("extra_headers") && !item["extra_headers"].is_null()) {
        if (!item["extra_headers"].is_object()) {
          return make_error(ErrorCode::ValidationFailed,
                            "provider '" + p.name + "' extra_headers must be an object");
        }
        for (const auto& [hk, hv] : item["extra_headers"].items()) {
          if (!hv.is_string()) {
            return make_error(ErrorCode::ValidationFailed,
                              "provider '" + p.name + "' extra_headers values must be strings");
          }
          const std::string val = hv.get<std::string>();
          if (hk.empty() || contains_crlf(hk) || contains_crlf(val)) {
            return make_error(ErrorCode::ValidationFailed,
                              "provider '" + p.name + "' contains invalid header name or value");
          }
          p.extra_headers.emplace(hk, val);
        }
      }

      cfg.providers.emplace(p.name, std::move(p));
    }
  }

  if (body.contains("presets")) {
    if (!body["presets"].is_array()) {
      return make_error(ErrorCode::ValidationFailed, "presets must be an array");
    }
    for (const auto& item : body["presets"]) {
      if (!item.is_object()) {
        return make_error(ErrorCode::ValidationFailed, "each preset must be an object");
      }
      if (!item.contains("name") || !item["name"].is_string()) {
        return make_error(ErrorCode::ValidationFailed, "preset.name is required");
      }
      config::LlmPresetConfig pr;
      pr.name = trim_copy(item["name"].get<std::string>());
      if (!is_valid_identifier(pr.name)) {
        return make_error(ErrorCode::ValidationFailed,
                          "invalid preset name '" + pr.name +
                              "' (use 1-64 chars from A-Z, a-z, 0-9, '_', '-', '.')");
      }
      if (cfg.presets.contains(pr.name)) {
        return make_error(ErrorCode::ValidationFailed, "duplicate preset name '" + pr.name + "'");
      }

      if (!item.contains("provider") || !item["provider"].is_string()) {
        return make_error(ErrorCode::ValidationFailed,
                          "preset '" + pr.name + "' provider is required");
      }
      pr.provider = trim_copy(item["provider"].get<std::string>());

      if (!item.contains("model") || !item["model"].is_string()) {
        return make_error(ErrorCode::ValidationFailed,
                          "preset '" + pr.name + "' model is required");
      }
      pr.model = trim_copy(item["model"].get<std::string>());

      if (item.contains("mode") && !item["mode"].is_null()) {
        if (!item["mode"].is_string()) {
          return make_error(ErrorCode::ValidationFailed,
                            "preset '" + pr.name + "' mode must be a string");
        }
        auto mode = parse_preset_mode_str(item["mode"].get<std::string>());
        if (!mode) return std::unexpected(mode.error());
        pr.mode = *mode;
      }

      if (item.contains("description") && !item["description"].is_null()) {
        if (!item["description"].is_string()) {
          return make_error(ErrorCode::ValidationFailed,
                            "preset '" + pr.name + "' description must be a string");
        }
        pr.description = item["description"].get<std::string>();
      }
      if (item.contains("system_prompt") && !item["system_prompt"].is_null()) {
        if (!item["system_prompt"].is_string()) {
          return make_error(ErrorCode::ValidationFailed,
                            "preset '" + pr.name + "' system_prompt must be a string");
        }
        pr.system_prompt = item["system_prompt"].get<std::string>();
      }
      if (item.contains("user_prompt_template") && !item["user_prompt_template"].is_null()) {
        if (!item["user_prompt_template"].is_string()) {
          return make_error(ErrorCode::ValidationFailed,
                            "preset '" + pr.name + "' user_prompt_template must be a string");
        }
        pr.user_prompt_template = item["user_prompt_template"].get<std::string>();
      }
      if (item.contains("max_tokens") && !item["max_tokens"].is_null()) {
        if (!item["max_tokens"].is_number_integer()) {
          return make_error(ErrorCode::ValidationFailed,
                            "preset '" + pr.name + "' max_tokens must be an integer");
        }
        pr.max_tokens = item["max_tokens"].get<std::int32_t>();
      }
      if (item.contains("temperature") && !item["temperature"].is_null()) {
        if (!item["temperature"].is_number()) {
          return make_error(ErrorCode::ValidationFailed,
                            "preset '" + pr.name + "' temperature must be a number");
        }
        const double t = item["temperature"].get<double>();
        if (t < 0.0 || t > 2.0) {
          return make_error(ErrorCode::ValidationFailed,
                            "preset '" + pr.name + "' temperature must be between 0 and 2");
        }
        pr.temperature = t;
      }
      if (item.contains("reasoning_effort") && !item["reasoning_effort"].is_null()) {
        if (!item["reasoning_effort"].is_string()) {
          return make_error(ErrorCode::ValidationFailed,
                            "preset '" + pr.name + "' reasoning_effort must be a string");
        }
        pr.reasoning_effort = trim_copy(item["reasoning_effort"].get<std::string>());
      }
      if (item.contains("max_input_chars") && !item["max_input_chars"].is_null()) {
        if (!item["max_input_chars"].is_number_integer()) {
          return make_error(ErrorCode::ValidationFailed,
                            "preset '" + pr.name + "' max_input_chars must be an integer");
        }
        const auto v = item["max_input_chars"].get<std::int64_t>();
        if (v < 64 || v > 500000) {
          return make_error(ErrorCode::ValidationFailed,
                            "preset '" + pr.name + "' max_input_chars must be between 64 and 500000");
        }
        pr.max_input_chars = static_cast<std::size_t>(v);
      }

      cfg.presets.emplace(pr.name, std::move(pr));
    }
  }

  if (cfg.presets.empty()) {
    cfg.default_abstract_preset.clear();
  }

  if (auto v = config::validate_llm_config(cfg); !v) {
    return make_error(ErrorCode::ValidationFailed, v.error().message);
  }
  return cfg;
}

}  // namespace

Result<std::string> serialize_llm_config_for_db(const config::LlmConfig& cfg,
                                                std::string_view encryption_secret) {
  nlohmann::json providers_arr = nlohmann::json::array();
  for (const auto& [name, prov] : cfg.providers) {
    std::string api_key_enc;
    if (!prov.api_key.empty()) {
      auto enc = crypto::encrypt_aes256_gcm(encryption_secret, prov.api_key);
      if (!enc) return std::unexpected(enc.error());
      api_key_enc = std::move(*enc);
    }
    nlohmann::json headers_obj = nlohmann::json::object();
    for (const auto& [hk, hv] : prov.extra_headers) {
      headers_obj[hk] = hv;
    }
    providers_arr.push_back({
        {"name", name},
        {"protocol", std::string(config::to_string(prov.protocol))},
        {"base_url", prov.base_url},
        {"api_key_enc", std::move(api_key_enc)},
        {"extra_headers", std::move(headers_obj)},
        {"timeout_ms", prov.timeout_ms},
        {"max_retries", prov.max_retries},
        {"chat_prefer_max_completion_tokens", prov.chat_prefer_max_completion_tokens},
        {"openrouter_extensions", prov.openrouter_extensions},
    });
  }

  nlohmann::json presets_arr = nlohmann::json::array();
  for (const auto& [name, pr] : cfg.presets) {
    nlohmann::json item = {
        {"name", name},
        {"provider", pr.provider},
        {"model", pr.model},
        {"mode", std::string(config::to_string(pr.mode))},
        {"description", pr.description},
        {"system_prompt", pr.system_prompt},
        {"user_prompt_template", pr.user_prompt_template},
        {"max_tokens", pr.max_tokens},
        {"reasoning_effort", pr.reasoning_effort},
        {"max_input_chars", pr.max_input_chars},
    };
    if (pr.temperature) {
      item["temperature"] = *pr.temperature;
    } else {
      item["temperature"] = nullptr;
    }
    presets_arr.push_back(std::move(item));
  }

  nlohmann::json root = {
      {"version", 1},
      {"default_abstract_preset", cfg.presets.empty() ? std::string{} : cfg.default_abstract_preset},
      {"max_concurrent_requests", cfg.max_concurrent_requests},
      {"max_calls_per_user_per_hour", cfg.max_calls_per_user_per_hour},
      {"max_calls_per_article", cfg.max_calls_per_article},
      {"providers", std::move(providers_arr)},
      {"presets", std::move(presets_arr)},
  };
  return root.dump();
}

Result<config::LlmConfig> deserialize_llm_config_from_db(std::string_view json_str,
                                                         std::string_view encryption_secret) {
  nlohmann::json j;
  try {
    j = nlohmann::json::parse(json_str);
  } catch (const nlohmann::json::exception& e) {
    return make_error(ErrorCode::ConfigError,
                      std::string("failed to parse stored LLM config JSON: ") + e.what());
  }
  return parse_llm_config_json(j, nullptr, encryption_secret);
}

std::shared_ptr<const LlmService::Snapshot> LlmService::build_snapshot(config::LlmConfig cfg,
                                                                       std::string source) {
  auto snap = std::make_shared<Snapshot>();
  snap->cfg = std::move(cfg);
  snap->source = std::move(source);
  for (const auto& [name, prov] : snap->cfg.providers) {
    llm::endpoint ep;
    switch (prov.protocol) {
      case config::LlmProtocol::Anthropic:
        ep = llm::endpoint::anthropic(prov.api_key).with_base_url(prov.base_url);
        break;
      case config::LlmProtocol::Gemini:
        ep = llm::endpoint::gemini(prov.api_key).with_base_url(prov.base_url);
        break;
      case config::LlmProtocol::OpenAiChat:
      case config::LlmProtocol::OpenAiResponses:
        ep = llm::endpoint::openai_compatible(prov.base_url, prov.api_key)
                 .with_protocol(map_protocol(prov.protocol));
        break;
    }
    ep.dialect.chat_prefer_max_completion_tokens = prov.chat_prefer_max_completion_tokens;
    ep.dialect.openrouter_extensions = prov.openrouter_extensions;
    for (const auto& [hk, hv] : prov.extra_headers) {
      ep.default_headers.push_back({hk, hv});
    }
    snap->endpoints.emplace(name, std::move(ep));
  }
  return snap;
}

LlmService::LlmService(config::LlmConfig cfg, std::shared_ptr<db::Database> db,
                       std::shared_ptr<llm::http_transport> transport, std::string config_source)
    : db_(std::move(db)),
      client_([&] {
        llm::client_options opts;
        opts.user_agent = "rsscat/0.1";
        opts.transport = std::move(transport);
        return opts;
      }()),
      semaphore_(cfg.max_concurrent_requests),
      snap_(build_snapshot(std::move(cfg), std::move(config_source))) {}

Result<void> LlmService::reload(config::LlmConfig next_cfg, std::string config_source) {
  if (auto v = config::validate_llm_config(next_cfg); !v) {
    return std::unexpected(v.error());
  }
  const auto limit = next_cfg.max_concurrent_requests;
  std::string effective_source = std::move(config_source);
  {
    std::lock_guard lock(snap_mu_);
    if (effective_source.empty()) {
      effective_source = snap_ ? snap_->source : "config";
    }
    snap_ = build_snapshot(std::move(next_cfg), std::move(effective_source));
  }
  semaphore_.set_limit(limit);
  return {};
}

Result<config::LlmConfig> LlmService::parse_admin_update_json(const nlohmann::json& body) const {
  auto snap = current_snapshot();
  return parse_llm_config_json(body, &snap->cfg.providers, std::nullopt);
}

std::string LlmService::config_source() const {
  return current_snapshot()->source;
}

std::shared_ptr<const LlmService::Snapshot> LlmService::current_snapshot() const {
  std::lock_guard lock(snap_mu_);
  return snap_;
}

bool LlmService::has_preset(std::string_view name,
                            std::optional<config::LlmPresetMode> expected_mode) const {
  auto s = current_snapshot();
  auto it = s->cfg.presets.find(std::string(name));
  if (it == s->cfg.presets.end()) return false;
  if (expected_mode && it->second.mode != *expected_mode) return false;
  return true;
}

std::string LlmService::default_abstract_preset() const {
  return current_snapshot()->cfg.default_abstract_preset;
}

std::int64_t LlmService::max_calls_per_article() const {
  return current_snapshot()->cfg.max_calls_per_article;
}

std::vector<PresetInfo> LlmService::list_presets() const {
  auto s = current_snapshot();
  std::vector<PresetInfo> out;
  out.reserve(s->cfg.presets.size());
  for (const auto& [name, p] : s->cfg.presets) {
    out.push_back(PresetInfo{
        .name = name,
        .provider = p.provider,
        .model = p.model,
        .mode = p.mode,
        .description = p.description,
        .is_default_abstract = (name == s->cfg.default_abstract_preset),
    });
  }
  return out;
}

nlohmann::json LlmService::presets_metadata_json(bool include_provider_details) const {
  auto s = current_snapshot();
  const std::string effective_default =
      s->cfg.presets.contains(s->cfg.default_abstract_preset) ? s->cfg.default_abstract_preset : "";

  nlohmann::json presets_arr = nlohmann::json::array();
  for (const auto& [name, p] : s->cfg.presets) {
    nlohmann::json item = {
        {"name", name},
        {"mode", std::string(config::to_string(p.mode))},
        {"description", p.description},
        {"is_default_abstract", !effective_default.empty() && name == effective_default},
        {"max_input_chars", p.max_input_chars},
    };
    if (include_provider_details) {
      item["provider"] = p.provider;
      item["model"] = p.model;
      item["system_prompt"] = p.system_prompt;
      item["user_prompt_template"] = p.user_prompt_template;
      item["max_tokens"] = p.max_tokens;
      item["reasoning_effort"] = p.reasoning_effort;
      if (p.temperature) {
        item["temperature"] = *p.temperature;
      } else {
        item["temperature"] = nullptr;
      }
    }
    presets_arr.push_back(std::move(item));
  }

  nlohmann::json root = {
      {"default_abstract_preset", effective_default},
      {"max_calls_per_article", s->cfg.max_calls_per_article},
      {"max_calls_per_user_per_hour", s->cfg.max_calls_per_user_per_hour},
      {"presets", std::move(presets_arr)},
  };
  if (include_provider_details) {
    nlohmann::json provs = nlohmann::json::array();
    for (const auto& [pname, prov] : s->cfg.providers) {
      nlohmann::json headers_obj = nlohmann::json::object();
      for (const auto& [hk, hv] : prov.extra_headers) {
        headers_obj[hk] = hv;
      }
      provs.push_back({
          {"name", pname},
          {"protocol", std::string(config::to_string(prov.protocol))},
          {"base_url", prov.base_url},
          {"has_api_key", !prov.api_key.empty()},
          {"timeout_ms", prov.timeout_ms},
          {"max_retries", prov.max_retries},
          {"chat_prefer_max_completion_tokens", prov.chat_prefer_max_completion_tokens},
          {"openrouter_extensions", prov.openrouter_extensions},
          {"extra_headers", std::move(headers_obj)},
      });
    }
    root["providers"] = std::move(provs);
    root["max_concurrent_requests"] = s->cfg.max_concurrent_requests;
    root["source"] = s->source;
  }
  return root;
}

asio::awaitable<Result<std::string>> LlmService::invoke_preset(
    std::int64_t user_id, std::optional<std::int64_t> feed_id,
    const config::LlmPresetConfig& preset, const config::LlmProviderConfig& prov,
    const llm::endpoint& ep, const std::string& user_content, std::int64_t hourly_quota,
    bool dry_run) {
  const std::string truncated = article::truncate_utf8(user_content, preset.max_input_chars);

  if (dry_run) {
    const std::string preview = article::truncate_utf8(truncated, 120);
    if (preset.mode == config::LlmPresetMode::Bool) {
      co_return std::string("true");
    }
    co_return std::string("[dry-run llm:") + preset.name + "] " + preview;
  }

  // Enforce per-user hourly quota when db is present
  const auto now_sec = time_util::now_epoch_sec();
  if (db_ && hourly_quota > 0 && user_id > 0) {
    auto count_res = co_await db_->exec([user_id, since = now_sec - 3600](db::Repository& repo) {
      return repo.count_user_llm_calls_since(user_id, since);
    });
    if (!count_res) co_return std::unexpected(count_res.error());
    if (*count_res >= hourly_quota) {
      co_return make_error(ErrorCode::RateLimited, "user hourly LLM quota exceeded");
    }
  }

  auto permit = co_await semaphore_.acquire();

  auto handle = client_.model(ep, map_protocol(prov.protocol), preset.model)
                    .with_max_tokens(preset.max_tokens);
  if (!preset.system_prompt.empty()) {
    handle = std::move(handle).with_system(preset.system_prompt);
  }
  if (preset.temperature) {
    handle = std::move(handle).with_temperature(*preset.temperature);
  }
  if (auto re = parse_reasoning(preset.reasoning_effort)) {
    llm::reasoning_options ro;
    ro.effort = *re;
    handle = std::move(handle).with_reasoning(std::move(ro));
  }

  llm::timeout_policy tp;
  tp.total = std::chrono::milliseconds(prov.timeout_ms);
  tp.first_byte = std::chrono::milliseconds(prov.timeout_ms);
  handle = std::move(handle).with_timeout(tp);

  llm::retry_policy rp;
  rp.max_retries = prov.max_retries;
  handle = std::move(handle).with_retry(rp);

  llm::generate_request req;
  req.messages = {llm::msg::user(render_user_prompt(preset, truncated))};

  const auto t0 = time_util::now_epoch_ms();
  auto resp = co_await handle.generate(std::move(req));
  const auto elapsed_ms = std::max<std::int64_t>(0, time_util::now_epoch_ms() - t0);
  permit.release();

  db::LlmUsageRecord usage;
  usage.user_id = user_id;
  usage.feed_id = feed_id;
  usage.preset_name = preset.name;
  usage.model = preset.model;
  usage.latency_ms = elapsed_ms;
  usage.created_at = time_util::now_epoch_sec();

  if (!resp) {
    usage.succeeded = false;
    usage.error_message = resp.error().message;
    if (db_ && user_id > 0) {
      (void)co_await db_->exec([usage](db::Repository& repo) {
        return repo.record_llm_usage(usage);
      });
    }
    co_return make_error(ErrorCode::LlmError,
                         "LLM call failed (" + preset.name + "): " + resp.error().message);
  }

  usage.succeeded = true;
  usage.prompt_tokens = resp->usage.input_tokens;
  usage.completion_tokens = resp->usage.output_tokens;
  if (db_ && user_id > 0) {
    (void)co_await db_->exec([usage](db::Repository& repo) {
      return repo.record_llm_usage(usage);
    });
  }

  co_return trim_copy(resp->text());
}

asio::awaitable<Result<std::string>> LlmService::abstract_text(
    std::int64_t user_id, std::optional<std::int64_t> feed_id,
    std::optional<std::string> preset_name, std::span<const std::string> parts, bool dry_run) {
  auto snap = current_snapshot();
  const std::string target_preset =
      preset_name.has_value() && !preset_name->empty() ? *preset_name
                                                       : snap->cfg.default_abstract_preset;
  auto pit = snap->cfg.presets.find(target_preset);
  if (pit == snap->cfg.presets.end()) {
    co_return make_error(ErrorCode::DslRuntimeError,
                         "unknown LLM preset '" + target_preset + "'");
  }
  if (pit->second.mode != config::LlmPresetMode::Text) {
    co_return make_error(ErrorCode::DslRuntimeError,
                         "LLM preset '" + target_preset + "' is not a text preset");
  }
  auto prov_it = snap->cfg.providers.find(pit->second.provider);
  auto ep_it = snap->endpoints.find(pit->second.provider);
  if (prov_it == snap->cfg.providers.end() || ep_it == snap->endpoints.end()) {
    co_return make_error(ErrorCode::ConfigError, "LLM provider missing for preset " + target_preset);
  }

  const std::string joined = join_parts(parts);
  if (joined.empty()) {
    co_return std::string{};
  }

  co_return co_await invoke_preset(user_id, feed_id, pit->second, prov_it->second, ep_it->second,
                                   joined, snap->cfg.max_calls_per_user_per_hour, dry_run);
}

asio::awaitable<Result<bool>> LlmService::match_bool(std::int64_t user_id,
                                                     std::optional<std::int64_t> feed_id,
                                                     std::string_view preset_name,
                                                     std::span<const std::string> parts,
                                                     bool dry_run) {
  auto snap = current_snapshot();
  auto pit = snap->cfg.presets.find(std::string(preset_name));
  if (pit == snap->cfg.presets.end()) {
    co_return make_error(ErrorCode::DslRuntimeError,
                         "unknown LLM preset '" + std::string(preset_name) + "'");
  }
  if (pit->second.mode != config::LlmPresetMode::Bool) {
    co_return make_error(ErrorCode::DslRuntimeError,
                         "LLM preset '" + std::string(preset_name) + "' is not a bool preset");
  }
  auto prov_it = snap->cfg.providers.find(pit->second.provider);
  auto ep_it = snap->endpoints.find(pit->second.provider);
  if (prov_it == snap->cfg.providers.end() || ep_it == snap->endpoints.end()) {
    co_return make_error(ErrorCode::ConfigError,
                         "LLM provider missing for preset " + std::string(preset_name));
  }

  const std::string joined = join_parts(parts);
  auto raw = co_await invoke_preset(user_id, feed_id, pit->second, prov_it->second, ep_it->second,
                                    joined, snap->cfg.max_calls_per_user_per_hour, dry_run);
  if (!raw) co_return std::unexpected(raw.error());
  co_return parse_llm_bool_output(*raw);
}

asio::awaitable<Result<PresetTestResult>> LlmService::test_preset(std::int64_t user_id,
                                                                  std::string_view preset_name,
                                                                  std::string_view sample_text) {
  auto snap = current_snapshot();
  auto pit = snap->cfg.presets.find(std::string(preset_name));
  if (pit == snap->cfg.presets.end()) {
    co_return make_error(ErrorCode::NotFound,
                         "unknown LLM preset '" + std::string(preset_name) + "'");
  }
  auto prov_it = snap->cfg.providers.find(pit->second.provider);
  auto ep_it = snap->endpoints.find(pit->second.provider);
  if (prov_it == snap->cfg.providers.end() || ep_it == snap->endpoints.end()) {
    co_return make_error(ErrorCode::ConfigError,
                         "LLM provider missing for preset " + std::string(preset_name));
  }

  std::string content = trim_copy(sample_text);
  if (content.empty()) {
    content =
        "Rust 1.90 发布了全新的编译优化与异步工具链改进，显著缩短大型项目增量构建耗时。";
  }

  const auto started = std::chrono::steady_clock::now();
  auto raw = co_await invoke_preset(user_id, std::nullopt, pit->second, prov_it->second,
                                    ep_it->second, content,
                                    snap->cfg.max_calls_per_user_per_hour, false);
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - started)
                           .count();
  if (!raw) co_return std::unexpected(raw.error());

  PresetTestResult out;
  out.preset = pit->first;
  out.mode = pit->second.mode;
  out.raw_output = std::move(*raw);
  if (pit->second.mode == config::LlmPresetMode::Bool) {
    out.bool_result = parse_llm_bool_output(out.raw_output);
  }
  out.latency_ms = elapsed;
  co_return out;
}

}  // namespace rsscat::llm_svc
