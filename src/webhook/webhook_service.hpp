#pragma once

#include <common/error.hpp>
#include <common/net.hpp>
#include <db/database.hpp>
#include <db/models.hpp>
#include <http/http_client.hpp>
#include <llm/llm_service.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/steady_timer.hpp>
#include <nlohmann/json.hpp>

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace rsscat::webhook {

struct WebhookPayload {
  std::string title;
  std::string description;
  std::string link;
  std::string author;
  std::string feed_name;
  std::string feed_url;
  std::string article_id;
  std::vector<std::string> tags;
  std::int64_t published_at = 0;
  std::int64_t delivered_at = 0;
  std::map<std::string, std::string> custom_attributes;
};

struct RenderedBody {
  std::string body;
  bool is_json = true;
};

struct TestDeliveryResult {
  bool ok = false;
  int http_status = 0;
  std::int64_t latency_ms = 0;
  std::string response_snippet;
  std::string error;
};

[[nodiscard]] std::string default_body_template();
[[nodiscard]] nlohmann::json presets_json();
[[nodiscard]] WebhookPayload sample_payload();

[[nodiscard]] Result<RenderedBody> render_webhook_body(std::string_view tmpl,
                                                       const WebhookPayload& payload);

[[nodiscard]] Result<std::vector<std::pair<std::string, std::string>>> render_webhook_headers(
    std::string_view headers_json, const WebhookPayload& payload, bool body_is_json);

[[nodiscard]] Result<void> validate_webhook(const db::Webhook& wh);

[[nodiscard]] Result<db::Delivery> build_delivery_record(const db::Webhook& wh,
                                                         std::int64_t feed_id,
                                                         const WebhookPayload& payload,
                                                         std::int64_t now);

[[nodiscard]] std::string compute_signature_header(std::string_view secret,
                                                   std::string_view timestamp,
                                                   std::string_view body);

class DeliveryWorker : public std::enable_shared_from_this<DeliveryWorker> {
 public:
  DeliveryWorker(boost::asio::io_context& io, std::shared_ptr<db::Database> db,
                 std::shared_ptr<http::HttpClient> http_client,
                 std::vector<net::CidrBlock> allow_cidrs = {}, std::uint32_t max_concurrency = 8);

  void start();
  void stop();
  void notify();

  [[nodiscard]] boost::asio::awaitable<Result<TestDeliveryResult>> send_test(
      const db::Webhook& wh) const;

  /// Processes one delivery directly (used internally and useful for deterministic tests).
  [[nodiscard]] boost::asio::awaitable<void> process_delivery(db::Delivery delivery);

 private:
  boost::asio::awaitable<void> run_loop();

  boost::asio::io_context& io_;
  std::shared_ptr<db::Database> db_;
  std::shared_ptr<http::HttpClient> http_;
  std::vector<net::CidrBlock> allow_cidrs_;
  llm_svc::AsyncSemaphore sem_;
  boost::asio::steady_timer wake_timer_;
  std::atomic<bool> stopping_{false};
  std::atomic<bool> started_{false};
  std::mutex inflight_mu_;
  std::unordered_set<std::int64_t> inflight_;
};

}  // namespace rsscat::webhook
