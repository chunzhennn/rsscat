#include <llm/llm_service.hpp>

#include <article/article_fetcher.hpp>
#include <common/time.hpp>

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

std::shared_ptr<const LlmService::Snapshot> LlmService::build_snapshot(config::LlmConfig cfg) {
  auto snap = std::make_shared<Snapshot>();
  snap->cfg = std::move(cfg);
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
                       std::shared_ptr<llm::http_transport> transport)
    : db_(std::move(db)),
      client_([&] {
        llm::client_options opts;
        opts.user_agent = "rsscat/0.1";
        opts.transport = std::move(transport);
        return opts;
      }()),
      semaphore_(cfg.max_concurrent_requests),
      snap_(build_snapshot(std::move(cfg))) {}

Result<void> LlmService::reload(config::LlmConfig next_cfg) {
  if (auto v = config::validate_llm_config(next_cfg); !v) {
    return std::unexpected(v.error());
  }
  const auto limit = next_cfg.max_concurrent_requests;
  auto next_snap = build_snapshot(std::move(next_cfg));
  {
    std::lock_guard lock(snap_mu_);
    snap_ = std::move(next_snap);
  }
  semaphore_.set_limit(limit);
  return {};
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
  nlohmann::json presets_arr = nlohmann::json::array();
  for (const auto& [name, p] : s->cfg.presets) {
    nlohmann::json item = {
        {"name", name},
        {"mode", std::string(config::to_string(p.mode))},
        {"description", p.description},
        {"is_default_abstract", name == s->cfg.default_abstract_preset},
        {"max_input_chars", p.max_input_chars},
    };
    if (include_provider_details) {
      item["provider"] = p.provider;
      item["model"] = p.model;
      item["max_tokens"] = p.max_tokens;
      if (p.temperature) item["temperature"] = *p.temperature;
    }
    presets_arr.push_back(std::move(item));
  }

  nlohmann::json root = {
      {"default_abstract_preset", s->cfg.default_abstract_preset},
      {"max_calls_per_article", s->cfg.max_calls_per_article},
      {"max_calls_per_user_per_hour", s->cfg.max_calls_per_user_per_hour},
      {"presets", std::move(presets_arr)},
  };
  if (include_provider_details) {
    nlohmann::json provs = nlohmann::json::array();
    for (const auto& [pname, prov] : s->cfg.providers) {
      provs.push_back({
          {"name", pname},
          {"protocol", std::string(config::to_string(prov.protocol))},
          {"base_url", prov.base_url},
          {"has_api_key", !prov.api_key.empty()},
          {"timeout_ms", prov.timeout_ms},
          {"max_retries", prov.max_retries},
      });
    }
    root["providers"] = std::move(provs);
    root["max_concurrent_requests"] = s->cfg.max_concurrent_requests;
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

}  // namespace rsscat::llm_svc
