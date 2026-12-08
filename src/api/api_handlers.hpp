#pragma once

#include <auth/oauth_service.hpp>
#include <config/config.hpp>
#include <db/database.hpp>
#include <dsl/evaluator.hpp>
#include <http/http_server.hpp>
#include <llm/llm_service.hpp>
#include <poller/feed_poller.hpp>
#include <webhook/webhook_service.hpp>

#include <functional>
#include <memory>

namespace rsscat::api {

struct AppContext {
  config::AppConfig config;
  std::shared_ptr<db::Database> db;
  std::shared_ptr<auth::OAuthService> oauth;
  std::shared_ptr<llm_svc::LlmService> llm;
  std::shared_ptr<dsl::DslEngine> dsl;
  std::shared_ptr<webhook::DeliveryWorker> delivery_worker;
  std::shared_ptr<poller::FeedPoller> poller;
  /// Optional custom LLM config reloader (defaults to reloading `config.source_path`).
  std::function<Result<config::LlmConfig>()> llm_config_loader;
};

[[nodiscard]] http::Router build_router(std::shared_ptr<AppContext> ctx);

}  // namespace rsscat::api
