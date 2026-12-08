#include <api/api_handlers.hpp>
#include <article/article_fetcher.hpp>
#include <auth/oauth_service.hpp>
#include <config/config.hpp>
#include <db/database.hpp>
#include <dsl/evaluator.hpp>
#include <http/http_client.hpp>
#include <http/http_server.hpp>
#include <llm/llm_service.hpp>
#include <poller/feed_poller.hpp>
#include <webhook/webhook_service.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/asio/signal_set.hpp>
#include <spdlog/spdlog.h>

#include <csignal>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

void print_usage(const char* prog) {
  std::cout << "Usage: " << prog << " [--config <path>] [--check-config] [--help]\n"
            << "  --config <path>   Path to TOML configuration file (or RSSCAT_CONFIG env var, default: config.toml)\n"
            << "  --check-config    Validate configuration and exit\n"
            << "  --help            Show this message\n";
}

spdlog::level::level_enum parse_log_level(std::string_view lvl) {
  if (lvl == "trace") return spdlog::level::trace;
  if (lvl == "debug") return spdlog::level::debug;
  if (lvl == "warn" || lvl == "warning") return spdlog::level::warn;
  if (lvl == "error") return spdlog::level::err;
  if (lvl == "critical") return spdlog::level::critical;
  return spdlog::level::info;
}

}  // namespace

int main(int argc, char** argv) {
  std::string config_path = "config.toml";
  if (const char* env_cfg = std::getenv("RSSCAT_CONFIG"); env_cfg && *env_cfg != '\0') {
    config_path = env_cfg;
  }
  bool check_only = false;

  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      print_usage(argv[0]);
      return 0;
    }
    if (arg == "--check-config") {
      check_only = true;
    } else if (arg == "--config" || arg == "-c") {
      if (i + 1 >= argc) {
        std::cerr << "Missing path after " << arg << "\n";
        return 2;
      }
      config_path = argv[++i];
    } else if (!arg.starts_with('-')) {
      config_path = std::string(arg);
    } else {
      std::cerr << "Unknown option: " << arg << "\n";
      print_usage(argv[0]);
      return 2;
    }
  }

  auto cfg_res = rsscat::config::load_config_file(config_path);
  if (!cfg_res) {
    spdlog::error("Failed to load config '{}': {}", config_path, cfg_res.error().message);
    return 1;
  }
  auto cfg = std::move(*cfg_res);
  spdlog::set_level(parse_log_level(cfg.server.log_level));

  if (check_only) {
    spdlog::info("Configuration '{}' is valid (providers={}, presets={}, bind={}:{})",
                 config_path, cfg.llm.providers.size(), cfg.llm.presets.size(),
                 cfg.server.bind, cfg.server.port);
    return 0;
  }

  auto db_res = rsscat::db::Database::open(cfg.server.database_path);
  if (!db_res) {
    spdlog::error("Failed to open SQLite database '{}': {}", cfg.server.database_path,
                  db_res.error().message);
    return 1;
  }
  auto database = *db_res;

  boost::asio::io_context io(static_cast<int>(cfg.server.worker_threads));

  rsscat::config::LlmConfig initial_llm = cfg.llm;
  std::string initial_llm_source =
      (!cfg.llm.providers.empty() || !cfg.llm.presets.empty()) ? "config" : "default";
  if (initial_llm.presets.empty()) {
    initial_llm.default_abstract_preset.clear();
  }
  {
    auto stored_llm = database->sync([](rsscat::db::Repository& repo) {
      return repo.get_app_setting(rsscat::llm_svc::kDbSettingsKey);
    });
    if (!stored_llm) {
      spdlog::warn("Failed to read stored LLM config from SQLite: {}", stored_llm.error().message);
    } else if (stored_llm->has_value()) {
      auto parsed = rsscat::llm_svc::deserialize_llm_config_from_db(
          **stored_llm, cfg.security.session_secret);
      if (!parsed) {
        spdlog::error(
            "Stored SQLite LLM config is invalid ({}); falling back to config file",
            parsed.error().message);
      } else {
        initial_llm = std::move(*parsed);
        initial_llm_source = "database";
        spdlog::info("Loaded LLM configuration from SQLite (providers={}, presets={})",
                     initial_llm.providers.size(), initial_llm.presets.size());
      }
    }
  }

  auto http_client = std::make_shared<rsscat::http::HttpClient>();
  auto oauth_service = std::make_shared<rsscat::auth::OAuthService>(cfg, database, http_client);
  auto llm_service = std::make_shared<rsscat::llm_svc::LlmService>(
      std::move(initial_llm), database, nullptr, initial_llm_source);
  auto article_fetcher = std::make_shared<rsscat::article::ArticleFetcher>(
      http_client, cfg.security.parsed_feed_allow_cidrs);
  auto dsl_engine = std::make_shared<rsscat::dsl::DslEngine>(llm_service, article_fetcher);
  auto delivery_worker = std::make_shared<rsscat::webhook::DeliveryWorker>(
      io, database, http_client, cfg.security.parsed_webhook_allow_cidrs);
  auto feed_poller = std::make_shared<rsscat::poller::FeedPoller>(
      io, cfg.security, database, http_client, dsl_engine, delivery_worker);

  auto app_ctx = std::make_shared<rsscat::api::AppContext>();
  app_ctx->config = cfg;
  app_ctx->db = database;
  app_ctx->oauth = oauth_service;
  app_ctx->llm = llm_service;
  app_ctx->dsl = dsl_engine;
  app_ctx->delivery_worker = delivery_worker;
  app_ctx->poller = feed_poller;
  if (cfg.server.static_dir.empty()) {
    if (const char* env_static = std::getenv("RSSCAT_STATIC_DIR");
        env_static && *env_static != '\0') {
      cfg.server.static_dir = env_static;
    }
  }

  rsscat::http::ServerOptions server_opts;
  server_opts.bind = cfg.server.bind;
  server_opts.port = cfg.server.port;
  server_opts.trust_proxy_headers = cfg.server.trust_proxy_headers;
  server_opts.allowed_cors_origins = cfg.server.allowed_cors_origins;
  server_opts.static_dir = cfg.server.static_dir;

  rsscat::http::HttpServer server(io, server_opts, rsscat::api::build_router(app_ctx));
  if (auto sr = server.start(); !sr) {
    spdlog::error("Failed to start HTTP server: {}", sr.error().message);
    database->shutdown();
    return 1;
  }

  delivery_worker->start();
  feed_poller->start();

  // SIGHUP reloads server LLM config live
  boost::asio::signal_set sighup_set(io, SIGHUP);
  std::function<void()> arm_sighup;
  arm_sighup = [&]() {
    sighup_set.async_wait([&](const boost::system::error_code& ec, int) {
      if (ec) return;
      spdlog::info("Received SIGHUP; reloading LLM configuration");
      auto stored = database->sync([](rsscat::db::Repository& repo) {
        return repo.get_app_setting(rsscat::llm_svc::kDbSettingsKey);
      });
      rsscat::Result<rsscat::config::LlmConfig> next =
          rsscat::make_error(rsscat::ErrorCode::ConfigError, "uninitialized");
      std::string next_source = "config";
      if (stored && stored->has_value()) {
        next = rsscat::llm_svc::deserialize_llm_config_from_db(
            **stored, cfg.security.session_secret);
        next_source = "database";
      } else {
        next = rsscat::config::load_llm_config_file(config_path);
      }
      if (!next) {
        spdlog::error("SIGHUP LLM reload failed: {}", next.error().message);
      } else if (auto rr = llm_service->reload(std::move(*next), next_source); !rr) {
        spdlog::error("SIGHUP LLM reload validation failed: {}", rr.error().message);
      } else {
        spdlog::info("SIGHUP LLM reload succeeded (source={}, presets={})", next_source,
                     llm_service->list_presets().size());
      }
      arm_sighup();
    });
  };
  arm_sighup();

  // SIGINT / SIGTERM trigger graceful shutdown (cancel background loops and drain in-flight requests)
  boost::asio::signal_set stop_signals(io, SIGINT, SIGTERM);
  stop_signals.async_wait([&](const boost::system::error_code& ec, int sig) {
    if (ec) return;
    spdlog::info("Received signal {}; shutting down gracefully...", sig);
    sighup_set.cancel();
    server.stop();
    feed_poller->stop();
    delivery_worker->stop();
  });

  spdlog::info(
      "rsscat listening on {}:{} (public_base_url={}, worker_threads={}, presets={}, static_dir={})",
      cfg.server.bind, server.bound_port(), cfg.server.public_base_url, cfg.server.worker_threads,
      llm_service->list_presets().size(),
      cfg.server.static_dir.empty() ? "<disabled>" : cfg.server.static_dir);

  std::vector<std::jthread> workers;
  const std::uint32_t extra_threads = cfg.server.worker_threads > 1 ? cfg.server.worker_threads - 1 : 0;
  workers.reserve(extra_threads);
  for (std::uint32_t i = 0; i < extra_threads; ++i) {
    workers.emplace_back([&io] { io.run(); });
  }
  io.run();
  workers.clear();

  database->shutdown();
  spdlog::info("rsscat stopped cleanly.");
  return 0;
}
