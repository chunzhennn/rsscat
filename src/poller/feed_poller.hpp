#pragma once

#include <common/error.hpp>
#include <config/config.hpp>
#include <db/database.hpp>
#include <db/models.hpp>
#include <dsl/evaluator.hpp>
#include <http/http_client.hpp>
#include <webhook/webhook_service.hpp>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/steady_timer.hpp>

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace rsscat::poller {

struct DiscoveredFeedInfo {
  std::string url;
  std::string title;
  std::string format;
  std::string mime_type;
};

struct PollSummary {
  bool not_modified = false;
  bool seeded = false;
  int items_parsed = 0;
  int items_new = 0;
  int items_matched = 0;
  int deliveries_enqueued = 0;
  int eval_errors = 0;
  std::string error;
};

class FeedPoller : public std::enable_shared_from_this<FeedPoller> {
 public:
  FeedPoller(boost::asio::io_context& io, config::SecurityConfig security,
             std::shared_ptr<db::Database> db, std::shared_ptr<http::HttpClient> http_client,
             std::shared_ptr<dsl::DslEngine> dsl_engine,
             std::shared_ptr<webhook::DeliveryWorker> delivery_worker,
             std::uint32_t max_concurrency = 8);

  void start();
  void stop();
  void notify();

  [[nodiscard]] boost::asio::awaitable<Result<std::vector<DiscoveredFeedInfo>>> discover(
      std::string_view page_or_feed_url) const;

  [[nodiscard]] boost::asio::awaitable<Result<std::vector<dsl::ArticleInput>>>
  fetch_sample_articles(std::string_view feed_url, int max_items = 3,
                        std::map<std::string, std::string> custom_namespaces = {}) const;

  [[nodiscard]] boost::asio::awaitable<Result<PollSummary>> poll_feed(db::Feed feed);

 private:
  boost::asio::awaitable<void> run_loop();
  boost::asio::awaitable<Result<PollSummary>> poll_feed_impl(const db::Feed& feed);

  boost::asio::io_context& io_;
  config::SecurityConfig security_;
  std::shared_ptr<db::Database> db_;
  std::shared_ptr<http::HttpClient> http_;
  std::shared_ptr<dsl::DslEngine> dsl_;
  std::shared_ptr<webhook::DeliveryWorker> delivery_worker_;
  llm_svc::AsyncSemaphore sem_;
  boost::asio::steady_timer wake_timer_;
  std::atomic<bool> stopping_{false};
  std::atomic<bool> started_{false};
  std::int64_t last_cleanup_at_ = 0;
  std::mutex inflight_mu_;
  std::unordered_set<std::int64_t> inflight_;
};

}  // namespace rsscat::poller
