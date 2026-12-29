#include <poller/feed_poller.hpp>

#include <article/article_fetcher.hpp>
#include <common/time.hpp>

#include <librss/librss.hpp>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>

namespace rsscat::poller {

namespace {

namespace asio = boost::asio;

std::int64_t failure_backoff_seconds(std::int64_t base_interval, std::int64_t failures,
                                     std::int64_t max_interval) noexcept {
  const int shift = static_cast<int>(std::clamp<std::int64_t>(failures - 1, 0, 4));
  const std::int64_t scaled = base_interval * (1LL << shift);
  return std::min(scaled, std::max(base_interval, std::min<std::int64_t>(max_interval, 86400)));
}

}  // namespace

FeedPoller::FeedPoller(asio::io_context& io, config::SecurityConfig security,
                       std::shared_ptr<db::Database> db,
                       std::shared_ptr<http::HttpClient> http_client,
                       std::shared_ptr<dsl::DslEngine> dsl_engine,
                       std::shared_ptr<webhook::DeliveryWorker> delivery_worker,
                       std::uint32_t max_concurrency)
    : io_(io),
      security_(std::move(security)),
      db_(std::move(db)),
      http_(std::move(http_client)),
      dsl_(std::move(dsl_engine)),
      delivery_worker_(std::move(delivery_worker)),
      sem_(max_concurrency),
      wake_timer_(io) {}

void FeedPoller::start() {
  bool expected = false;
  if (!started_.compare_exchange_strong(expected, true)) return;
  stopping_.store(false);
  auto self = shared_from_this();
  asio::co_spawn(io_, [self]() -> asio::awaitable<void> { co_await self->run_loop(); }, asio::detached);
}

void FeedPoller::stop() {
  stopping_.store(true);
  wake_timer_.cancel();
}

void FeedPoller::notify() {
  wake_timer_.cancel();
}

asio::awaitable<Result<std::vector<DiscoveredFeedInfo>>> FeedPoller::discover(
    std::string_view page_or_feed_url) const {
  auto parsed_url = net::parse_http_url(page_or_feed_url);
  if (!parsed_url) co_return std::unexpected(parsed_url.error());

  http::ClientRequest req;
  req.method = "GET";
  req.url = parsed_url->normalized;
  req.headers = {
      {"Accept", "application/rss+xml, application/atom+xml, application/xml, text/xml, text/html;q=0.9, */*;q=0.1"},
  };
  req.timeout_ms = 15000;
  req.max_response_bytes = 8U * 1024U * 1024U;
  req.max_redirects = 5;
  req.ssrf_check = true;
  req.allow_cidrs = security_.parsed_feed_allow_cidrs;
  req.accept_gzip = true;

  auto resp = co_await http_->send(std::move(req));
  if (!resp) co_return std::unexpected(resp.error());
  if (resp->status < 200 || resp->status >= 300) {
    co_return make_error(ErrorCode::UpstreamError,
                         "URL returned HTTP " + std::to_string(resp->status));
  }

  std::vector<DiscoveredFeedInfo> results;

  // 1. Check if the URL itself is already a valid RSS/Atom feed
  librss::ParseOptions popts;
  popts.base_url = resp->final_url;
  if (auto direct = librss::parse(resp->body, popts)) {
    results.push_back(DiscoveredFeedInfo{
        .url = resp->final_url,
        .title = direct->title ? article::strip_html_to_text(direct->title->value) : "",
        .format = std::string(librss::to_string(direct->format)),
        .mime_type = resp->header("content-type"),
    });
    co_return results;
  }

  // 2. Otherwise discover <link rel="alternate"> feeds from HTML
  auto disc = librss::discover_feeds(resp->body, resp->final_url);
  if (!disc) {
    co_return make_error(ErrorCode::UpstreamError, "feed discovery failed: " + disc.error().message);
  }
  for (const auto& df : *disc) {
    results.push_back(DiscoveredFeedInfo{
        .url = df.url,
        .title = df.title.value_or(""),
        .format = std::string(librss::to_string(df.format_hint)),
        .mime_type = df.mime_type,
    });
  }
  co_return results;
}

asio::awaitable<Result<std::vector<dsl::ArticleInput>>> FeedPoller::fetch_sample_articles(
    std::string_view feed_url, int max_items,
    std::map<std::string, std::string> custom_namespaces) const {
  auto parsed_url = net::parse_http_url(feed_url);
  if (!parsed_url) co_return std::unexpected(parsed_url.error());

  http::ClientRequest req;
  req.method = "GET";
  req.url = parsed_url->normalized;
  req.headers = {
      {"Accept", "application/rss+xml, application/atom+xml, application/xml, text/xml, */*;q=0.1"},
  };
  req.timeout_ms = 15000;
  req.max_response_bytes = 8U * 1024U * 1024U;
  req.max_redirects = 5;
  req.ssrf_check = true;
  req.allow_cidrs = security_.parsed_feed_allow_cidrs;
  req.accept_gzip = true;

  auto resp = co_await http_->send(std::move(req));
  if (!resp) co_return std::unexpected(resp.error());
  if (resp->status < 200 || resp->status >= 300) {
    co_return make_error(ErrorCode::UpstreamError,
                         "feed fetch returned HTTP " + std::to_string(resp->status));
  }

  librss::ParseOptions popts;
  popts.base_url = resp->final_url;
  auto parsed = librss::parse_with_diagnostics(resp->body, popts);
  if (!parsed) {
    co_return make_error(ErrorCode::UpstreamError,
                         "failed to parse feed: " + parsed.error().message);
  }

  const int cap = std::clamp(max_items, 1, 10);
  std::vector<dsl::ArticleInput> out;
  for (std::size_t i = 0; i < parsed->feed.items.size() && static_cast<int>(out.size()) < cap; ++i) {
    out.push_back(dsl::ArticleInput::from_librss(parsed->feed.items[i], parsed->feed, feed_url,
                                                 custom_namespaces));
  }
  co_return out;
}

asio::awaitable<Result<PollSummary>> FeedPoller::poll_feed(db::Feed feed) {
  {
    std::lock_guard lock(inflight_mu_);
    if (inflight_.contains(feed.id)) {
      co_return make_error(ErrorCode::Conflict, "feed poll already in progress");
    }
    inflight_.insert(feed.id);
  }
  struct InflightGuard {
    FeedPoller* self;
    std::int64_t id;
    ~InflightGuard() {
      std::lock_guard lock(self->inflight_mu_);
      self->inflight_.erase(id);
    }
  } guard{this, feed.id};

  co_return co_await poll_feed_impl(feed);
}

asio::awaitable<Result<PollSummary>> FeedPoller::poll_feed_impl(const db::Feed& feed) {
  auto permit = co_await sem_.acquire();

  http::ClientRequest req;
  req.method = "GET";
  req.url = feed.feed_url;
  req.headers = {
      {"Accept", "application/rss+xml, application/atom+xml, application/xml, text/xml, */*;q=0.1"},
  };
  if (!feed.etag.empty()) {
    req.headers.emplace_back("If-None-Match", feed.etag);
  }
  if (!feed.last_modified.empty()) {
    req.headers.emplace_back("If-Modified-Since", feed.last_modified);
  }
  req.timeout_ms = 20000;
  req.max_response_bytes = 12U * 1024U * 1024U;
  req.max_redirects = 5;
  req.ssrf_check = true;
  req.allow_cidrs = security_.parsed_feed_allow_cidrs;
  req.accept_gzip = true;

  auto resp = co_await http_->send(std::move(req));
  permit.release();

  const auto now = time_util::now_epoch_sec();

  auto record_failure = [&](const std::string& msg) -> asio::awaitable<Result<PollSummary>> {
    const std::int64_t fails = feed.consecutive_failures + 1;
    const std::int64_t next_at =
        now + failure_backoff_seconds(feed.interval_seconds, fails, security_.max_poll_interval_seconds);
    (void)co_await db_->exec([id = feed.id, msg, fails, next_at, now](db::Repository& repo) {
      return repo.update_feed_fetch_failure(id, msg, fails, next_at, now);
    });
    PollSummary s;
    s.error = msg;
    co_return s;
  };

  if (!resp) {
    co_return co_await record_failure(resp.error().message);
  }

  if (resp->status == 304) {
    (void)co_await db_->exec([&](db::Repository& repo) {
      return repo.update_feed_fetch_success(feed.id, feed.etag, feed.last_modified, feed.is_seeded,
                                            now + feed.interval_seconds, now);
    });
    PollSummary s;
    s.not_modified = true;
    co_return s;
  }

  if (resp->status < 200 || resp->status >= 300) {
    co_return co_await record_failure("HTTP " + std::to_string(resp->status));
  }

  const std::string new_etag = resp->header("etag");
  const std::string new_last_mod = resp->header("last-modified");

  librss::ParseOptions popts;
  popts.base_url = resp->final_url.empty() ? feed.feed_url : resp->final_url;
  auto parsed = librss::parse_with_diagnostics(resp->body, popts);
  if (!parsed) {
    co_return co_await record_failure("RSS parse error: " + parsed.error().message);
  }

  PollSummary summary;
  summary.items_parsed = static_cast<int>(parsed->feed.items.size());
  const auto custom_ns = dsl::parse_namespaces_map(feed.custom_namespaces_json);

  // Initial seed mode: record all currently present items without notifying webhooks
  if (!feed.is_seeded && feed.skip_initial_items) {
    std::vector<db::SeedArticleInput> seeds;
    seeds.reserve(parsed->feed.items.size());
    for (const auto& item : parsed->feed.items) {
      db::SeedArticleInput s;
      s.identity_key = librss::item_identity_key(item);
      s.content_hash = librss::item_content_hash(item);
      if (auto pl = item.primary_link()) s.article_url = std::string(*pl);
      if (item.title) s.raw_title = article::strip_html_to_text(item.title->value);
      if (item.published) s.published_at = item.published->time_since_epoch().count();
      const auto input =
          dsl::ArticleInput::from_librss(item, parsed->feed, feed.feed_url, custom_ns);
      s.custom_attributes_json = input.custom_attrs_to_json().dump();
      seeds.push_back(std::move(s));
    }
    auto seed_res = co_await db_->exec([&](db::Repository& repo) {
      return repo.seed_articles_batch(feed.id, feed.user_id, seeds, now);
    });
    if (!seed_res) {
      co_return std::unexpected(seed_res.error());
    }
    (void)co_await db_->exec([&](db::Repository& repo) {
      return repo.update_feed_fetch_success(feed.id, new_etag, new_last_mod, true,
                                            now + feed.interval_seconds, now);
    });
    summary.seeded = true;
    co_return summary;
  }

  // Load previously seen identity keys + content hashes
  auto seen_res = co_await db_->exec([fid = feed.id](db::Repository& repo) {
    return repo.get_seen_hashes_for_feed(fid);
  });
  if (!seen_res) co_return std::unexpected(seen_res.error());
  const auto& seen_hashes = *seen_res;

  // Load user's target webhook or admin-configured shared channel (if configured & enabled)
  std::optional<db::Webhook> target_webhook;
  if (feed.webhook_id) {
    auto wh_res = co_await db_->exec([uid = feed.user_id, wid = *feed.webhook_id](db::Repository& repo) {
      return repo.get_accessible_webhook(uid, wid);
    });
    if (wh_res && wh_res->has_value() && (*wh_res)->is_enabled) {
      target_webhook = **wh_res;
    }
  }

  // Select unseen (or updated) items up to max_articles_per_poll
  struct Candidate {
    const librss::Item* item;
    std::string identity_key;
    std::string content_hash;
  };
  std::vector<Candidate> candidates;
  for (const auto& item : parsed->feed.items) {
    const std::string key = librss::item_identity_key(item);
    const std::string hash = librss::item_content_hash(item);
    auto it = seen_hashes.find(key);
    if (it != seen_hashes.end()) {
      if (!feed.notify_on_update || it->second == hash) {
        continue;
      }
    }
    candidates.push_back(Candidate{&item, key, hash});
    if (static_cast<std::int64_t>(candidates.size()) >= security_.max_articles_per_poll) {
      break;
    }
  }

  const dsl::RuleSet rules{feed.filter_expr, feed.title_expr, feed.description_expr};

  for (const auto& cand : candidates) {
    if (stopping_.load()) break;
    ++summary.items_new;

    const auto input =
        dsl::ArticleInput::from_librss(*cand.item, parsed->feed, feed.feed_url, custom_ns);
    dsl::EvalOptions eval_opts;
    eval_opts.user_id = feed.user_id;
    eval_opts.feed_id = feed.id;
    eval_opts.dry_run_llm = false;

    auto eval_res = co_await dsl_->evaluate(rules, input, eval_opts);

    db::SeenArticle seen;
    seen.feed_id = feed.id;
    seen.user_id = feed.user_id;
    seen.identity_key = cand.identity_key;
    seen.content_hash = cand.content_hash;
    seen.article_url = input.link;
    seen.raw_title = input.title;
    if (input.published_at > 0) seen.published_at = input.published_at;
    seen.first_seen_at = now;
    seen.last_seen_at = now;
    seen.custom_attributes_json = input.custom_attrs_to_json().dump();

    std::optional<db::Delivery> opt_delivery;

    if (!eval_res) {
      // If user hit hourly LLM rate limit, stop and leave remaining items unseen for next poll
      if (eval_res.error().code == ErrorCode::RateLimited &&
          eval_res.error().message.find("hourly") != std::string::npos) {
        summary.error = eval_res.error().message;
        break;
      }
      seen.matched = false;
      seen.eval_error = eval_res.error().message;
      ++summary.eval_errors;
    } else if (eval_res->matched) {
      ++summary.items_matched;
      seen.matched = true;
      seen.rendered_title = eval_res->title;
      seen.rendered_description = eval_res->description;

      if (target_webhook) {
        webhook::WebhookPayload wp;
        wp.title = eval_res->title;
        wp.description = eval_res->description;
        wp.link = input.link;
        wp.author = input.author;
        wp.feed_name = !feed.name.empty() ? feed.name : input.feed_title;
        wp.feed_url = feed.feed_url;
        wp.article_id = input.id.empty() ? cand.identity_key : input.id;
        wp.tags = input.tags;
        wp.published_at = input.published_at;
        wp.delivered_at = now;
        wp.custom_attributes = input.custom_attrs_flat_map();

        auto built = webhook::build_delivery_record(*target_webhook, feed.id, wp, now);
        if (built) {
          built->user_id = feed.user_id;
          opt_delivery = std::move(*built);
        } else {
          seen.eval_error = "webhook render failed: " + built.error().message;
          ++summary.eval_errors;
        }
      }
    } else {
      seen.matched = false;
    }

    auto rec = co_await db_->exec([&](db::Repository& repo) {
      return repo.record_article_and_enqueue_delivery(seen, opt_delivery);
    });
    if (rec && rec->second.has_value()) {
      ++summary.deliveries_enqueued;
    }
  }

  if (summary.deliveries_enqueued > 0 && delivery_worker_) {
    delivery_worker_->notify();
  }

  (void)co_await db_->exec([&](db::Repository& repo) {
    return repo.update_feed_fetch_success(feed.id, new_etag, new_last_mod, true,
                                          now + feed.interval_seconds, now);
  });

  co_return summary;
}

asio::awaitable<void> FeedPoller::run_loop() {
  while (!stopping_.load()) {
    const auto now = time_util::now_epoch_sec();

    // Periodic maintenance cleanup (hourly)
    if (now - last_cleanup_at_ >= 3600) {
      last_cleanup_at_ = now;
      (void)co_await db_->exec([now, days = security_.delivery_retention_days](db::Repository& repo) {
        return repo.cleanup_expired(now, days);
      });
    }

    auto due = co_await db_->exec([now](db::Repository& repo) {
      return repo.list_due_feeds(now, 16);
    });

    if (due && !due->empty()) {
      for (auto& feed : *due) {
        {
          std::lock_guard lock(inflight_mu_);
          if (inflight_.contains(feed.id)) continue;
          inflight_.insert(feed.id);
        }
        auto self = shared_from_this();
        const std::int64_t fid = feed.id;
        asio::co_spawn(
            io_,
            [self, f = std::move(feed), fid]() mutable -> asio::awaitable<void> {
              auto r = co_await self->poll_feed_impl(f);
              if (!r) {
                spdlog::warn("Feed {} poll failed internally: {}", fid, r.error().message);
              }
              std::lock_guard lock(self->inflight_mu_);
              self->inflight_.erase(fid);
            },
            asio::detached);
      }
    }

    if (stopping_.load()) break;

    boost::system::error_code ec;
    wake_timer_.expires_after(std::chrono::seconds(2));
    co_await wake_timer_.async_wait(asio::redirect_error(asio::use_awaitable, ec));
  }
}

}  // namespace rsscat::poller
