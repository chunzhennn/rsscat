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

class LlmService {
 public:
  LlmService(config::LlmConfig cfg, std::shared_ptr<db::Database> db,
             std::shared_ptr<llm::http_transport> transport = nullptr);

  /// Atomically swaps the server-configured LLM providers & presets (safe during live traffic).
  Result<void> reload(config::LlmConfig next_cfg);

  [[nodiscard]] boost::asio::awaitable<Result<std::string>> abstract_text(
      std::int64_t user_id, std::optional<std::int64_t> feed_id,
      std::optional<std::string> preset_name, std::span<const std::string> parts,
      bool dry_run = false);

  [[nodiscard]] boost::asio::awaitable<Result<bool>> match_bool(
      std::int64_t user_id, std::optional<std::int64_t> feed_id, std::string_view preset_name,
      std::span<const std::string> parts, bool dry_run = false);

  [[nodiscard]] bool has_preset(std::string_view name,
                                std::optional<config::LlmPresetMode> expected_mode = std::nullopt) const;
  [[nodiscard]] std::string default_abstract_preset() const;
  [[nodiscard]] std::int64_t max_calls_per_article() const;
  [[nodiscard]] std::vector<PresetInfo> list_presets() const;
  [[nodiscard]] nlohmann::json presets_metadata_json(bool include_provider_details) const;

 private:
  struct Snapshot {
    config::LlmConfig cfg;
    std::map<std::string, llm::endpoint> endpoints;
  };

  static std::shared_ptr<const Snapshot> build_snapshot(config::LlmConfig cfg);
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
