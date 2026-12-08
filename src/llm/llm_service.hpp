#pragma once

#include <common/error.hpp>
#include <config/config.hpp>
#include <db/database.hpp>

#include <boost/asio/awaitable.hpp>
#include <llm/llm.hpp>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rsscat::llm_svc {

class AsyncSemaphore {
 public:
  explicit AsyncSemaphore(std::uint32_t max_permits);

  struct Guard {
    AsyncSemaphore* sem = nullptr;
    Guard() = default;
    explicit Guard(AsyncSemaphore* s) : sem(s) {}
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;
    Guard(Guard&& o) noexcept : sem(o.sem) { o.sem = nullptr; }
    Guard& operator=(Guard&& o) noexcept {
      if (this != &o) {
        release();
        sem = o.sem;
        o.sem = nullptr;
      }
      return *this;
    }
    ~Guard() { release(); }
    void release() noexcept {
      if (sem) {
        sem->release();
        sem = nullptr;
      }
    }
  };

  [[nodiscard]] boost::asio::awaitable<Guard> acquire();
  void set_limit(std::uint32_t new_limit);

 private:
  void release() noexcept;

  struct Waiter {
    boost::asio::any_io_executor ex;
    std::function<void()> resume;
  };

  std::mutex mu_;
  std::uint32_t max_permits_;
  std::uint32_t in_use_ = 0;
  std::deque<Waiter> waiters_;
};

struct PresetInfo {
  std::string name;
  std::string provider;
  std::string model;
  config::LlmPresetMode mode = config::LlmPresetMode::Text;
  std::string description;
  bool is_default_abstract = false;
};

inline constexpr std::string_view kDbSettingsKey = "llm_config";

/// Serializes an LlmConfig into JSON for SQLite persistence, encrypting provider API keys
/// with AES-256-GCM derived from `encryption_secret`.
[[nodiscard]] Result<std::string> serialize_llm_config_for_db(
    const config::LlmConfig& cfg, std::string_view encryption_secret);

/// Deserializes and validates an LlmConfig previously stored in SQLite, decrypting provider API keys.
[[nodiscard]] Result<config::LlmConfig> deserialize_llm_config_from_db(
    std::string_view json_str, std::string_view encryption_secret);

struct PresetTestResult {
  std::string preset;
  config::LlmPresetMode mode = config::LlmPresetMode::Text;
  std::string raw_output;
  std::optional<bool> bool_result;
  std::int64_t latency_ms = 0;
};

class LlmService {
 public:
  LlmService(config::LlmConfig cfg, std::shared_ptr<db::Database> db,
             std::shared_ptr<llm::http_transport> transport = nullptr,
             std::string config_source = "config");

  /// Atomically swaps the server-configured LLM providers & presets (safe during live traffic).
  Result<void> reload(config::LlmConfig next_cfg, std::string config_source = {});

  /// Parses & validates an admin PUT JSON payload into an LlmConfig, preserving existing provider
  /// API keys when omitted/empty unless `clear_api_key: true` is set.
  [[nodiscard]] Result<config::LlmConfig> parse_admin_update_json(
      const nlohmann::json& body) const;

  [[nodiscard]] boost::asio::awaitable<Result<std::string>> abstract_text(
      std::int64_t user_id, std::optional<std::int64_t> feed_id,
      std::optional<std::string> preset_name, std::span<const std::string> parts,
      bool dry_run = false);

  [[nodiscard]] boost::asio::awaitable<Result<bool>> match_bool(
      std::int64_t user_id, std::optional<std::int64_t> feed_id, std::string_view preset_name,
      std::span<const std::string> parts, bool dry_run = false);

  [[nodiscard]] boost::asio::awaitable<Result<PresetTestResult>> test_preset(
      std::int64_t user_id, std::string_view preset_name, std::string_view sample_text);

  [[nodiscard]] bool has_preset(std::string_view name,
                                std::optional<config::LlmPresetMode> expected_mode = std::nullopt) const;
  [[nodiscard]] std::string default_abstract_preset() const;
  [[nodiscard]] std::int64_t max_calls_per_article() const;
  [[nodiscard]] std::string config_source() const;
  [[nodiscard]] std::vector<PresetInfo> list_presets() const;
  [[nodiscard]] nlohmann::json presets_metadata_json(bool include_provider_details) const;

 private:
  struct Snapshot {
    config::LlmConfig cfg;
    std::map<std::string, llm::endpoint> endpoints;
    std::string source = "config";
  };

  static std::shared_ptr<const Snapshot> build_snapshot(config::LlmConfig cfg, std::string source);
  std::shared_ptr<const Snapshot> current_snapshot() const;

  [[nodiscard]] boost::asio::awaitable<Result<std::string>> invoke_preset(
      std::int64_t user_id, std::optional<std::int64_t> feed_id,
      const config::LlmPresetConfig& preset, const config::LlmProviderConfig& prov,
      const llm::endpoint& ep, const std::string& user_content, std::int64_t hourly_quota,
      bool dry_run);

  std::shared_ptr<db::Database> db_;
  llm::client client_;
  AsyncSemaphore semaphore_;
  mutable std::mutex snap_mu_;
  std::shared_ptr<const Snapshot> snap_;
};

}  // namespace rsscat::llm_svc
