#include <api/api_handlers.hpp>
#include <article/article_fetcher.hpp>
#include <auth/oauth_service.hpp>
#include <common/crypto.hpp>
#include <common/net.hpp>
#include <common/time.hpp>
#include <config/config.hpp>
#include <db/database.hpp>
#include <dsl/evaluator.hpp>
#include <http/http_client.hpp>
#include <http/http_server.hpp>
#include <llm/llm_service.hpp>
#include <poller/feed_poller.hpp>
#include <webhook/webhook_service.hpp>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/use_future.hpp>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace rsscat;

namespace {

class E2EMockLlmTransport final : public llm::http_transport {
 public:
  std::atomic<int> calls{0};
  std::mutex mu;
  std::vector<std::string> request_bodies;
  std::vector<std::string> auth_headers;

  llm::task<llm::result<llm::http_response>> execute(llm::http_request request) override {
    ++calls;
    {
      std::lock_guard lock(mu);
      request_bodies.push_back(request.body);
      std::string auth;
      for (const auto& h : request.headers) {
        if (h.name == "Authorization" || h.name == "authorization") {
          auth = h.value;
          break;
        }
      }
      auth_headers.push_back(std::move(auth));
    }
    std::string reply = "LLM summary fallback";
    if (request.body.find("Reflection enables compile-time introspection") != std::string::npos) {
      reply = "LLM abstract of C++26 post.";
    } else if (request.body.find("只回答 true 或 false") != std::string::npos) {
      reply = "true";
    } else if (request.body.find("Rust 1.90") != std::string::npos) {
      reply = "Rust 1.90 带来了显著的编译性能优化。";
    }

    nlohmann::json body = {
        {"id", "chatcmpl-e2e"},
        {"object", "chat.completion"},
        {"model", "mock-e2e"},
        {"choices", nlohmann::json::array({
            {
                {"index", 0},
                {"message", {{"role", "assistant"}, {"content", reply}}},
                {"finish_reason", "stop"},
            },
        })},
        {"usage", {{"prompt_tokens", 100}, {"completion_tokens", 20}, {"total_tokens", 120}}},
    };

    llm::http_response resp;
    resp.head.status = 200;
    resp.head.reason = "OK";
    resp.head.headers.push_back({"content-type", "application/json"});
    resp.body = body.dump();
    co_return resp;
  }

  llm::task<llm::result<llm::http_response>> execute_stream(
      llm::http_request request,
      std::move_only_function<void(llm::http_response_head const&)> /*on_head*/,
      llm::http_stream_sink /*on_chunk*/) override {
    co_return co_await execute(std::move(request));
  }
};

struct SessionCreds {
  std::int64_t user_id = 0;
  std::string cookie_header;
  std::string csrf_token;
};

SessionCreds create_test_user_session(const std::shared_ptr<db::Database>& database,
                                      std::string_view subject, std::string_view email,
                                      std::string_view name, bool is_admin) {
  const auto now = time_util::now_epoch_sec();
  auto user = database->sync([&](db::Repository& repo) {
    return repo.upsert_oauth_user("https://idp.e2e.test", subject, email, name, "", is_admin, now);
  });
  EXPECT_TRUE(user.has_value());

  const std::string raw_tok = *crypto::random_base64url(32);
  const std::string csrf = *crypto::random_base64url(24);
  const auto tok_hash = crypto::sha256_raw(raw_tok);
  auto sr = database->sync([&](db::Repository& repo) {
    return repo.create_session(tok_hash, user->id, csrf, now, now + 86400);
  });
  EXPECT_TRUE(sr.has_value());

  return SessionCreds{
      .user_id = user->id,
      .cookie_header = std::string(auth::OAuthService::kSessionCookieName) + "=" + raw_tok,
      .csrf_token = csrf,
  };
}

config::AppConfig make_e2e_config(const std::string& db_path) {
  config::AppConfig cfg;
  cfg.server.bind = "127.0.0.1";
  cfg.server.port = 0;
  cfg.server.public_base_url = "http://127.0.0.1:8080";
  cfg.server.database_path = db_path;

  cfg.security.session_secret = "************************************************";
  cfg.security.min_poll_interval_seconds = 60;
  cfg.security.max_poll_interval_seconds = 86400;
  cfg.security.default_poll_interval_seconds = 300;
  cfg.security.max_feeds_per_user = 20;
  cfg.security.max_webhooks_per_user = 10;
  cfg.security.max_articles_per_poll = 25;
  auto loopback = *net::parse_cidr("127.0.0.0/8");
  cfg.security.parsed_feed_allow_cidrs = {loopback};
  cfg.security.parsed_webhook_allow_cidrs = {loopback};

  cfg.oauth.provider_type = "oidc";
  cfg.oauth.issuer_url = "https://idp.e2e.test";
  cfg.oauth.end_session_endpoint = "https://idp.e2e.test/end-session";
  cfg.oauth.client_id = "e2e-client";
  cfg.oauth.client_secret = "e2e-secret";

  cfg.llm.default_abstract_preset = "default";
  cfg.llm.max_concurrent_requests = 4;
  cfg.llm.max_calls_per_user_per_hour = 100;
  cfg.llm.max_calls_per_article = 3;

  config::LlmProviderConfig prov;
  prov.name = "mock";
  prov.protocol = config::LlmProtocol::OpenAiChat;
  prov.base_url = "https://mock.llm.e2e/v1";
  prov.api_key = "sk-e2e-top-secret-key";
  prov.timeout_ms = 5000;
  prov.max_retries = 0;
  cfg.llm.providers.emplace("mock", prov);

  config::LlmPresetConfig p;
  p.name = "default";
  p.provider = "mock";
  p.model = "mock-e2e";
  p.mode = config::LlmPresetMode::Text;
  p.description = "E2E default summarizer";
  p.system_prompt = "Summarize article.";
  p.max_tokens = 256;
  cfg.llm.presets.emplace("default", p);

  return cfg;
}

}  // namespace

TEST(WebhookTemplateAndSigningTest, SafeJsonEscapingPresetsHeadersAndHmac) {
  // 1. Validate every built-in preset against adversarial payload (quotes, backslashes, newlines, braces)
  auto payload = webhook::sample_payload();
  payload.title = R"(Malicious", "injected": true, "x": "end)";
  payload.description = "Line1\nLine2\r\nTab\t\"quoted\" \\slash\\ {{raw}}";

  const auto presets = webhook::presets_json();
  ASSERT_EQ(presets.size(), 8U);
  EXPECT_EQ(presets.front().at("id").get<std::string>(), "libqqbot");
  for (const auto& p : presets) {
    db::Webhook wh;
    wh.name = p.at("name").get<std::string>();
    wh.url = "https://hooks.example.com/notify";
    wh.http_method = p.at("http_method").get<std::string>();
    wh.headers_json = p.at("headers").dump();
    wh.body_template = p.at("body_template").get<std::string>();
    wh.timeout_ms = 5000;
    ASSERT_TRUE(webhook::validate_webhook(wh).has_value()) << "preset failed: " << wh.name;

    auto rendered = webhook::render_webhook_body(wh.body_template, payload);
    ASSERT_TRUE(rendered.has_value()) << rendered.error().message;
    if (rendered->is_json) {
      auto j = nlohmann::json::parse(rendered->body);
      EXPECT_FALSE(j.contains("injected")) << "JSON injection occurred in preset " << wh.name;
    }
  }

  // 2. Header CRLF injection is neutralized and forbidden headers rejected
  {
    auto p2 = payload;
    p2.title = "Good\r\nX-Injected: evil";
    auto hdrs = webhook::render_webhook_headers(R"({"Title": "{{title}}"})", p2, false);
    ASSERT_TRUE(hdrs.has_value());
    bool found_title = false;
    for (const auto& [k, v] : *hdrs) {
      if (k == "Title") {
        found_title = true;
        EXPECT_EQ(v.find('\r'), std::string::npos);
        EXPECT_EQ(v.find('\n'), std::string::npos);
      }
    }
    EXPECT_TRUE(found_title);

    auto forbidden = webhook::render_webhook_headers(R"({"Host": "evil.com"})", p2, true);
    EXPECT_FALSE(forbidden.has_value());
  }

  // 3. HMAC signature format verification
  const std::string sig = webhook::compute_signature_header("whsec_test", "1740000000", R"({"ok":true})");
  EXPECT_TRUE(sig.starts_with("sha256="));
  EXPECT_EQ(sig, "sha256=" + crypto::hmac_sha256_hex("whsec_test", R"(1740000000.{"ok":true})"));

  // 4. Custom attribute template variables
  auto p3 = payload;
  p3.custom_attributes = {{"rsscat:topic", "web"}, {"rsscat:tier", "pro"}};
  auto rendered_attr = webhook::render_webhook_body(
      R"({"topic":"{{attr:rsscat:topic}}","short":"{{attr:topic}}","missing":"{{attr:none}}","raw_json":"{{attrs_json}}","attrs":{{$custom_attributes}}})",
      p3);
  ASSERT_TRUE(rendered_attr.has_value()) << rendered_attr.error().message;
  auto aj = nlohmann::json::parse(rendered_attr->body);
  EXPECT_EQ(aj["topic"], "web");
  EXPECT_EQ(aj["short"], "web");
  EXPECT_EQ(aj["missing"], "");
  EXPECT_EQ(aj["attrs"]["rsscat:topic"], "web");
  EXPECT_EQ(aj["attrs"]["rsscat:tier"], "pro");
  EXPECT_EQ(nlohmann::json::parse(aj["raw_json"].get<std::string>())["rsscat:topic"], "web");
}

TEST(FullEndToEndPipelineAndIsolationTest, DiscoverPollDslLlmWebhookRetryAndRbac) {
  const auto tmp_db = std::filesystem::temp_directory_path() / "rsscat_test_e2e.db";
  std::filesystem::remove(tmp_db);
  std::filesystem::remove(tmp_db.string() + "-wal");
  std::filesystem::remove(tmp_db.string() + "-shm");

  auto db_res = db::Database::open(tmp_db.string());
  ASSERT_TRUE(db_res.has_value()) << db_res.error().message;
  auto database = *db_res;

  boost::asio::io_context ioc(4);

  // --- 1. Mock Blog & RSS server ---
  std::atomic<int> rss_phase{1};  // phase 1: 1 initial item; phase 2: +2 new items
  std::atomic<int> article_fetches{0};
  std::uint16_t blog_port = 0;

  http::Router blog_router;
  blog_router.add("GET", "/", [](http::Request&) -> boost::asio::awaitable<http::Response> {
    http::Response r;
    r.status = 200;
    r.content_type = "text/html; charset=utf-8";
    r.body = R"(<!doctype html><html><head>
      <title>Tech Blog</title>
      <link rel="alternate" type="application/rss+xml" title="Tech Blog RSS" href="/rss.xml">
    </head><body><h1>Welcome</h1></body></html>)";
    co_return r;
  });

  blog_router.add("GET", "/rss.xml", [&](http::Request& req) -> boost::asio::awaitable<http::Response> {
    const int phase = rss_phase.load();
    const std::string etag = phase == 1 ? "\"etag-v1\"" : "\"etag-v2\"";
    if (req.header("If-None-Match") == etag) {
      http::Response r;
      r.status = 304;
      r.content_type.clear();
      co_return r;
    }

    const std::string base = "http://127.0.0.1:" + std::to_string(blog_port);
    std::string items_xml = R"(
      <item>
        <guid>post-old-1</guid>
        <title>Old Historical Article</title>
        <link>)" + base + R"(/posts/old</link>
        <description>Already published before user subscribed.</description>
        <pubDate>Mon, 01 Jan 2025 10:00:00 GMT</pubDate>
      </item>)";

    if (phase >= 2) {
      items_xml = R"(
      <item>
        <guid>post-ad-2</guid>
        <title>[AD] Sponsored Cloud Promo</title>
        <link>)" + base + R"(/posts/ad</link>
        <description>Buy stuff now.</description>
        <category>Sponsored</category>
        <pubDate>Wed, 01 Jan 2026 11:00:00 GMT</pubDate>
      </item>
      <item>
        <guid>post-cpp26-3</guid>
        <title>C++26 Reflection Deep Dive</title>
        <link>)" + base + R"(/posts/cpp26</link>
        <description>Short RSS teaser.</description>
        <author>alice@blog.test (Alice)</author>
        <category>C++</category>
        <category>Compilers</category>
        <pubDate>Wed, 01 Jan 2026 12:00:00 GMT</pubDate>
      </item>)" + items_xml;
    }

    http::Response r;
    r.status = 200;
    r.content_type = "application/rss+xml; charset=utf-8";
    r.headers.emplace_back("ETag", etag);
    r.body = R"(<?xml version="1.0" encoding="UTF-8"?>
    <rss version="2.0"><channel>
      <title>Tech Blog</title>
      <link>)" + base + R"(</link>
      <description>Engineering articles</description>
      <language>en</language>)" + items_xml + R"(
    </channel></rss>)";
    co_return r;
  });

  blog_router.add("GET", "/posts/cpp26", [&](http::Request&) -> boost::asio::awaitable<http::Response> {
    ++article_fetches;
    http::Response r;
    r.status = 200;
    r.content_type = "text/html; charset=utf-8";
    r.body = R"(<html><body>
      <nav>Site Navigation</nav>
      <article>
        <h1>C++26 Reflection Deep Dive</h1>
        <p>Reflection enables compile-time introspection of structs, enums, and functions directly in standard C++26 without external code generators.</p>
      </article>
      <footer>Footer noise</footer>
    </body></html>)";
    co_return r;
  });

  http::ServerOptions blog_opts;
  blog_opts.bind = "127.0.0.1";
  blog_opts.port = 0;
  http::HttpServer blog_server(ioc, blog_opts, std::move(blog_router));
  ASSERT_TRUE(blog_server.start().has_value());
  blog_port = blog_server.bound_port();

  // --- 2. Mock Webhook Receiver server ---
  struct ReceivedHook {
    std::string event;
    std::string delivery_id;
    std::string timestamp;
    std::string signature;
    std::string body;
  };
  std::mutex hooks_mu;
  std::vector<ReceivedHook> received_hooks;
  std::atomic<bool> fail_next_article_hook{true};

  http::Router hook_router;
  hook_router.add("POST", "/hook", [&](http::Request& req) -> boost::asio::awaitable<http::Response> {
    const std::string ev = req.header("X-RSSCat-Event");
    if (ev == "article.matched" && fail_next_article_hook.exchange(false)) {
      co_return http::Response::json(503, {{"error", "temporary outage"}});
    }
    {
      std::lock_guard lock(hooks_mu);
      received_hooks.push_back(ReceivedHook{
          .event = ev,
          .delivery_id = req.header("X-RSSCat-Delivery-Id"),
          .timestamp = req.header("X-RSSCat-Timestamp"),
          .signature = req.header("X-RSSCat-Signature"),
          .body = req.body,
      });
    }
    co_return http::Response::json(200, {{"received", true}});
  });

  http::ServerOptions hook_opts;
  hook_opts.bind = "127.0.0.1";
  hook_opts.port = 0;
  http::HttpServer hook_server(ioc, hook_opts, std::move(hook_router));
  ASSERT_TRUE(hook_server.start().has_value());
  const std::string hook_url =
      "http://127.0.0.1:" + std::to_string(hook_server.bound_port()) + "/hook";

  // --- 3. Real rsscat AppContext & HTTP Server ---
  auto cfg = make_e2e_config(tmp_db.string());
  auto http_client = std::make_shared<http::HttpClient>();
  auto oauth_service = std::make_shared<auth::OAuthService>(cfg, database, http_client);
  auto llm_transport = std::make_shared<E2EMockLlmTransport>();
  auto llm_service = std::make_shared<llm_svc::LlmService>(cfg.llm, database, llm_transport);
  auto article_fetcher =
      std::make_shared<article::ArticleFetcher>(http_client, cfg.security.parsed_feed_allow_cidrs);
  auto dsl_engine = std::make_shared<dsl::DslEngine>(llm_service, article_fetcher);
  auto delivery_worker = std::make_shared<webhook::DeliveryWorker>(
      ioc, database, http_client, cfg.security.parsed_webhook_allow_cidrs);
  auto feed_poller = std::make_shared<poller::FeedPoller>(
      ioc, cfg.security, database, http_client, dsl_engine, delivery_worker);

  auto app_ctx = std::make_shared<api::AppContext>();
  app_ctx->config = cfg;
  app_ctx->db = database;
  app_ctx->oauth = oauth_service;
  app_ctx->llm = llm_service;
  app_ctx->dsl = dsl_engine;
  app_ctx->delivery_worker = delivery_worker;
  app_ctx->poller = feed_poller;
  app_ctx->llm_config_loader = [cfg]() -> Result<config::LlmConfig> {
    auto next = cfg.llm;
    config::LlmPresetConfig p2 = next.presets.at("default");
    p2.name = "reloaded_preset";
    p2.description = "Added via admin reload";
    next.presets.emplace("reloaded_preset", p2);
    return next;
  };

  http::ServerOptions api_opts;
  api_opts.bind = "127.0.0.1";
  api_opts.port = 0;
  http::HttpServer api_server(ioc, api_opts, api::build_router(app_ctx));
  ASSERT_TRUE(api_server.start().has_value());
  const std::string api_base = "http://127.0.0.1:" + std::to_string(api_server.bound_port());

  // Seed users & sessions (Alice, Bob, Admin)
  const auto alice = create_test_user_session(database, "sub-alice", "alice@test", "Alice", false);
  const auto bob = create_test_user_session(database, "sub-bob", "bob@test", "Bob", false);
  const auto admin = create_test_user_session(database, "sub-admin", "admin@test", "Admin", true);

  // Start background worker threads (and delivery worker)
  delivery_worker->start();
  auto work_guard = boost::asio::make_work_guard(ioc);
  std::vector<std::jthread> io_threads;
  for (int i = 0; i < 3; ++i) {
    io_threads.emplace_back([&ioc] { ioc.run(); });
  }

  auto api_call = [&](std::string method, std::string path, const SessionCreds* creds,
                      const nlohmann::json& json_body = nullptr,
                      bool include_csrf = true) -> http::ClientResponse {
    http::ClientRequest req;
    req.method = std::move(method);
    req.url = api_base + path;
    req.ssrf_check = false;
    req.max_redirects = 0;
    if (creds) {
      req.headers.emplace_back("Cookie", creds->cookie_header);
      if (include_csrf && req.method != "GET" && req.method != "HEAD") {
        req.headers.emplace_back("X-CSRF-Token", creds->csrf_token);
      }
    }
    if (!json_body.is_null()) {
      req.headers.emplace_back("Content-Type", "application/json");
      req.body = json_body.dump();
    }
    auto fut = boost::asio::co_spawn(ioc, http_client->send(std::move(req)), boost::asio::use_future);
    auto res = fut.get();
    EXPECT_TRUE(res.has_value()) << (res ? "" : res.error().message);
    return res ? *res : http::ClientResponse{};
  };

  // --- Step 1: Health, Auth, CSRF checks ---
  {
    auto r = api_call("GET", "/healthz", nullptr);
    EXPECT_EQ(r.status, 200);

    auto unauth = api_call("GET", "/api/v1/feeds", nullptr);
    EXPECT_EQ(unauth.status, 401);

    auto no_csrf = api_call("POST", "/api/v1/webhooks", &alice,
                            nlohmann::json{{"name", "w"}, {"url", hook_url}}, false);
    EXPECT_EQ(no_csrf.status, 403);

    auto me = api_call("GET", "/api/v1/me", &alice);
    EXPECT_EQ(me.status, 200);
    auto mj = nlohmann::json::parse(me.body);
    EXPECT_EQ(mj["user"]["email"], "alice@test");
    EXPECT_EQ(mj["csrf_token"], alice.csrf_token);
  }

  // --- Step 2: Alice creates signed webhook, verifies secret redaction & sends test ping ---
  const std::string wh_secret = "whsec_alice_secret_12345";
  std::int64_t alice_webhook_id = 0;
  {
    auto r = api_call("POST", "/api/v1/webhooks", &alice,
                      nlohmann::json{
                          {"name", "Alice Hook"},
                          {"url", hook_url},
                          {"signing_secret", wh_secret},
                      });
    ASSERT_EQ(r.status, 201) << r.body;
    EXPECT_EQ(r.body.find(wh_secret), std::string::npos);  // Never leak signing secret!
    auto j = nlohmann::json::parse(r.body);
    EXPECT_TRUE(j["webhook"]["has_signing_secret"].get<bool>());
    alice_webhook_id = j["webhook"]["id"].get<std::int64_t>();

    auto test_r = api_call("POST", "/api/v1/webhooks/" + std::to_string(alice_webhook_id) + "/test",
                           &alice, nlohmann::json::object());
    ASSERT_EQ(test_r.status, 200) << test_r.body;
    auto tj = nlohmann::json::parse(test_r.body);
    EXPECT_TRUE(tj["ok"].get<bool>());
    EXPECT_EQ(tj["http_status"].get<int>(), 200);

    std::lock_guard lock(hooks_mu);
    ASSERT_EQ(received_hooks.size(), 1U);
    EXPECT_EQ(received_hooks[0].event, "webhook.test");
    EXPECT_EQ(received_hooks[0].signature,
              webhook::compute_signature_header(wh_secret, received_hooks[0].timestamp,
                                                received_hooks[0].body));
  }

  // --- Step 3: Alice discovers RSS feed from blog HTML, validates & previews DSL ---
  std::string discovered_feed_url;
  {
    auto disc = api_call("POST", "/api/v1/feeds/discover", &alice,
                         nlohmann::json{{"url", "http://127.0.0.1:" + std::to_string(blog_port) + "/"}});
    ASSERT_EQ(disc.status, 200) << disc.body;
    auto dj = nlohmann::json::parse(disc.body);
    ASSERT_EQ(dj["feeds"].size(), 1U);
    discovered_feed_url = dj["feeds"][0]["url"].get<std::string>();
    EXPECT_NE(discovered_feed_url.find("/rss.xml"), std::string::npos);

    auto ref = api_call("GET", "/api/v1/dsl/reference", &alice);
    EXPECT_EQ(ref.status, 200);
    EXPECT_EQ(ref.body.find("sk-e2e-top-secret"), std::string::npos);

    auto prev = api_call("POST", "/api/v1/dsl/preview", &alice,
                         nlohmann::json{
                             {"feed_url", discovered_feed_url},
                             {"title_expr", "`[Preview] ${title}`"},
                             {"description_expr", "llm_abstract(plain_content)"},
                             {"dry_run_llm", true},
                         });
    ASSERT_EQ(prev.status, 200) << prev.body;
    auto pj = nlohmann::json::parse(prev.body);
    ASSERT_EQ(pj["results"].size(), 1U);
    EXPECT_EQ(pj["results"][0]["title"], "[Preview] Old Historical Article");
    EXPECT_EQ(llm_transport->calls.load(), 0);  // Dry run did not call real LLM
  }

  // --- Step 4: Alice creates feed -> Poll #1 (seed), Poll #2 (304), Poll #3 (new items + full fetch + LLM + webhook retry!) ---
  std::int64_t alice_feed_id = 0;
  {
    auto cf = api_call("POST", "/api/v1/feeds", &alice,
                       nlohmann::json{
                           {"name", "Tech Blog"},
                           {"feed_url", discovered_feed_url},
                           {"webhook_id", alice_webhook_id},
                           {"interval_seconds", 300},
                           {"skip_initial_items", true},
                           {"filter_expr", R"(not icontains(title, "[ad]"))"},
                           {"title_expr", R"(`[Blog] ${title}`)"},
                           {"description_expr", R"(llm_abstract(try_fetch_article() ?? plain_content))"},
                       });
    ASSERT_EQ(cf.status, 201) << cf.body;
    alice_feed_id = nlohmann::json::parse(cf.body)["feed"]["id"].get<std::int64_t>();

    // Poll #1: initial seed -> suppresses historical items
    auto p1 = api_call("POST", "/api/v1/feeds/" + std::to_string(alice_feed_id) + "/fetch?sync=true",
                       &alice, nlohmann::json::object());
    ASSERT_EQ(p1.status, 200) << p1.body;
    auto p1j = nlohmann::json::parse(p1.body);
    EXPECT_TRUE(p1j["seeded"].get<bool>());
    EXPECT_EQ(p1j["deliveries_enqueued"].get<int>(), 0);

    // Poll #2: 304 Not Modified via ETag
    auto p2 = api_call("POST", "/api/v1/feeds/" + std::to_string(alice_feed_id) + "/fetch?sync=true",
                       &alice, nlohmann::json::object());
    ASSERT_EQ(p2.status, 200) << p2.body;
    EXPECT_TRUE(nlohmann::json::parse(p2.body)["not_modified"].get<bool>());

    // Publish 2 new items on the mock blog
    rss_phase.store(2);

    // Poll #3: processes 2 new items -> filters out [AD], fetches full /posts/cpp26, runs LLM, enqueues delivery
    auto p3 = api_call("POST", "/api/v1/feeds/" + std::to_string(alice_feed_id) + "/fetch?sync=true",
                       &alice, nlohmann::json::object());
    ASSERT_EQ(p3.status, 200) << p3.body;
    auto p3j = nlohmann::json::parse(p3.body);
    EXPECT_EQ(p3j["items_new"].get<int>(), 2);
    EXPECT_EQ(p3j["items_matched"].get<int>(), 1);
    EXPECT_EQ(p3j["deliveries_enqueued"].get<int>(), 1);
    EXPECT_EQ(article_fetches.load(), 1);
    EXPECT_EQ(llm_transport->calls.load(), 1);
  }

  // Wait briefly for DeliveryWorker attempt #1 (which gets 503 -> retrying), then trigger retry endpoint -> 200 succeeded!
  std::int64_t alice_delivery_id = 0;
  {
    for (int i = 0; i < 40; ++i) {
      auto dl = api_call("GET", "/api/v1/deliveries?feed_id=" + std::to_string(alice_feed_id), &alice);
      ASSERT_EQ(dl.status, 200);
      auto dj = nlohmann::json::parse(dl.body);
      ASSERT_EQ(dj["deliveries"].size(), 1U);
      alice_delivery_id = dj["deliveries"][0]["id"].get<std::int64_t>();
      if (dj["deliveries"][0]["status"] == "retrying") {
        EXPECT_EQ(dj["deliveries"][0]["last_http_status"].get<int>(), 503);
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    auto retry_r = api_call("POST", "/api/v1/deliveries/" + std::to_string(alice_delivery_id) + "/retry",
                            &alice, nlohmann::json::object());
    ASSERT_EQ(retry_r.status, 200) << retry_r.body;

    bool succeeded = false;
    for (int i = 0; i < 40; ++i) {
      auto d = api_call("GET", "/api/v1/deliveries/" + std::to_string(alice_delivery_id), &alice);
      ASSERT_EQ(d.status, 200);
      if (nlohmann::json::parse(d.body)["delivery"]["status"] == "succeeded") {
        succeeded = true;
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    EXPECT_TRUE(succeeded);

    std::lock_guard lock(hooks_mu);
    ASSERT_EQ(received_hooks.size(), 2U);
    const auto& hook = received_hooks[1];
    EXPECT_EQ(hook.event, "article.matched");
    EXPECT_EQ(hook.signature,
              webhook::compute_signature_header(wh_secret, hook.timestamp, hook.body));
    auto hj = nlohmann::json::parse(hook.body);
    EXPECT_EQ(hj["title"], "[Blog] C++26 Reflection Deep Dive");
    EXPECT_EQ(hj["description"], "LLM abstract of C++26 post.");
    EXPECT_EQ(hj["tags"].size(), 2U);

    // Check seen articles API
    auto arts = api_call("GET", "/api/v1/feeds/" + std::to_string(alice_feed_id) + "/articles", &alice);
    ASSERT_EQ(arts.status, 200);
    EXPECT_EQ(nlohmann::json::parse(arts.body)["articles"].size(), 3U);
  }

  // --- Step 5: Strict Multi-Tenant Isolation & RBAC ---
  {
    // Bob cannot read, delete, or attach Alice's resources
    EXPECT_EQ(api_call("GET", "/api/v1/feeds/" + std::to_string(alice_feed_id), &bob).status, 404);
    EXPECT_EQ(api_call("DELETE", "/api/v1/feeds/" + std::to_string(alice_feed_id), &bob).status, 404);
    EXPECT_EQ(api_call("GET", "/api/v1/webhooks/" + std::to_string(alice_webhook_id), &bob).status, 404);
    EXPECT_EQ(api_call("GET", "/api/v1/deliveries/" + std::to_string(alice_delivery_id), &bob).status, 404);

    auto steal_wh = api_call("POST", "/api/v1/feeds", &bob,
                             nlohmann::json{
                                 {"name", "Bob Feed"},
                                 {"feed_url", discovered_feed_url},
                                 {"webhook_id", alice_webhook_id},
                             });
    EXPECT_EQ(steal_wh.status, 400);

    // Bob cannot access ANY admin endpoint
    EXPECT_EQ(api_call("GET", "/api/v1/admin/users", &bob).status, 403);
    EXPECT_EQ(api_call("GET", "/api/v1/admin/stats", &bob).status, 403);
    EXPECT_EQ(api_call("GET", "/api/v1/admin/llm", &bob).status, 403);
    EXPECT_EQ(api_call("POST", "/api/v1/admin/llm/reload", &bob, nlohmann::json::object()).status, 403);
    EXPECT_EQ(api_call("GET", "/api/v1/admin/audit-logs", &bob).status, 403);

    // Admin views all users, stats, redacted LLM config, reloads LLM, deactivates Bob
    auto users_r = api_call("GET", "/api/v1/admin/users", &admin);
    ASSERT_EQ(users_r.status, 200);
    EXPECT_EQ(nlohmann::json::parse(users_r.body)["users"].size(), 3U);

    auto stats_r = api_call("GET", "/api/v1/admin/stats", &admin);
    ASSERT_EQ(stats_r.status, 200);
    auto sj = nlohmann::json::parse(stats_r.body);
    EXPECT_EQ(sj["total_users"].get<int>(), 3);
    EXPECT_EQ(sj["total_feeds"].get<int>(), 1);
    EXPECT_EQ(sj["succeeded_deliveries_24h"].get<int>(), 1);
    EXPECT_EQ(sj["llm_calls_24h"].get<int>(), 1);

    auto llm_r = api_call("GET", "/api/v1/admin/llm", &admin);
    ASSERT_EQ(llm_r.status, 200);
    EXPECT_EQ(llm_r.body.find("sk-e2e-top-secret"), std::string::npos);

    auto reload_r = api_call("POST", "/api/v1/admin/llm/reload", &admin, nlohmann::json::object());
    ASSERT_EQ(reload_r.status, 200) << reload_r.body;
    EXPECT_NE(reload_r.body.find("reloaded_preset"), std::string::npos);

    // Admin cannot deactivate self
    auto self_ban = api_call("PATCH", "/api/v1/admin/users/" + std::to_string(admin.user_id), &admin,
                             nlohmann::json{{"is_active", false}});
    EXPECT_EQ(self_ban.status, 400);

    // Admin deactivates Bob -> Bob's active session is immediately revoked
    auto ban_bob = api_call("PATCH", "/api/v1/admin/users/" + std::to_string(bob.user_id), &admin,
                            nlohmann::json{{"is_active", false}});
    ASSERT_EQ(ban_bob.status, 200);
    EXPECT_EQ(api_call("GET", "/api/v1/me", &bob).status, 401);

    // Audit logs recorded both admin actions
    auto audits = api_call("GET", "/api/v1/admin/audit-logs", &admin);
    ASSERT_EQ(audits.status, 200);
    EXPECT_GE(nlohmann::json::parse(audits.body)["audit_logs"].size(), 2U);

    // Alice logs out -> cookie cleared, end_session_url returned in JSON, session rejected
    auto lo = api_call("POST", "/api/v1/auth/logout", &alice, nlohmann::json::object());
    EXPECT_EQ(lo.status, 200);
    const auto lo_cookie = lo.header("set-cookie");
    EXPECT_NE(lo_cookie.find("rsscat_session=;"), std::string::npos);
    EXPECT_NE(lo_cookie.find("Max-Age=0"), std::string::npos);
    EXPECT_EQ(lo_cookie.find("end-session"), std::string::npos);
    const auto lo_json = nlohmann::json::parse(lo.body);
    EXPECT_EQ(lo_json["ok"], true);
    EXPECT_EQ(lo_json["end_session_url"], "https://idp.e2e.test/end-session");
    EXPECT_EQ(api_call("GET", "/api/v1/me", &alice).status, 401);
  }

  // Clean shutdown: stop acceptors & loops, then let io_context drain remaining completions naturally
  delivery_worker->stop();
  feed_poller->stop();
  api_server.stop();
  hook_server.stop();
  blog_server.stop();
  work_guard.reset();
  io_threads.clear();
  database->shutdown();

  std::filesystem::remove(tmp_db);
  std::filesystem::remove(tmp_db.string() + "-wal");
  std::filesystem::remove(tmp_db.string() + "-shm");
}
TEST(SharedTeamChannelAndPrivacyTest, AdminGroupChannelAutoBindFilterAndRedaction) {
  const auto tmp_db = std::filesystem::temp_directory_path() / "rsscat_test_shared_channel.db";
  std::filesystem::remove(tmp_db);
  std::filesystem::remove(tmp_db.string() + "-wal");
  std::filesystem::remove(tmp_db.string() + "-shm");

  auto db_res = db::Database::open(tmp_db.string());
  ASSERT_TRUE(db_res.has_value()) << db_res.error().message;
  auto database = *db_res;

  boost::asio::io_context ioc(4);

  // Mock member CTF blog with one life post and one CTF writeup
  std::uint16_t blog_port = 0;
  http::Router blog_router;
  blog_router.add("GET", "/rss.xml", [&](http::Request&) -> boost::asio::awaitable<http::Response> {
    const std::string base = "http://127.0.0.1:" + std::to_string(blog_port);
    http::Response r;
    r.status = 200;
    r.content_type = "application/rss+xml; charset=utf-8";
    r.body = R"(<?xml version="1.0" encoding="UTF-8"?>
    <rss version="2.0"><channel>
      <title>Alice CTF Blog</title>
      <link>)" + base + R"(</link>
      <item>
        <guid>life-1</guid>
        <title>周末吃火锅日常记录</title>
        <link>)" + base + R"(/posts/hotpot</link>
        <description>今天去吃了火锅。</description>
        <category>生活</category>
      </item>
      <item>
        <guid>wp-1</guid>
        <title>强网杯 Web Writeup</title>
        <link>)" + base + R"(/posts/qwb-web</link>
        <description>分析了一道反序列化链题目。</description>
        <category>CTF</category>
      </item>
    </channel></rss>)";
    co_return r;
  });

  http::ServerOptions blog_opts;
  blog_opts.bind = "127.0.0.1";
  blog_opts.port = 0;
  http::HttpServer blog_server(ioc, blog_opts, std::move(blog_router));
  ASSERT_TRUE(blog_server.start().has_value());
  blog_port = blog_server.bound_port();

  // Mock internal QQ Bot backend endpoint
  std::mutex qq_mu;
  std::vector<std::string> qq_bodies;
  http::Router qq_router;
  qq_router.add("POST", "/qqbot/secret-push", [&](http::Request& req) -> boost::asio::awaitable<http::Response> {
    std::lock_guard lock(qq_mu);
    qq_bodies.push_back(req.body);
    co_return http::Response::json(200, {{"ok", true}});
  });

  http::ServerOptions qq_opts;
  qq_opts.bind = "127.0.0.1";
  qq_opts.port = 0;
  http::HttpServer qq_server(ioc, qq_opts, std::move(qq_router));
  ASSERT_TRUE(qq_server.start().has_value());
  const std::string qq_secret_url =
      "http://127.0.0.1:" + std::to_string(qq_server.bound_port()) + "/qqbot/secret-push";

  auto cfg = make_e2e_config(tmp_db.string());
  auto http_client = std::make_shared<http::HttpClient>();
  auto oauth_service = std::make_shared<auth::OAuthService>(cfg, database, http_client);
  auto llm_transport = std::make_shared<E2EMockLlmTransport>();
  auto llm_service = std::make_shared<llm_svc::LlmService>(cfg.llm, database, llm_transport);
  auto article_fetcher =
      std::make_shared<article::ArticleFetcher>(http_client, cfg.security.parsed_feed_allow_cidrs);
  auto dsl_engine = std::make_shared<dsl::DslEngine>(llm_service, article_fetcher);
  auto delivery_worker = std::make_shared<webhook::DeliveryWorker>(
      ioc, database, http_client, cfg.security.parsed_webhook_allow_cidrs);
  auto feed_poller = std::make_shared<poller::FeedPoller>(
      ioc, cfg.security, database, http_client, dsl_engine, delivery_worker);

  auto app_ctx = std::make_shared<api::AppContext>();
  app_ctx->config = cfg;
  app_ctx->db = database;
  app_ctx->oauth = oauth_service;
  app_ctx->llm = llm_service;
  app_ctx->dsl = dsl_engine;
  app_ctx->delivery_worker = delivery_worker;
  app_ctx->poller = feed_poller;

  http::ServerOptions api_opts;
  api_opts.bind = "127.0.0.1";
  api_opts.port = 0;
  http::HttpServer api_server(ioc, api_opts, api::build_router(app_ctx));
  ASSERT_TRUE(api_server.start().has_value());
  const std::string api_base = "http://127.0.0.1:" + std::to_string(api_server.bound_port());

  const auto admin = create_test_user_session(database, "sub-admin", "admin@ctf.test", "Captain", true);
  const auto member = create_test_user_session(database, "sub-member", "alice@ctf.test", "Alice", false);

  delivery_worker->start();
  auto work_guard = boost::asio::make_work_guard(ioc);
  std::vector<std::jthread> io_threads;
  for (int i = 0; i < 2; ++i) {
    io_threads.emplace_back([&ioc] { ioc.run(); });
  }

  auto api_call = [&](std::string method, std::string path, const SessionCreds* creds,
                      const nlohmann::json& json_body = nullptr) -> http::ClientResponse {
    http::ClientRequest req;
    req.method = std::move(method);
    req.url = api_base + path;
    req.ssrf_check = false;
    req.max_redirects = 0;
    if (creds) {
      req.headers.emplace_back("Cookie", creds->cookie_header);
      if (req.method != "GET" && req.method != "HEAD") {
        req.headers.emplace_back("X-CSRF-Token", creds->csrf_token);
      }
    }
    if (!json_body.is_null()) {
      req.headers.emplace_back("Content-Type", "application/json");
      req.body = json_body.dump();
    }
    auto fut = boost::asio::co_spawn(ioc, http_client->send(std::move(req)), boost::asio::use_future);
    auto res = fut.get();
    EXPECT_TRUE(res.has_value()) << (res ? "" : res.error().message);
    return res ? *res : http::ClientResponse{};
  };

  // 1. Regular member cannot create a shared channel
  auto forbid = api_call("POST", "/api/v1/webhooks", &member,
                         nlohmann::json{
                             {"name", "Fake Group"},
                             {"url", qq_secret_url},
                             {"is_shared", true},
                         });
  EXPECT_EQ(forbid.status, 403);

  // 2. Admin configures the shared default QQ group channel
  auto ch_res = api_call("POST", "/api/v1/webhooks", &admin,
                         nlohmann::json{
                             {"name", "战队招新交流群"},
                             {"url", qq_secret_url},
                             {"headers", {{"Authorization", "Bearer top-secret-qq-token"}}},
                             {"is_shared", true},
                             {"is_default", true},
                         });
  ASSERT_EQ(ch_res.status, 201) << ch_res.body;
  const auto ch_id = nlohmann::json::parse(ch_res.body)["webhook"]["id"].get<std::int64_t>();

  // 3. Member lists channels -> sees group name & default flag, NEVER internal URL or token
  auto list_ch = api_call("GET", "/api/v1/channels", &member);
  ASSERT_EQ(list_ch.status, 200) << list_ch.body;
  EXPECT_EQ(list_ch.body.find("secret-push"), std::string::npos);
  EXPECT_EQ(list_ch.body.find("top-secret-qq-token"), std::string::npos);
  auto lcj = nlohmann::json::parse(list_ch.body);
  ASSERT_EQ(lcj["channels"].size(), 1U);
  EXPECT_EQ(lcj["channels"][0]["id"].get<std::int64_t>(), ch_id);
  EXPECT_EQ(lcj["channels"][0]["name"].get<std::string>(), "战队招新交流群");
  EXPECT_TRUE(lcj["channels"][0]["is_default"].get<bool>());

  // 4. Member adds their blog WITHOUT specifying webhook_id -> auto-bound to default group channel!
  auto add_feed = api_call(
      "POST", "/api/v1/feeds", &member,
      nlohmann::json{
          {"name", "Alice 的安全笔记"},
          {"feed_url", "http://127.0.0.1:" + std::to_string(blog_port) + "/rss.xml"},
          {"skip_initial_items", false},
          {"filter_expr", R"(not (has_tag("生活") or icontains(title, "日常")))"},
      });
  ASSERT_EQ(add_feed.status, 201) << add_feed.body;
  auto afj = nlohmann::json::parse(add_feed.body);
  EXPECT_EQ(afj["feed"]["webhook_id"].get<std::int64_t>(), ch_id);
  const auto feed_id = afj["feed"]["id"].get<std::int64_t>();

  // 5. Sync poll -> life blog filtered out, CTF writeup pushed to QQ bot!
  auto poll_r = api_call("POST", "/api/v1/feeds/" + std::to_string(feed_id) + "/fetch?sync=true",
                         &member, nlohmann::json::object());
  ASSERT_EQ(poll_r.status, 200) << poll_r.body;
  auto prj = nlohmann::json::parse(poll_r.body);
  EXPECT_EQ(prj["items_new"].get<int>(), 2);
  EXPECT_EQ(prj["items_matched"].get<int>(), 1);
  EXPECT_EQ(prj["deliveries_enqueued"].get<int>(), 1);

  // Wait for delivery worker to send to QQ bot
  bool delivered = false;
  for (int i = 0; i < 40; ++i) {
    auto dl = api_call("GET", "/api/v1/deliveries", &member);
    ASSERT_EQ(dl.status, 200);
    auto dj = nlohmann::json::parse(dl.body);
    if (!dj["deliveries"].empty() && dj["deliveries"][0]["status"] == "succeeded") {
      // Member sees clean article/channel info, and NO internal QQ bot URL/headers/body!
      EXPECT_EQ(dj["deliveries"][0]["article_title"].get<std::string>(), "强网杯 Web Writeup");
      EXPECT_EQ(dj["deliveries"][0]["channel_name"].get<std::string>(), "战队招新交流群");
      EXPECT_TRUE(dj["deliveries"][0]["is_shared_channel"].get<bool>());
      EXPECT_EQ(dj["deliveries"][0]["target_url"].get<std::string>(), "");
      EXPECT_EQ(dj["deliveries"][0]["request_body"].get<std::string>(), "");
      EXPECT_EQ(dl.body.find("secret-push"), std::string::npos);
      EXPECT_EQ(dl.body.find("top-secret-qq-token"), std::string::npos);
      delivered = true;
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  EXPECT_TRUE(delivered);

  {
    std::lock_guard lock(qq_mu);
    ASSERT_EQ(qq_bodies.size(), 1U);
    auto qj = nlohmann::json::parse(qq_bodies[0]);
    EXPECT_EQ(qj["title"].get<std::string>(), "强网杯 Web Writeup");
  }

  delivery_worker->stop();
  feed_poller->stop();
  api_server.stop();
  qq_server.stop();
  blog_server.stop();
  work_guard.reset();
  io_threads.clear();
  database->shutdown();

  std::filesystem::remove(tmp_db);
  std::filesystem::remove(tmp_db.string() + "-wal");
  std::filesystem::remove(tmp_db.string() + "-shm");
}

TEST(AdminLlmPersistenceTest, EditEncryptPersistHotReloadAndTestPresets) {
  const auto tmp_db = std::filesystem::temp_directory_path() / "rsscat_test_admin_llm.db";
  std::filesystem::remove(tmp_db);
  std::filesystem::remove(tmp_db.string() + "-wal");
  std::filesystem::remove(tmp_db.string() + "-shm");

  auto db_res = db::Database::open(tmp_db.string());
  ASSERT_TRUE(db_res.has_value()) << db_res.error().message;
  auto database = *db_res;

  boost::asio::io_context ioc(4);

  auto cfg = make_e2e_config(tmp_db.string());
  cfg.llm = config::LlmConfig{};
  cfg.llm.default_abstract_preset.clear();

  auto http_client = std::make_shared<http::HttpClient>();
  auto oauth_service = std::make_shared<auth::OAuthService>(cfg, database, http_client);
  auto llm_transport = std::make_shared<E2EMockLlmTransport>();
  auto llm_service =
      std::make_shared<llm_svc::LlmService>(cfg.llm, database, llm_transport, "default");
  auto article_fetcher =
      std::make_shared<article::ArticleFetcher>(http_client, cfg.security.parsed_feed_allow_cidrs);
  auto dsl_engine = std::make_shared<dsl::DslEngine>(llm_service, article_fetcher);
  auto delivery_worker = std::make_shared<webhook::DeliveryWorker>(
      ioc, database, http_client, cfg.security.parsed_webhook_allow_cidrs);
  auto feed_poller = std::make_shared<poller::FeedPoller>(
      ioc, cfg.security, database, http_client, dsl_engine, delivery_worker);

  auto app_ctx = std::make_shared<api::AppContext>();
  app_ctx->config = cfg;
  app_ctx->db = database;
  app_ctx->oauth = oauth_service;
  app_ctx->llm = llm_service;
  app_ctx->dsl = dsl_engine;
  app_ctx->delivery_worker = delivery_worker;
  app_ctx->poller = feed_poller;

  http::ServerOptions api_opts;
  api_opts.bind = "127.0.0.1";
  api_opts.port = 0;
  http::HttpServer api_server(ioc, api_opts, api::build_router(app_ctx));
  ASSERT_TRUE(api_server.start().has_value());
  const std::string api_base = "http://127.0.0.1:" + std::to_string(api_server.bound_port());

  const auto admin = create_test_user_session(database, "sub-llm-admin", "admin@llm.test", "Admin", true);
  const auto member = create_test_user_session(database, "sub-llm-member", "user@llm.test", "Member", false);

  auto work_guard = boost::asio::make_work_guard(ioc);
  std::vector<std::jthread> io_threads;
  for (int i = 0; i < 2; ++i) {
    io_threads.emplace_back([&ioc] { ioc.run(); });
  }

  auto api_call = [&](std::string method, std::string path, const SessionCreds* creds,
                      const nlohmann::json& json_body = nullptr) -> http::ClientResponse {
    http::ClientRequest req;
    req.method = std::move(method);
    req.url = api_base + path;
    req.ssrf_check = false;
    req.max_redirects = 0;
    if (creds) {
      req.headers.emplace_back("Cookie", creds->cookie_header);
      if (req.method != "GET" && req.method != "HEAD") {
        req.headers.emplace_back("X-CSRF-Token", creds->csrf_token);
      }
    }
    if (!json_body.is_null()) {
      req.headers.emplace_back("Content-Type", "application/json");
      req.body = json_body.dump();
    }
    auto fut = boost::asio::co_spawn(ioc, http_client->send(std::move(req)), boost::asio::use_future);
    auto res = fut.get();
    EXPECT_TRUE(res.has_value()) << (res ? "" : res.error().message);
    return res ? *res : http::ClientResponse{};
  };

  // 1. Initial empty state
  auto init_r = api_call("GET", "/api/v1/admin/llm", &admin);
  ASSERT_EQ(init_r.status, 200);
  auto init_j = nlohmann::json::parse(init_r.body);
  EXPECT_EQ(init_j["source"].get<std::string>(), "default");
  EXPECT_EQ(init_j["default_abstract_preset"].get<std::string>(), "");
  EXPECT_TRUE(init_j["presets"].empty());

  // 2. Non-admin forbidden
  EXPECT_EQ(api_call("PUT", "/api/v1/admin/llm", &member, nlohmann::json::object()).status, 403);
  EXPECT_EQ(api_call("POST", "/api/v1/admin/llm/test", &member, nlohmann::json{{"preset", "default"}}).status,
            403);

  // 3. Invalid config returns 400
  auto bad_r = api_call(
      "PUT", "/api/v1/admin/llm", &admin,
      nlohmann::json{
          {"default_abstract_preset", "default"},
          {"providers", nlohmann::json::array()},
          {"presets", nlohmann::json::array({
                          {
                              {"name", "default"},
                              {"provider", "missing_provider"},
                              {"model", "gpt-4o-mini"},
                              {"mode", "text"},
                          },
                      })},
      });
  EXPECT_EQ(bad_r.status, 400) << bad_r.body;

  // 4. Admin saves provider + text & bool presets with secret API key
  const std::string secret_key = "sk-admin-persisted-secret-9999";
  nlohmann::json save_payload = {
      {"default_abstract_preset", "default"},
      {"max_concurrent_requests", 6},
      {"max_calls_per_user_per_hour", 90},
      {"max_calls_per_article", 4},
      {"providers", nlohmann::json::array({
                        {
                            {"name", "deepseek"},
                            {"protocol", "openai_chat"},
                            {"base_url", "https://api.deepseek.test/v1"},
                            {"api_key", secret_key},
                            {"timeout_ms", 45000},
                            {"max_retries", 1},
                            {"chat_prefer_max_completion_tokens", false},
                            {"openrouter_extensions", false},
                            {"extra_headers", {{"X-Team", "Merak"}}},
                        },
                    })},
      {"presets", nlohmann::json::array({
                      {
                          {"name", "default"},
                          {"provider", "deepseek"},
                          {"model", "deepseek-chat"},
                          {"mode", "text"},
                          {"description", "中文摘要"},
                          {"system_prompt", "用一句话总结。"},
                          {"user_prompt_template", ""},
                          {"max_tokens", 200},
                          {"temperature", 0.3},
                          {"reasoning_effort", ""},
                          {"max_input_chars", 12000},
                      },
                      {
                          {"name", "security"},
                          {"provider", "deepseek"},
                          {"model", "deepseek-chat"},
                          {"mode", "bool"},
                          {"description", "判断是否安全相关"},
                          {"system_prompt", "判断是否为安全文章，只回答 true 或 false。"},
                          {"user_prompt_template", ""},
                          {"max_tokens", 16},
                          {"temperature", 0.0},
                          {"reasoning_effort", ""},
                          {"max_input_chars", 8000},
                      },
                  })},
  };

  auto save_r = api_call("PUT", "/api/v1/admin/llm", &admin, save_payload);
  ASSERT_EQ(save_r.status, 200) << save_r.body;
  EXPECT_EQ(save_r.body.find(secret_key), std::string::npos);
  auto save_j = nlohmann::json::parse(save_r.body);
  EXPECT_TRUE(save_j["saved"].get<bool>());
  EXPECT_EQ(save_j["llm"]["source"].get<std::string>(), "database");
  EXPECT_EQ(save_j["llm"]["default_abstract_preset"].get<std::string>(), "default");
  ASSERT_EQ(save_j["llm"]["providers"].size(), 1U);
  EXPECT_TRUE(save_j["llm"]["providers"][0]["has_api_key"].get<bool>());
  EXPECT_EQ(save_j["llm"]["providers"][0]["extra_headers"]["X-Team"].get<std::string>(), "Merak");

  // Verify raw SQLite storage is encrypted (no plaintext key!)
  auto raw_db = database->sync([](db::Repository& repo) {
    return repo.get_app_setting(llm_svc::kDbSettingsKey);
  });
  ASSERT_TRUE(raw_db.has_value());
  ASSERT_TRUE(raw_db->has_value());
  EXPECT_EQ((*raw_db)->find(secret_key), std::string::npos);
  EXPECT_NE((*raw_db)->find("enc:v1:"), std::string::npos);

  // Verify member-facing /api/v1/dsl/reference immediately sees new presets (without leaking keys)
  auto ref_r = api_call("GET", "/api/v1/dsl/reference", &member);
  ASSERT_EQ(ref_r.status, 200);
  EXPECT_EQ(ref_r.body.find(secret_key), std::string::npos);
  auto ref_j = nlohmann::json::parse(ref_r.body);
  EXPECT_EQ(ref_j["llm"]["default_abstract_preset"].get<std::string>(), "default");
  EXPECT_EQ(ref_j["llm"]["presets"].size(), 2U);

  // 5. Live preset test works for both text & bool modes and uses decrypted API key
  auto test_text = api_call("POST", "/api/v1/admin/llm/test", &admin,
                            nlohmann::json{{"preset", "default"}, {"text", "Rust 1.90 发布"}});
  ASSERT_EQ(test_text.status, 200) << test_text.body;
  auto ttj = nlohmann::json::parse(test_text.body);
  EXPECT_TRUE(ttj["ok"].get<bool>());
  EXPECT_EQ(ttj["mode"].get<std::string>(), "text");
  EXPECT_NE(ttj["output"].get<std::string>().find("Rust 1.90"), std::string::npos);

  auto test_bool = api_call("POST", "/api/v1/admin/llm/test", &admin,
                            nlohmann::json{{"preset", "security"}, {"text", "CTF Web Writeup"}});
  ASSERT_EQ(test_bool.status, 200) << test_bool.body;
  auto tbj = nlohmann::json::parse(test_bool.body);
  EXPECT_TRUE(tbj["ok"].get<bool>());
  EXPECT_EQ(tbj["mode"].get<std::string>(), "bool");
  EXPECT_TRUE(tbj["bool_result"].get<bool>());

  {
    std::lock_guard lock(llm_transport->mu);
    ASSERT_GE(llm_transport->auth_headers.size(), 2U);
    EXPECT_EQ(llm_transport->auth_headers.back(), "Bearer " + secret_key);
  }

  // 6. Rename provider & omit api_key -> existing secret is preserved!
  save_payload["providers"][0]["previous_name"] = "deepseek";
  save_payload["providers"][0]["name"] = "deepseek_v2";
  save_payload["providers"][0]["api_key"] = "";
  save_payload["presets"][0]["provider"] = "deepseek_v2";
  save_payload["presets"][1]["provider"] = "deepseek_v2";
  auto rename_r = api_call("PUT", "/api/v1/admin/llm", &admin, save_payload);
  ASSERT_EQ(rename_r.status, 200) << rename_r.body;
  auto rename_j = nlohmann::json::parse(rename_r.body);
  EXPECT_TRUE(rename_j["llm"]["providers"][0]["has_api_key"].get<bool>());

  auto test_after_rename = api_call("POST", "/api/v1/admin/llm/test", &admin,
                                    nlohmann::json{{"preset", "default"}, {"text", "Rust 1.90"}});
  ASSERT_EQ(test_after_rename.status, 200);
  EXPECT_TRUE(nlohmann::json::parse(test_after_rename.body)["ok"].get<bool>());
  {
    std::lock_guard lock(llm_transport->mu);
    EXPECT_EQ(llm_transport->auth_headers.back(), "Bearer " + secret_key);
  }

  // 7. Clear API key explicitly
  save_payload["providers"][0]["previous_name"] = "deepseek_v2";
  save_payload["providers"][0]["clear_api_key"] = true;
  auto clear_r = api_call("PUT", "/api/v1/admin/llm", &admin, save_payload);
  ASSERT_EQ(clear_r.status, 200) << clear_r.body;
  EXPECT_FALSE(nlohmann::json::parse(clear_r.body)["llm"]["providers"][0]["has_api_key"].get<bool>());

  // Restore secret key before cold-restart persistence verification
  save_payload["providers"][0]["clear_api_key"] = false;
  save_payload["providers"][0]["api_key"] = secret_key;
  ASSERT_EQ(api_call("PUT", "/api/v1/admin/llm", &admin, save_payload).status, 200);

  // 8. Cold restart simulation: deserialize from SQLite and confirm decrypted key & presets
  api_server.stop();
  work_guard.reset();
  io_threads.clear();
  database->shutdown();

  auto reopened = db::Database::open(tmp_db.string());
  ASSERT_TRUE(reopened.has_value()) << reopened.error().message;
  auto persisted = (*reopened)->sync([](db::Repository& repo) {
    return repo.get_app_setting(llm_svc::kDbSettingsKey);
  });
  ASSERT_TRUE(persisted.has_value());
  ASSERT_TRUE(persisted->has_value());
  auto restored_cfg =
      llm_svc::deserialize_llm_config_from_db(**persisted, cfg.security.session_secret);
  ASSERT_TRUE(restored_cfg.has_value()) << restored_cfg.error().message;
  EXPECT_EQ(restored_cfg->default_abstract_preset, "default");
  ASSERT_TRUE(restored_cfg->providers.contains("deepseek_v2"));
  EXPECT_EQ(restored_cfg->providers.at("deepseek_v2").api_key, secret_key);
  EXPECT_EQ(restored_cfg->presets.size(), 2U);

  (*reopened)->shutdown();
  std::filesystem::remove(tmp_db);
  std::filesystem::remove(tmp_db.string() + "-wal");
  std::filesystem::remove(tmp_db.string() + "-shm");
}

TEST(AdminFeedsInspectionAndOwnBlogTest, AdminInspectsAllUsersAndAdminsBlogsWhileManagingOwn) {
  const auto tmp_db = std::filesystem::temp_directory_path() / "rsscat_test_admin_feeds.db";
  std::filesystem::remove(tmp_db);
  std::filesystem::remove(tmp_db.string() + "-wal");
  std::filesystem::remove(tmp_db.string() + "-shm");

  auto db_res = db::Database::open(tmp_db.string());
  ASSERT_TRUE(db_res.has_value()) << db_res.error().message;
  auto database = *db_res;

  boost::asio::io_context ioc(4);

  auto cfg = make_e2e_config(tmp_db.string());
  auto http_client = std::make_shared<http::HttpClient>();
  auto oauth_service = std::make_shared<auth::OAuthService>(cfg, database, http_client);
  auto llm_transport = std::make_shared<E2EMockLlmTransport>();
  auto llm_service = std::make_shared<llm_svc::LlmService>(cfg.llm, database, llm_transport);
  auto article_fetcher =
      std::make_shared<article::ArticleFetcher>(http_client, cfg.security.parsed_feed_allow_cidrs);
  auto dsl_engine = std::make_shared<dsl::DslEngine>(llm_service, article_fetcher);
  auto delivery_worker = std::make_shared<webhook::DeliveryWorker>(
      ioc, database, http_client, cfg.security.parsed_webhook_allow_cidrs);
  auto feed_poller = std::make_shared<poller::FeedPoller>(
      ioc, cfg.security, database, http_client, dsl_engine, delivery_worker);

  auto app_ctx = std::make_shared<api::AppContext>();
  app_ctx->config = cfg;
  app_ctx->db = database;
  app_ctx->oauth = oauth_service;
  app_ctx->llm = llm_service;
  app_ctx->dsl = dsl_engine;
  app_ctx->delivery_worker = delivery_worker;
  app_ctx->poller = feed_poller;

  http::ServerOptions api_opts;
  api_opts.bind = "127.0.0.1";
  api_opts.port = 0;
  http::HttpServer api_server(ioc, api_opts, api::build_router(app_ctx));
  ASSERT_TRUE(api_server.start().has_value());
  const std::string api_base = "http://127.0.0.1:" + std::to_string(api_server.bound_port());

  auto work_guard = boost::asio::make_work_guard(ioc);
  std::vector<std::jthread> io_threads;
  for (int i = 0; i < 2; ++i) {
    io_threads.emplace_back([&ioc] { ioc.run(); });
  }

  auto api_call = [&](std::string method, std::string path, const SessionCreds* creds,
                      const nlohmann::json& json_body = nullptr) -> http::ClientResponse {
    http::ClientRequest req;
    req.method = std::move(method);
    req.url = api_base + path;
    req.ssrf_check = false;
    req.max_redirects = 0;
    if (creds) {
      req.headers.emplace_back("Cookie", creds->cookie_header);
      if (req.method != "GET" && req.method != "HEAD") {
        req.headers.emplace_back("X-CSRF-Token", creds->csrf_token);
      }
    }
    if (!json_body.is_null()) {
      req.headers.emplace_back("Content-Type", "application/json");
      req.body = json_body.dump();
    }
    auto fut = boost::asio::co_spawn(ioc, http_client->send(std::move(req)), boost::asio::use_future);
    auto r = fut.get();
    EXPECT_TRUE(r.has_value()) << (r ? "" : r.error().message);
    return r ? *r : http::ClientResponse{};
  };

  auto alice = create_test_user_session(database, "alice-sub", "alice@ctf.test", "Alice", false);
  auto admin1 = create_test_user_session(database, "admin1-sub", "captain@ctf.test", "Captain", true);
  auto admin2 = create_test_user_session(database, "admin2-sub", "vice@ctf.test", "Vice", true);

  // Admin 1 configures shared group channel
  auto ch_r = api_call("POST", "/api/v1/webhooks", &admin1,
                       nlohmann::json{
                           {"name", "战队推送群"},
                           {"url", "http://127.0.0.1:9999/hook"},
                           {"http_method", "POST"},
                           {"body_template", R"({"title":"{{title}}"})"},
                           {"is_shared", true},
                           {"is_default", true},
                       });
  ASSERT_EQ(ch_r.status, 201) << ch_r.body;

  // Regular user Alice adds a blog with custom rules
  auto f_alice_r = api_call("POST", "/api/v1/feeds", &alice,
                            nlohmann::json{
                                {"name", "Alice 的 Web 笔记"},
                                {"feed_url", "http://127.0.0.1:18080/alice.xml"},
                                {"site_url", "http://127.0.0.1:18080/alice"},
                                {"interval_seconds", 900},
                                {"filter_expr", R"(not has_tag("生活"))"},
                                {"title_expr", R"(`[Web] ${title}`)"},
                                {"description_expr", R"(truncate(plain_content, 500))"},
                            });
  ASSERT_EQ(f_alice_r.status, 201) << f_alice_r.body;
  const auto alice_feed_id = nlohmann::json::parse(f_alice_r.body)["feed"]["id"].get<std::int64_t>();

  // Admin 1 (as a user) adds their OWN blog
  auto f_admin1_r = api_call("POST", "/api/v1/feeds", &admin1,
                             nlohmann::json{
                                 {"name", "Captain 的内核笔记"},
                                 {"feed_url", "http://127.0.0.1:18080/captain.xml"},
                                 {"interval_seconds", 1200},
                                 {"filter_expr", R"(has_tag("kernel"))"},
                                 {"title_expr", R"(`[Kernel] ${title}`)"},
                             });
  ASSERT_EQ(f_admin1_r.status, 201) << f_admin1_r.body;
  const auto admin1_feed_id = nlohmann::json::parse(f_admin1_r.body)["feed"]["id"].get<std::int64_t>();

  // Admin 2 adds their OWN blog
  auto f_admin2_r = api_call("POST", "/api/v1/feeds", &admin2,
                             nlohmann::json{
                                 {"name", "Vice 的密码学博客"},
                                 {"feed_url", "http://127.0.0.1:18080/vice.xml"},
                                 {"interval_seconds", 1800},
                                 {"filter_expr", R"(icontains(title, "CTF"))"},
                             });
  ASSERT_EQ(f_admin2_r.status, 201) << f_admin2_r.body;

  // Record a seen article on Alice's feed
  const auto now = time_util::now_epoch_sec();
  ASSERT_TRUE(database->sync([&](db::Repository& repo) {
    db::SeenArticle a;
    a.feed_id = alice_feed_id;
    a.user_id = alice.user_id;
    a.identity_key = "alice-post-1";
    a.content_hash = "hash-1";
    a.article_url = "http://127.0.0.1:18080/alice/p1";
    a.raw_title = "SSRF Bypass";
    a.matched = true;
    a.rendered_title = "[Web] SSRF Bypass";
    a.rendered_description = "Summary of SSRF bypass";
    a.first_seen_at = now;
    a.last_seen_at = now;
    return repo.record_article_and_enqueue_delivery(a, std::nullopt);
  }).has_value());

  // 1. Regular user Alice is forbidden from admin feeds endpoints
  EXPECT_EQ(api_call("GET", "/api/v1/admin/feeds", &alice).status, 403);
  EXPECT_EQ(api_call("GET", "/api/v1/admin/feeds/" + std::to_string(alice_feed_id), &alice).status, 403);
  EXPECT_EQ(api_call("GET", "/api/v1/admin/feeds/" + std::to_string(alice_feed_id) + "/articles", &alice).status,
            403);

  // 2. Admin 1's personal /api/v1/feeds stays strictly scoped to Admin 1's OWN blog!
  auto admin1_own = api_call("GET", "/api/v1/feeds", &admin1);
  ASSERT_EQ(admin1_own.status, 200);
  auto own_j = nlohmann::json::parse(admin1_own.body);
  ASSERT_EQ(own_j["feeds"].size(), 1U);
  EXPECT_EQ(own_j["feeds"][0]["id"].get<std::int64_t>(), admin1_feed_id);
  EXPECT_EQ(own_j["feeds"][0]["name"].get<std::string>(), "Captain 的内核笔记");

  // 3. Admin 1 can inspect ALL users' (including admins') blogs and rules via /api/v1/admin/feeds
  auto all_r = api_call("GET", "/api/v1/admin/feeds", &admin1);
  ASSERT_EQ(all_r.status, 200) << all_r.body;
  auto all_j = nlohmann::json::parse(all_r.body);
  ASSERT_EQ(all_j["feeds"].size(), 3U);

  bool saw_alice = false;
  bool saw_admin1 = false;
  bool saw_admin2 = false;
  for (const auto& item : all_j["feeds"]) {
    const auto owner_name = item["owner"]["display_name"].get<std::string>();
    const auto owner_role = item["owner"]["role"].get<std::string>();
    if (owner_name == "Alice") {
      saw_alice = true;
      EXPECT_EQ(owner_role, "user");
      EXPECT_EQ(item["filter_expr"].get<std::string>(), R"(not has_tag("生活"))");
      EXPECT_EQ(item["title_expr"].get<std::string>(), R"(`[Web] ${title}`)");
      EXPECT_EQ(item["description_expr"].get<std::string>(), R"(truncate(plain_content, 500))");
      EXPECT_EQ(item["channel_name"].get<std::string>(), "战队推送群");
    } else if (owner_name == "Captain") {
      saw_admin1 = true;
      EXPECT_EQ(owner_role, "admin");
      EXPECT_EQ(item["filter_expr"].get<std::string>(), R"(has_tag("kernel"))");
    } else if (owner_name == "Vice") {
      saw_admin2 = true;
      EXPECT_EQ(owner_role, "admin");
      EXPECT_EQ(item["filter_expr"].get<std::string>(), R"(icontains(title, "CTF"))");
    }
  }
  EXPECT_TRUE(saw_alice && saw_admin1 && saw_admin2);

  // 4. Filter by user_id (including another admin) and search by rule text
  auto filter_admin2 =
      api_call("GET", "/api/v1/admin/feeds?user_id=" + std::to_string(admin2.user_id), &admin1);
  ASSERT_EQ(filter_admin2.status, 200);
  auto fa2_j = nlohmann::json::parse(filter_admin2.body);
  ASSERT_EQ(fa2_j["feeds"].size(), 1U);
  EXPECT_EQ(fa2_j["feeds"][0]["owner"]["display_name"].get<std::string>(), "Vice");

  auto search_rule = api_call("GET", "/api/v1/admin/feeds?q=kernel", &admin1);
  ASSERT_EQ(search_rule.status, 200);
  auto sr_j = nlohmann::json::parse(search_rule.body);
  ASSERT_EQ(sr_j["feeds"].size(), 1U);
  EXPECT_EQ(sr_j["feeds"][0]["id"].get<std::int64_t>(), admin1_feed_id);

  // 5. Inspect single feed and its synced articles across users
  auto detail_r = api_call("GET", "/api/v1/admin/feeds/" + std::to_string(alice_feed_id), &admin1);
  ASSERT_EQ(detail_r.status, 200) << detail_r.body;
  EXPECT_EQ(nlohmann::json::parse(detail_r.body)["feed"]["owner"]["display_name"], "Alice");

  auto arts_r = api_call("GET", "/api/v1/admin/feeds/" + std::to_string(alice_feed_id) + "/articles",
                         &admin1);
  ASSERT_EQ(arts_r.status, 200) << arts_r.body;
  auto arts_j = nlohmann::json::parse(arts_r.body);
  ASSERT_EQ(arts_j["articles"].size(), 1U);
  EXPECT_EQ(arts_j["articles"][0]["rendered_title"].get<std::string>(), "[Web] SSRF Bypass");

  // 6. Admin 1 updates & deletes their own blog; other users' blogs remain intact
  auto upd_own = api_call("PATCH", "/api/v1/feeds/" + std::to_string(admin1_feed_id), &admin1,
                          nlohmann::json{{"name", "Captain 的 Linux 内核笔记"}});
  ASSERT_EQ(upd_own.status, 200) << upd_own.body;
  EXPECT_EQ(nlohmann::json::parse(upd_own.body)["feed"]["name"], "Captain 的 Linux 内核笔记");

  auto del_own = api_call("DELETE", "/api/v1/feeds/" + std::to_string(admin1_feed_id), &admin1);
  ASSERT_EQ(del_own.status, 204);

  auto after_del = api_call("GET", "/api/v1/admin/feeds", &admin1);
  ASSERT_EQ(after_del.status, 200);
  EXPECT_EQ(nlohmann::json::parse(after_del.body)["feeds"].size(), 2U);

  api_server.stop();
  work_guard.reset();
  io_threads.clear();
  database->shutdown();
  std::filesystem::remove(tmp_db);
  std::filesystem::remove(tmp_db.string() + "-wal");
  std::filesystem::remove(tmp_db.string() + "-shm");
}

TEST(CustomNamespaceAndAttributesE2ETest, SkipPushFilterPreviewArticlesAndValidation) {
  const auto tmp_db = std::filesystem::temp_directory_path() / "rsscat_test_custom_ns_e2e.db";
  std::filesystem::remove(tmp_db);
  std::filesystem::remove(tmp_db.string() + "-wal");
  std::filesystem::remove(tmp_db.string() + "-shm");

  auto db_res = db::Database::open(tmp_db.string());
  ASSERT_TRUE(db_res.has_value()) << db_res.error().message;
  auto database = *db_res;

  boost::asio::io_context ioc(4);

  std::uint16_t blog_port = 0;
  http::Router blog_router;
  blog_router.add("GET", "/atom.xml", [&](http::Request&) -> boost::asio::awaitable<http::Response> {
    const std::string base = "http://127.0.0.1:" + std::to_string(blog_port);
    http::Response r;
    r.status = 200;
    r.content_type = "application/atom+xml; charset=utf-8";
    r.body = R"(<?xml version="1.0" encoding="UTF-8"?>
    <feed xmlns="http://www.w3.org/2005/Atom" xmlns:rsscat="https://rsscat.buptmerak.cn/ns">
      <title>Alice NS Blog</title>
      <id>)" + base + R"(/</id>
      <updated>2026-04-12T10:00:00Z</updated>
      <entry rsscat:skip-push="true" rsscat:topic="diary">
        <id>)" + base + R"(/posts/skip-me</id>
        <title>周末随手记</title>
        <link href=")" + base + R"(/posts/skip-me"/>
        <updated>2026-04-12T10:00:00Z</updated>
        <summary>不希望推送到群的日常。</summary>
      </entry>
      <entry rsscat:topic="web">
        <id>)" + base + R"(/posts/push-me</id>
        <title>SSRF Writeup</title>
        <link href=")" + base + R"(/posts/push-me"/>
        <updated>2026-04-12T11:00:00Z</updated>
        <summary>一篇值得推送的 Web 题解。</summary>
      </entry>
    </feed>)";
    co_return r;
  });

  http::ServerOptions blog_opts;
  blog_opts.bind = "127.0.0.1";
  blog_opts.port = 0;
  http::HttpServer blog_server(ioc, blog_opts, std::move(blog_router));
  ASSERT_TRUE(blog_server.start().has_value());
  blog_port = blog_server.bound_port();
  const std::string feed_url = "http://127.0.0.1:" + std::to_string(blog_port) + "/atom.xml";

  std::mutex hook_mu;
  std::vector<std::string> hook_bodies;
  http::Router hook_router;
  hook_router.add("POST", "/hook", [&](http::Request& req) -> boost::asio::awaitable<http::Response> {
    std::lock_guard lock(hook_mu);
    hook_bodies.push_back(req.body);
    co_return http::Response::json(200, {{"ok", true}});
  });

  http::ServerOptions hook_opts;
  hook_opts.bind = "127.0.0.1";
  hook_opts.port = 0;
  http::HttpServer hook_server(ioc, hook_opts, std::move(hook_router));
  ASSERT_TRUE(hook_server.start().has_value());
  const std::string hook_url =
      "http://127.0.0.1:" + std::to_string(hook_server.bound_port()) + "/hook";

  auto cfg = make_e2e_config(tmp_db.string());
  auto http_client = std::make_shared<http::HttpClient>();
  auto oauth_service = std::make_shared<auth::OAuthService>(cfg, database, http_client);
  auto llm_transport = std::make_shared<E2EMockLlmTransport>();
  auto llm_service = std::make_shared<llm_svc::LlmService>(cfg.llm, database, llm_transport);
  auto article_fetcher =
      std::make_shared<article::ArticleFetcher>(http_client, cfg.security.parsed_feed_allow_cidrs);
  auto dsl_engine = std::make_shared<dsl::DslEngine>(llm_service, article_fetcher);
  auto delivery_worker = std::make_shared<webhook::DeliveryWorker>(
      ioc, database, http_client, cfg.security.parsed_webhook_allow_cidrs);
  auto feed_poller = std::make_shared<poller::FeedPoller>(
      ioc, cfg.security, database, http_client, dsl_engine, delivery_worker);

  auto app_ctx = std::make_shared<api::AppContext>();
  app_ctx->config = cfg;
  app_ctx->db = database;
  app_ctx->oauth = oauth_service;
  app_ctx->llm = llm_service;
  app_ctx->dsl = dsl_engine;
  app_ctx->delivery_worker = delivery_worker;
  app_ctx->poller = feed_poller;

  http::ServerOptions api_opts;
  api_opts.bind = "127.0.0.1";
  api_opts.port = 0;
  http::HttpServer api_server(ioc, api_opts, api::build_router(app_ctx));
  ASSERT_TRUE(api_server.start().has_value());
  const std::string api_base = "http://127.0.0.1:" + std::to_string(api_server.bound_port());

  auto work_guard = boost::asio::make_work_guard(ioc);
  std::vector<std::jthread> io_threads;
  for (int i = 0; i < 2; ++i) {
    io_threads.emplace_back([&ioc] { ioc.run(); });
  }

  auto api_call = [&](std::string method, std::string path, const SessionCreds* creds,
                      const nlohmann::json& json_body = nullptr) -> http::ClientResponse {
    http::ClientRequest req;
    req.method = std::move(method);
    req.url = api_base + path;
    req.ssrf_check = false;
    req.max_redirects = 0;
    if (creds) {
      req.headers.emplace_back("Cookie", creds->cookie_header);
      if (req.method != "GET" && req.method != "HEAD") {
        req.headers.emplace_back("X-CSRF-Token", creds->csrf_token);
      }
    }
    if (!json_body.is_null()) {
      req.headers.emplace_back("Content-Type", "application/json");
      req.body = json_body.dump();
    }
    auto fut = boost::asio::co_spawn(ioc, http_client->send(std::move(req)), boost::asio::use_future);
    auto r = fut.get();
    EXPECT_TRUE(r.has_value()) << (r ? "" : r.error().message);
    return r ? *r : http::ClientResponse{};
  };

  auto admin = create_test_user_session(database, "ns-admin", "nsadmin@ctf.test", "Admin", true);
  auto alice = create_test_user_session(database, "ns-alice", "nsalice@ctf.test", "Alice", false);

  auto ch_r = api_call("POST", "/api/v1/webhooks", &admin,
                       nlohmann::json{
                           {"name", "NS 测试群"},
                           {"url", hook_url},
                           {"body_template", R"({"title":"{{title}}","topic":"{{attr:topic}}","attrs":{{$custom_attributes}}})"},
                           {"is_shared", true},
                           {"is_default", true},
                       });
  ASSERT_EQ(ch_r.status, 201) << ch_r.body;

  // Invalid custom_namespaces rejected with 400
  auto bad_xml = api_call("POST", "/api/v1/feeds", &alice,
                          nlohmann::json{
                              {"name", "Bad"},
                              {"feed_url", feed_url},
                              {"custom_namespaces", {{"xml", "https://example.com/bad"}}},
                          });
  EXPECT_EQ(bad_xml.status, 400) << bad_xml.body;

  auto bad_type = api_call("POST", "/api/v1/feeds", &alice,
                           nlohmann::json{
                               {"name", "BadType"},
                               {"feed_url", feed_url},
                               {"custom_namespaces", nlohmann::json::array({"rsscat"})},
                           });
  EXPECT_EQ(bad_type.status, 400) << bad_type.body;

  // Valid feed with custom_namespaces + skip-push rule
  auto feed_r = api_call("POST", "/api/v1/feeds", &alice,
                         nlohmann::json{
                             {"name", "Alice NS Blog"},
                             {"feed_url", feed_url},
                             {"skip_initial_items", false},
                             {"filter_expr", R"(not attr_bool("skip-push"))"},
                             {"custom_namespaces", {{"rsscat", "https://rsscat.buptmerak.cn/ns"}}},
                         });
  ASSERT_EQ(feed_r.status, 201) << feed_r.body;
  auto feed_j = nlohmann::json::parse(feed_r.body)["feed"];
  const auto feed_id = feed_j["id"].get<std::int64_t>();
  EXPECT_EQ(feed_j["custom_namespaces"]["rsscat"], "https://rsscat.buptmerak.cn/ns");

  // Sync poll
  auto poll_r = api_call("POST", "/api/v1/feeds/" + std::to_string(feed_id) + "/fetch?sync=true",
                         &alice, nlohmann::json::object());
  ASSERT_EQ(poll_r.status, 200) << poll_r.body;
  auto pj = nlohmann::json::parse(poll_r.body);
  EXPECT_EQ(pj["items_new"].get<int>(), 2);
  EXPECT_EQ(pj["items_matched"].get<int>(), 1);
  EXPECT_EQ(pj["deliveries_enqueued"].get<int>(), 1);

  // Process delivery deterministically and verify webhook body
  auto due = database->sync([](db::Repository& repo) {
    return repo.list_due_deliveries(time_util::now_epoch_sec() + 10, 10);
  });
  ASSERT_TRUE(due.has_value());
  ASSERT_EQ(due->size(), 1U);
  boost::asio::co_spawn(ioc, delivery_worker->process_delivery((*due)[0]), boost::asio::use_future).get();
  {
    std::lock_guard lock(hook_mu);
    ASSERT_EQ(hook_bodies.size(), 1U);
    auto hj = nlohmann::json::parse(hook_bodies[0]);
    EXPECT_EQ(hj["title"], "SSRF Writeup");
    EXPECT_EQ(hj["topic"], "web");
    EXPECT_EQ(hj["attrs"]["rsscat:topic"], "web");
  }

  // Verify persisted custom_attributes on articles
  auto arts_r = api_call("GET", "/api/v1/feeds/" + std::to_string(feed_id) + "/articles", &alice);
  ASSERT_EQ(arts_r.status, 200) << arts_r.body;
  auto aj = nlohmann::json::parse(arts_r.body)["articles"];
  ASSERT_EQ(aj.size(), 2U);
  bool saw_skip = false;
  bool saw_push = false;
  for (const auto& art : aj) {
    if (art["raw_title"] == "周末随手记") {
      saw_skip = true;
      EXPECT_FALSE(art["matched"].get<bool>());
      EXPECT_EQ(art["custom_attributes"]["rsscat:skip-push"], "true");
      EXPECT_EQ(art["custom_attributes"]["rsscat:topic"], "diary");
    } else if (art["raw_title"] == "SSRF Writeup") {
      saw_push = true;
      EXPECT_TRUE(art["matched"].get<bool>());
      EXPECT_EQ(art["custom_attributes"]["rsscat:topic"], "web");
    }
  }
  EXPECT_TRUE(saw_skip && saw_push);

  // Preview with feed_url
  auto prev_url = api_call("POST", "/api/v1/dsl/preview", &alice,
                           nlohmann::json{
                               {"filter_expr", R"(not attr_bool("skip-push"))"},
                               {"feed_url", feed_url},
                               {"custom_namespaces", {{"my", "https://rsscat.buptmerak.cn/ns"}}},
                           });
  ASSERT_EQ(prev_url.status, 200) << prev_url.body;
  auto puj = nlohmann::json::parse(prev_url.body)["results"];
  ASSERT_EQ(puj.size(), 2U);
  EXPECT_EQ(puj[0]["detected_namespaces"]["rsscat"], "https://rsscat.buptmerak.cn/ns");
  EXPECT_EQ(puj[0]["custom_attributes"]["my:skip-push"], "true");
  EXPECT_FALSE(puj[0]["matched"].get<bool>());
  EXPECT_TRUE(puj[1]["matched"].get<bool>());

  // Preview with synthetic article.attrs
  auto prev_art = api_call("POST", "/api/v1/dsl/preview", &alice,
                           nlohmann::json{
                               {"filter_expr", R"(not attr_bool("my", "skip-push"))"},
                               {"custom_namespaces", {{"my", "https://rsscat.buptmerak.cn/ns"}}},
                               {"article", {
                                   {"title", "Synthetic Skip"},
                                   {"attrs", {{"rsscat:skip-push", true}}},
                                   {"namespaces", {{"rsscat", "https://rsscat.buptmerak.cn/ns"}}},
                               }},
                           });
  ASSERT_EQ(prev_art.status, 200) << prev_art.body;
  auto paj = nlohmann::json::parse(prev_art.body)["results"];
  ASSERT_EQ(paj.size(), 1U);
  EXPECT_FALSE(paj[0]["matched"].get<bool>());
  EXPECT_EQ(paj[0]["custom_attributes"]["my:skip-push"], "true");

  hook_server.stop();
  blog_server.stop();
  api_server.stop();
  work_guard.reset();
  io_threads.clear();
  database->shutdown();
  std::filesystem::remove(tmp_db);
  std::filesystem::remove(tmp_db.string() + "-wal");
  std::filesystem::remove(tmp_db.string() + "-shm");
}
