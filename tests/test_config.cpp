#include <config/config.hpp>

#include <gtest/gtest.h>

#include <cstdlib>

namespace rsscat::config {
namespace {

constexpr const char* kValidToml = R"TOML(
[server]
bind = "127.0.0.1"
port = 9090
public_base_url = "https://rsscat.example.com/"
database_path = ":memory:"

[security]
session_secret = "0123456789abcdef0123456789abcdef"
allow_private_webhook_cidrs = ["10.0.0.0/8"]
min_poll_interval_seconds = 60
default_poll_interval_seconds = 300
max_poll_interval_seconds = 3600

[oauth]
provider_type = "oidc"
issuer_url = "https://idp.example.com"
client_id = "rsscat-client"
client_secret = "super-secret"
admin_emails = ["boss@example.com"]

[llm]
default_abstract_preset = "default"
max_concurrent_requests = 4
max_calls_per_user_per_hour = 50
max_calls_per_article = 2

[llm.providers.or]
protocol = "openai_chat"
base_url = "https://openrouter.ai/api/v1"
api_key = "${RSSCAT_TEST_API_KEY:-fallback-key}"

[llm.presets.default]
provider = "or"
model = "google/gemma-3-12b-it"
mode = "text"
system_prompt = "Summarize."
max_tokens = 200
)TOML";

TEST(ConfigTest, ParsesValidTomlAndEnvDefaults) {
  unsetenv("RSSCAT_TEST_API_KEY");
  auto cfg = parse_config_toml(kValidToml);
  ASSERT_TRUE(cfg.has_value()) << cfg.error().message;
  EXPECT_EQ(cfg->server.port, 9090);
  EXPECT_EQ(cfg->server.public_base_url, "https://rsscat.example.com");
  EXPECT_EQ(cfg->security.parsed_webhook_allow_cidrs.size(), 1U);
  EXPECT_EQ(cfg->llm.providers.at("or").api_key, "fallback-key");
  EXPECT_EQ(cfg->llm.presets.at("default").model, "google/gemma-3-12b-it");

  setenv("RSSCAT_TEST_API_KEY", "real-secret-key", 1);
  auto cfg2 = parse_config_toml(kValidToml);
  unsetenv("RSSCAT_TEST_API_KEY");
  ASSERT_TRUE(cfg2.has_value());
  EXPECT_EQ(cfg2->llm.providers.at("or").api_key, "real-secret-key");
}

TEST(ConfigTest, RejectsMissingEnvVar) {
  unsetenv("RSSCAT_MUST_EXIST");
  auto r = expand_env_vars("prefix-${RSSCAT_MUST_EXIST}-suffix");
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, ErrorCode::ConfigError);
}

TEST(ConfigTest, RejectsShortSecretAndBadPresetReference) {
  std::string bad_secret = kValidToml;
  auto pos = bad_secret.find("0123456789abcdef0123456789abcdef");
  bad_secret.replace(pos, 32, "too-short");
  auto r1 = parse_config_toml(bad_secret);
  ASSERT_FALSE(r1.has_value());

  std::string bad_provider = kValidToml;
  auto pos2 = bad_provider.find("provider = \"or\"");
  bad_provider.replace(pos2, 15, "provider = \"nope\"");
  auto r2 = parse_config_toml(bad_provider);
  ASSERT_FALSE(r2.has_value());
}

}  // namespace
}  // namespace rsscat::config
