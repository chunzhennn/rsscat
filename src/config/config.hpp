#pragma once

#include <common/error.hpp>
#include <common/net.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rsscat::config {

struct ServerConfig {
  std::string bind = "127.0.0.1";
  std::uint16_t port = 8080;
  std::string public_base_url = "http://127.0.0.1:8080";
  std::uint32_t worker_threads = 4;
  bool trust_proxy_headers = false;
  std::string database_path = "./data/rsscat.db";
  std::string static_dir;
  std::int64_t session_ttl_hours = 168;
  std::string post_login_redirect_url = "/";
  std::vector<std::string> allowed_cors_origins;
  std::string log_level = "info";
};

struct SecurityConfig {
  std::string session_secret;
  std::vector<std::string> allow_private_webhook_cidrs;
  std::vector<std::string> allow_private_feed_cidrs;
  std::vector<net::CidrBlock> parsed_webhook_allow_cidrs;
  std::vector<net::CidrBlock> parsed_feed_allow_cidrs;
  std::int64_t min_poll_interval_seconds = 300;
  std::int64_t max_poll_interval_seconds = 604800;
  std::int64_t default_poll_interval_seconds = 1800;
  std::int64_t max_feeds_per_user = 200;
  std::int64_t max_webhooks_per_user = 50;
  std::int64_t max_articles_per_poll = 25;
  std::int64_t delivery_retention_days = 30;
};

struct OAuthConfig {
  std::string provider_type = "oidc";  // "oidc" or "oauth2"
  std::string issuer_url;
  std::string authorization_endpoint;
  std::string token_endpoint;
  std::string userinfo_endpoint;
  std::string jwks_uri;
  std::string end_session_endpoint;
  std::string client_id;
  std::string client_secret;
  std::vector<std::string> scopes = {"openid", "profile", "email"};

  std::vector<std::string> admin_emails;
  std::vector<std::string> admin_subjects;
  std::string admin_claim;
  std::vector<std::string> admin_claim_values;

  // Generic OAuth2 userinfo field mapping
  std::string subject_field = "sub";
  std::string email_field = "email";
  std::string name_field = "name";
  std::string avatar_field = "picture";
};

enum class LlmProtocol {
  OpenAiChat,
  OpenAiResponses,
  Anthropic,
  Gemini,
};

enum class LlmPresetMode {
  Text,
  Bool,
};

struct LlmProviderConfig {
  std::string name;
  LlmProtocol protocol = LlmProtocol::OpenAiChat;
  std::string base_url;
  std::string api_key;
  std::map<std::string, std::string> extra_headers;
  std::int64_t timeout_ms = 60000;
  int max_retries = 2;
  bool chat_prefer_max_completion_tokens = true;
  bool openrouter_extensions = false;
};

struct LlmPresetConfig {
  std::string name;
  std::string provider;
  std::string model;
  LlmPresetMode mode = LlmPresetMode::Text;
  std::string description;
  std::string system_prompt;
  std::string user_prompt_template;  // Optional; defaults to raw input text
  std::int32_t max_tokens = 300;
  std::optional<double> temperature;
  std::string reasoning_effort;  // "", "none", "minimal", "low", "medium", "high"
  std::size_t max_input_chars = 16000;
};

struct LlmConfig {
  std::string default_abstract_preset = "default";
  std::uint32_t max_concurrent_requests = 8;
  std::int64_t max_calls_per_user_per_hour = 120;
  std::int64_t max_calls_per_article = 3;
  std::map<std::string, LlmProviderConfig> providers;
  std::map<std::string, LlmPresetConfig> presets;
};

struct AppConfig {
  ServerConfig server;
  SecurityConfig security;
  OAuthConfig oauth;
  LlmConfig llm;
  std::string source_path;
};

[[nodiscard]] Result<std::string> expand_env_vars(std::string_view input);
[[nodiscard]] Result<AppConfig> parse_config_toml(std::string_view toml_content,
                                                  std::string source_path = {});
[[nodiscard]] Result<AppConfig> load_config_file(const std::string& path);
[[nodiscard]] Result<LlmConfig> load_llm_config_file(const std::string& path);
[[nodiscard]] Result<void> validate_config(AppConfig& cfg);
[[nodiscard]] Result<void> validate_llm_config(const LlmConfig& llm);

[[nodiscard]] std::string_view to_string(LlmProtocol proto) noexcept;
[[nodiscard]] std::string_view to_string(LlmPresetMode mode) noexcept;

}  // namespace rsscat::config
