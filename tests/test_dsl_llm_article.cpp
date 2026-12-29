#include <article/article_fetcher.hpp>
#include <common/net.hpp>
#include <config/config.hpp>
#include <db/database.hpp>
#include <dsl/evaluator.hpp>
#include <dsl/parser.hpp>
#include <http/http_client.hpp>
#include <http/http_server.hpp>
#include <librss/parser.hpp>
#include <llm/llm_service.hpp>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/use_future.hpp>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace rsscat;

namespace {

template <typename T>
T run_coro(boost::asio::io_context& ioc, boost::asio::awaitable<T> aw) {
  auto fut = boost::asio::co_spawn(ioc, std::move(aw), boost::asio::use_future);
  ioc.restart();
  ioc.run();
  return fut.get();
}

class MockLlmTransport final : public llm::http_transport {
 public:
  std::atomic<int> call_count{0};
  std::vector<std::string> seen_urls;
  std::vector<std::string> seen_bodies;
  std::function<std::string(const llm::http_request&)> responder;

  llm::task<llm::result<llm::http_response>> execute(llm::http_request request) override {
    ++call_count;
    seen_urls.push_back(request.url);
    seen_bodies.push_back(request.body);

    std::string reply_text = "Mock summary";
    if (responder) {
      reply_text = responder(request);
    }

    nlohmann::json body = {
        {"id", "chatcmpl-mock"},
        {"object", "chat.completion"},
        {"model", "mock-model"},
        {"choices", nlohmann::json::array({
            {
                {"index", 0},
                {"message", {{"role", "assistant"}, {"content", reply_text}}},
                {"finish_reason", "stop"},
            },
        })},
        {"usage", {{"prompt_tokens", 42}, {"completion_tokens", 12}, {"total_tokens", 54}}},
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

config::LlmConfig make_test_llm_config() {
  config::LlmConfig cfg;
  cfg.default_abstract_preset = "default";
  cfg.max_concurrent_requests = 4;
  cfg.max_calls_per_user_per_hour = 10;
  cfg.max_calls_per_article = 2;

  config::LlmProviderConfig prov;
  prov.name = "mock";
  prov.protocol = config::LlmProtocol::OpenAiChat;
  prov.base_url = "https://mock.llm.local/v1";
  prov.api_key = "sk-super-secret-key-do-not-leak";
  prov.timeout_ms = 5000;
  prov.max_retries = 0;
  cfg.providers.emplace("mock", prov);

  config::LlmPresetConfig p_def;
  p_def.name = "default";
  p_def.provider = "mock";
  p_def.model = "mock-fast";
  p_def.mode = config::LlmPresetMode::Text;
  p_def.description = "Default summary preset";
  p_def.system_prompt = "Summarize concisely.";
  p_def.user_prompt_template = "Article:\n{{input}}";
  p_def.max_tokens = 200;
  cfg.presets.emplace("default", p_def);

  config::LlmPresetConfig p_zh = p_def;
  p_zh.name = "zh_brief";
  p_zh.description = "Chinese brief";
  p_zh.system_prompt = "Summarize in Chinese.";
  cfg.presets.emplace("zh_brief", p_zh);

  config::LlmPresetConfig p_bool = p_def;
  p_bool.name = "is_release";
  p_bool.mode = config::LlmPresetMode::Bool;
  p_bool.description = "Release classifier";
  p_bool.system_prompt = "Reply true or false.";
  p_bool.max_tokens = 16;
  cfg.presets.emplace("is_release", p_bool);

  return cfg;
}

dsl::ArticleInput make_sample_article() {
  dsl::ArticleInput a;
  a.id = "guid-123";
  a.title = "GCC 16 Released with Full C++26 Support";
  a.link = "https://example.com/gcc-16";
  a.summary = "GCC 16 ships with C++26 reflection and improved diagnostics.";
  a.content = "<p>GCC 16 ships with <b>C++26</b> reflection &amp; improved diagnostics.</p>";
  a.plain_content = "GCC 16 ships with C++26 reflection & improved diagnostics.";
  a.author = "Alice";
  a.authors = {"Alice", "Bob"};
  a.tags = {"C++", "Compilers", "Release"};
  a.published_at = 1740000000;
  a.updated_at = 1740003600;
  a.word_count = 9;
  a.feed_title = "Compiler News";
  a.feed_url = "https://example.com/rss.xml";
  a.feed_link = "https://example.com";
  a.feed_language = "en";
  return a;
}

}  // namespace

TEST(ArticleExtractorTest, TruncateUtf8NeverSplitsCodepoints) {
  // Each Chinese char is 3 bytes: "你好世界" = 12 bytes, 4 codepoints
  const std::string zh = "\xE4\xBD\xA0\xE5\xA5\xBD\xE4\xB8\x96\xE7\x95\x8C";
  EXPECT_EQ(article::truncate_utf8(zh, 12), zh);
  EXPECT_EQ(article::truncate_utf8(zh, 7), "\xE4\xBD\xA0\xE5\xA5\xBD");  // 6 bytes
  EXPECT_EQ(article::truncate_utf8(zh, 2), "");

  EXPECT_EQ(article::truncate_utf8_chars(zh, 4), zh);
  EXPECT_EQ(article::truncate_utf8_chars(zh, 2), "\xE4\xBD\xA0\xE5\xA5\xBD");
  EXPECT_EQ(article::truncate_utf8_chars_ellipsis(zh, 4), zh);
  EXPECT_EQ(article::truncate_utf8_chars_ellipsis(zh, 3), "\xE4\xBD\xA0\xE5\xA5\xBD\xE4\xB8\x96");
  const std::string six_zh = zh + "\xE5\x91\x80\xE5\x93\x88";  // 6 chars
  EXPECT_EQ(article::truncate_utf8_chars_ellipsis(six_zh, 5), "\xE4\xBD\xA0\xE5\xA5\xBD...");
}

TEST(ArticleExtractorTest, StripAndExtractReadableArticle) {
  const std::string html = R"(
    <!doctype html>
    <html>
      <head><title>Ignored Head</title><style>.x{color:red}</style></head>
      <body>
        <header><nav><a href="/">Home</a> <a href="/about">About</a></nav></header>
        <aside>Sidebar advertisement text that should be stripped.</aside>
        <main>
          <article>
            <h1>Deep Dive into C++26 &amp; Boost.Asio</h1>
            <p>First paragraph with <b>bold</b> text and entities: &lt;tag&gt;, &#39;quotes&#39;, &#x2192; arrow.</p>
            <p>Second paragraph has enough body length so the extractor prefers the article tag over the outer body chrome and navigation menus.</p>
            <script>console.log("secret script noise");</script>
          </article>
        </main>
        <footer>Copyright 2026 Noise Footer</footer>
      </body>
    </html>
  )";

  const std::string text = article::extract_readable_article(html, 4000);
  EXPECT_NE(text.find("Deep Dive into C++26 & Boost.Asio"), std::string::npos);
  EXPECT_NE(text.find("<tag>, 'quotes', \xE2\x86\x92 arrow."), std::string::npos);
  EXPECT_EQ(text.find("secret script noise"), std::string::npos);
  EXPECT_EQ(text.find("Sidebar advertisement"), std::string::npos);
  EXPECT_EQ(text.find("Copyright 2026 Noise Footer"), std::string::npos);
  EXPECT_EQ(text.find("Ignored Head"), std::string::npos);
}

TEST(ArticleFetcherTest, FetchesWithAllowlistAndBlocksSsrfByDefault) {
  boost::asio::io_context ioc;
  http::Router router;
  router.add("GET", "/post", [](http::Request&) -> boost::asio::awaitable<http::Response> {
    http::Response resp;
    resp.status = 200;
    resp.content_type = "text/html; charset=utf-8";
    resp.body = "<html><body><nav>Menu</nav><article><p>Fetched full article body from local test server with enough characters to exceed the article threshold cleanly.</p></article></body></html>";
    co_return resp;
  });

  http::ServerOptions sopts;
  sopts.bind = "127.0.0.1";
  sopts.port = 0;
  http::HttpServer server(ioc, sopts, std::move(router));
  ASSERT_TRUE(server.start().has_value());
  const std::string url = "http://127.0.0.1:" + std::to_string(server.bound_port()) + "/post";

  auto client = std::make_shared<http::HttpClient>();

  // 1. Default fetcher blocks loopback (SSRF defense)
  article::ArticleFetcher strict_fetcher(client, {});
  auto blocked_fut = boost::asio::co_spawn(ioc, strict_fetcher.fetch(url), boost::asio::use_future);

  // 2. Allowlisted loopback fetcher succeeds and extracts article
  auto cidr = net::parse_cidr("127.0.0.0/8");
  ASSERT_TRUE(cidr.has_value());
  article::ArticleFetcher allowed_fetcher(client, {*cidr});
  auto ok_fut = boost::asio::co_spawn(ioc, allowed_fetcher.fetch(url), boost::asio::use_future);

  // Stop server once both futures complete
  boost::asio::co_spawn(
      ioc,
      [&]() -> boost::asio::awaitable<void> {
        co_return;
      },
      boost::asio::detached);

  std::jthread runner([&] { ioc.run(); });
  auto blocked_res = blocked_fut.get();
  auto ok_res = ok_fut.get();
  server.stop();
  ioc.stop();
  runner.join();

  ASSERT_FALSE(blocked_res.has_value());
  EXPECT_EQ(blocked_res.error().code, ErrorCode::SsrfBlocked);

  ASSERT_TRUE(ok_res.has_value()) << ok_res.error().message;
  EXPECT_NE(ok_res->find("Fetched full article body"), std::string::npos);
  EXPECT_EQ(ok_res->find("Menu"), std::string::npos);
}

TEST(DslValidationTest, StaticChecksCatchErrorsAndWarnings) {
  auto transport = std::make_shared<MockLlmTransport>();
  auto llm = std::make_shared<llm_svc::LlmService>(make_test_llm_config(), nullptr, transport);
  dsl::DslEngine engine(llm, nullptr);

  // Valid rules with warning on llm_match inside filter_expr
  {
    dsl::RuleSet rules;
    rules.filter_expr = R"(has_tag("c++") and llm_match("is_release", title))";
    rules.title_expr = R"(`[${feed.title}] ${title.trim()}`)";
    rules.description_expr = R"(llm_abstract_with("zh_brief", title, try_fetch_article() ?? plain_content))";

    auto v = engine.validate(rules);
    EXPECT_TRUE(v.valid);
    ASSERT_EQ(v.issues.size(), 1U);
    EXPECT_EQ(v.issues[0].field, "filter_expr");
    EXPECT_EQ(v.issues[0].severity, "warning");
  }

  // Syntax error, unknown field, bare root ident, invalid regex, wrong preset mode
  {
    dsl::RuleSet rules;
    rules.filter_expr = R"(matches(article.nonexistent, "[unclosed") or llm_match("zh_brief", title))";
    rules.title_expr = R"(article == "x")";
    rules.description_expr = R"(unknown_fn(title) + missing_var)";

    auto v = engine.validate(rules);
    EXPECT_FALSE(v.valid);
    // Expect multiple errors across all three fields
    int err_count = 0;
    bool saw_bad_regex = false;
    bool saw_bad_preset = false;
    bool saw_bare_article = false;
    bool saw_unknown_fn = false;
    for (const auto& iss : v.issues) {
      if (iss.severity == "error") ++err_count;
      if (iss.message.find("invalid regex") != std::string::npos) saw_bad_regex = true;
      if (iss.message.find("incompatible LLM preset") != std::string::npos) saw_bad_preset = true;
      if (iss.field == "title_expr" && iss.message.find("article") != std::string::npos) saw_bare_article = true;
      if (iss.message.find("unknown function 'unknown_fn'") != std::string::npos) saw_unknown_fn = true;
    }
    EXPECT_GE(err_count, 5);
    EXPECT_TRUE(saw_bad_regex);
    EXPECT_TRUE(saw_bad_preset);
    EXPECT_TRUE(saw_bare_article);
    EXPECT_TRUE(saw_unknown_fn);
  }
}

TEST(DslEvaluationTest, OperatorsTemplatesMethodsAndShortCircuit) {
  boost::asio::io_context ioc;
  auto transport = std::make_shared<MockLlmTransport>();
  auto llm = std::make_shared<llm_svc::LlmService>(make_test_llm_config(), nullptr, transport);
  dsl::DslEngine engine(llm, nullptr);
  const auto art = make_sample_article();

  // 1. Blank expressions use defaults (and auto-truncate long summaries to 500 UTF-8 chars)
  {
    auto r = run_coro(ioc, engine.evaluate(dsl::RuleSet{}, art));
    ASSERT_TRUE(r.has_value());
    EXPECT_TRUE(r->matched);
    EXPECT_EQ(r->title, art.title);
    EXPECT_EQ(r->description, art.summary);

    // 520 Chinese chars (1560 bytes) -> truncated to 497 Chinese chars + "..."
    dsl::ArticleInput long_art = art;
    long_art.summary.clear();
    for (int i = 0; i < 520; ++i) long_art.summary += "\xE7\x8C\xAB";  // "猫"
    auto r_long = run_coro(ioc, engine.evaluate(dsl::RuleSet{}, long_art));
    ASSERT_TRUE(r_long.has_value());
    EXPECT_EQ(r_long->description.size(), 497U * 3U + 3U);
    EXPECT_TRUE(r_long->description.ends_with("..."));

    // Explicit truncate(summary, 500) counts UTF-8 characters (not bytes)
    dsl::ArticleInput exact_art = art;
    exact_art.summary.clear();
    for (int i = 0; i < 500; ++i) exact_art.summary += "\xE7\x8C\xAB";
    dsl::RuleSet trunc_rules;
    trunc_rules.description_expr = "truncate(summary, 500)";
    auto r_exact = run_coro(ioc, engine.evaluate(trunc_rules, exact_art));
    ASSERT_TRUE(r_exact.has_value());
    EXPECT_EQ(r_exact->description, exact_art.summary);
  }

  // 2. Method syntax, template strings, negative indexing, ternary, in / not in, coalesce
  {
    dsl::RuleSet rules;
    rules.filter_expr = R"(("C++" in tags) and ("Ad" not in tags) and title.icontains("gcc") and matches(title, "(?i)c\\+\\+26") and article.word_count >= 5)";
    rules.title_expr = R"(`[${feed.title}] ${replace(title, "Support", "Edition")} (${tags[-1]})`)";
    rules.description_expr = R"(("" ?? null ?? join(authors, " & ")) + ": " + truncate(plain_content, 20))";

    auto r = run_coro(ioc, engine.evaluate(rules, art));
    ASSERT_TRUE(r.has_value()) << r.error().message;
    EXPECT_TRUE(r->matched);
    EXPECT_EQ(r->title, "[Compiler News] GCC 16 Released with Full C++26 Edition (Release)");
    EXPECT_EQ(r->description, "Alice & Bob: GCC 16 ships with...");
  }

  // 3. Short-circuit prevents LLM invocation when left side of `and` is false or filter fails
  {
    dsl::RuleSet rules;
    rules.filter_expr = R"(has_tag("nonexistent") and llm_match("is_release", title))";
    rules.title_expr = R"(llm_abstract(title))";
    rules.description_expr = R"(llm_abstract(plain_content))";

    auto r = run_coro(ioc, engine.evaluate(rules, art));
    ASSERT_TRUE(r.has_value()) << r.error().message;
    EXPECT_FALSE(r->matched);
    EXPECT_EQ(r->llm_calls, 0);
    EXPECT_EQ(transport->call_count.load(), 0);
  }

  // 4. Catastrophic backtracking regex hits PCRE2 safety match limit cleanly
  {
    dsl::ArticleInput redos_art = art;
    redos_art.title = std::string(40, 'a') + "bc";
    dsl::RuleSet rules;
    rules.filter_expr = R"(matches(title, "^(a+)+b$"))";

    auto r = run_coro(ioc, engine.evaluate(rules, redos_art));
    ASSERT_FALSE(r.has_value());
    EXPECT_EQ(r.error().code, ErrorCode::DslRuntimeError);
  }
}

TEST(DslLlmIntegrationTest, MemoizationQuotasDryRunReloadAndRedaction) {
  boost::asio::io_context ioc;
  const auto tmp_db = std::filesystem::temp_directory_path() / "rsscat_test_dsl_llm.db";
  std::filesystem::remove(tmp_db);
  std::filesystem::remove(tmp_db.string() + "-wal");
  std::filesystem::remove(tmp_db.string() + "-shm");

  auto db_res = db::Database::open(tmp_db.string());
  ASSERT_TRUE(db_res.has_value()) << db_res.error().message;
  auto database = *db_res;

  // Create a user so FK constraints on llm_usage pass
  auto user = database->sync([](db::Repository& repo) {
    return repo.upsert_oauth_user("https://idp.test", "sub-llm-1", "llm@example.com", "LLM User", "", false, 1000);
  });
  ASSERT_TRUE(user.has_value());

  auto transport = std::make_shared<MockLlmTransport>();
  transport->responder = [](const llm::http_request& req) -> std::string {
    if (req.body.find("Reply true or false.") != std::string::npos) {
      return "true";
    }
    if (req.body.find("Chinese") != std::string::npos) {
      return "GCC 16 发布中文摘要";
    }
    return "Concise GCC 16 summary.";
  };

  auto llm = std::make_shared<llm_svc::LlmService>(make_test_llm_config(), database, transport);
  dsl::DslEngine engine(llm, nullptr);
  const auto art = make_sample_article();

  // Check API key is NEVER exposed in metadata JSON
  const std::string meta_dump = llm->presets_metadata_json(true).dump();
  EXPECT_EQ(meta_dump.find("sk-super-secret"), std::string::npos);
  EXPECT_NE(meta_dump.find("\"has_api_key\":true"), std::string::npos);

  // 1. Dry-run mode skips real HTTP transport
  {
    dsl::RuleSet rules;
    rules.filter_expr = R"(llm_match("is_release", title))";
    rules.description_expr = R"(llm_abstract(title, plain_content))";
    dsl::EvalOptions opts;
    opts.user_id = user->id;
    opts.dry_run_llm = true;

    auto r = run_coro(ioc, engine.evaluate(rules, art, opts));
    ASSERT_TRUE(r.has_value()) << r.error().message;
    EXPECT_TRUE(r->matched);
    EXPECT_NE(r->description.find("[dry-run llm:default]"), std::string::npos);
    EXPECT_EQ(transport->call_count.load(), 0);
  }

  // 2. Real call + per-article memoization (same llm_abstract(title) called in title_expr & description_expr)
  {
    dsl::RuleSet rules;
    rules.filter_expr = R"(llm_match("is_release", title))";
    rules.title_expr = R"(llm_abstract(title))";
    rules.description_expr = R"(llm_abstract(title) + " | " + (try_fetch_article() ?? "fallback"))";
    dsl::EvalOptions opts;
    opts.user_id = user->id;

    auto r = run_coro(ioc, engine.evaluate(rules, art, opts));
    ASSERT_TRUE(r.has_value()) << r.error().message;
    EXPECT_TRUE(r->matched);
    EXPECT_EQ(r->title, "Concise GCC 16 summary.");
    EXPECT_EQ(r->description, "Concise GCC 16 summary. | fallback");
    // Only 2 real LLM calls: 1 for llm_match, 1 for memoized llm_abstract(title)
    EXPECT_EQ(r->llm_calls, 2);
    EXPECT_EQ(transport->call_count.load(), 2);
  }

  // 3. Per-article call cap (max_calls_per_article == 2) blocks a 3rd distinct LLM call
  {
    dsl::RuleSet rules;
    rules.filter_expr = R"(llm_match("is_release", title))";
    rules.title_expr = R"(llm_abstract(title))";
    rules.description_expr = R"(llm_abstract_with("zh_brief", plain_content))";
    dsl::EvalOptions opts;
    opts.user_id = user->id;

    auto r = run_coro(ioc, engine.evaluate(rules, art, opts));
    ASSERT_FALSE(r.has_value());
    EXPECT_EQ(r.error().code, ErrorCode::RateLimited);
  }

  // 4. Atomic hot reload adds a new preset & reduces hourly quota to test quota enforcement
  {
    auto next_cfg = make_test_llm_config();
    next_cfg.max_calls_per_user_per_hour = 4;  // We already recorded 4 calls above!
    config::LlmPresetConfig p_new = next_cfg.presets.at("default");
    p_new.name = "brand_new";
    p_new.description = "Hot reloaded preset";
    next_cfg.presets.emplace("brand_new", p_new);

    ASSERT_TRUE(llm->reload(next_cfg).has_value());
    EXPECT_TRUE(llm->has_preset("brand_new", config::LlmPresetMode::Text));

    dsl::RuleSet rules;
    rules.description_expr = R"(llm_abstract_with("brand_new", title))";
    dsl::EvalOptions opts;
    opts.user_id = user->id;

    auto r = run_coro(ioc, engine.evaluate(rules, art, opts));
    ASSERT_FALSE(r.has_value());
    EXPECT_EQ(r.error().code, ErrorCode::RateLimited);
  }

  database->shutdown();
  std::filesystem::remove(tmp_db);
  std::filesystem::remove(tmp_db.string() + "-wal");
  std::filesystem::remove(tmp_db.string() + "-shm");
}

TEST(DslCustomNamespaceTest, CoversAllSixXmlFormsAttrBoolAliasAndMapOperations) {
  boost::asio::io_context ioc;
  dsl::DslEngine engine(nullptr, nullptr);

  const std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<rss version="2.0" xmlns:x="https://alice.blog/ns" xmlns:dc="http://purl.org/dc/elements/1.1/">
  <channel x:tier="team">
    <title>Alice Blog</title>
    <link>https://alice.blog/</link>
    <description>Notes</description>
    <item x:skip-push="true" skip-push="false" x:topic="life">
      <title>F1 F2 F4 F5 F6 Post</title>
      <link>https://alice.blog/p1</link>
      <x:audience>public</x:audience>
      <x:audience>team</x:audience>
      <x:flag/>
      <x:meta skip-push="yes" level="draft"/>
    </item>
    <item x:skip-push="false">
      <title>Normal Post</title>
      <link>https://alice.blog/p2</link>
    </item>
    <item>
      <title>Flag Post</title>
      <link>https://alice.blog/p3</link>
      <x:skip-push/>
    </item>
    <item custom:skip-push="1">
      <title>Undeclared Prefix Post</title>
      <link>https://alice.blog/p4</link>
    </item>
  </channel>
</rss>)";

  librss::ParseOptions popts{};
  popts.mode = librss::ParseMode::Lenient;
  auto parsed = librss::parse(xml, popts);
  ASSERT_TRUE(parsed.has_value()) << librss::format_error(parsed.error());
  ASSERT_EQ(parsed->items.size(), 4U);

  const std::map<std::string, std::string> alias_cfg = {{"my", "https://alice.blog/ns"}};
  const auto a0 = dsl::ArticleInput::from_librss(parsed->items[0], *parsed, "https://alice.blog/rss.xml", alias_cfg);
  const auto a1 = dsl::ArticleInput::from_librss(parsed->items[1], *parsed, "https://alice.blog/rss.xml", alias_cfg);
  const auto a2 = dsl::ArticleInput::from_librss(parsed->items[2], *parsed, "https://alice.blog/rss.xml", alias_cfg);
  const auto a3 = dsl::ArticleInput::from_librss(parsed->items[3], *parsed, "https://alice.blog/rss.xml", alias_cfg);

  // Standard namespaces like dc are filtered from feed_namespaces
  EXPECT_FALSE(a0.feed_namespaces.contains("dc"));
  EXPECT_EQ(a0.feed_namespaces.at("x"), "https://alice.blog/ns");

  // Alias remapping, Clark notation, nested attr@ syntax, attr_list, feed_attr, Map indexing, method chaining
  {
    dsl::RuleSet rules;
    rules.filter_expr =
        R"(attr_bool("my:skip-push") and attr_bool("my", "skip-push") and not attr_bool("skip-push") and has_attr("my:flag") and attr_bool("flag") and attr_bool("meta@skip-push") and contains(attr_list("my:audience"), "public") and has_feed_attr("my:tier") and feed_attr("my:tier") == "team" and attrs["my:topic"] == "life" and ("my:topic" in attrs) and contains(attrs, "my:topic") and len(attrs) > 0 and "my:flag".attr_bool())";
    rules.title_expr = R"(attrs["missing"] ?? attr("{https://alice.blog/ns}topic") ?? "none")";
    rules.description_expr = R"(attr("meta@level") ?? "")";

    auto v = engine.validate(rules);
    ASSERT_TRUE(v.valid) << v.to_json().dump();

    auto r = run_coro(ioc, engine.evaluate(rules, a0));
    ASSERT_TRUE(r.has_value()) << r.error().message;
    EXPECT_TRUE(r->matched);
    EXPECT_EQ(r->title, "life");
    EXPECT_EQ(r->description, "draft");
  }

  // attr_bool("skip-push") safety: false/0 -> push, true/""/1 -> skip
  {
    dsl::RuleSet rules;
    rules.filter_expr = R"(not attr_bool("skip-push"))";

    auto r1 = run_coro(ioc, engine.evaluate(rules, a1));
    ASSERT_TRUE(r1.has_value());
    EXPECT_TRUE(r1->matched);  // x:skip-push="false"

    auto r2 = run_coro(ioc, engine.evaluate(rules, a2));
    ASSERT_TRUE(r2.has_value());
    EXPECT_FALSE(r2->matched);  // <x:skip-push/>

    auto r3 = run_coro(ioc, engine.evaluate(rules, a3));
    ASSERT_TRUE(r3.has_value());
    EXPECT_FALSE(r3->matched);  // custom:skip-push="1"
  }

  // custom_attrs_to_json uses configured alias prefix and maps empty flag to "true"
  const auto snap = a2.custom_attrs_to_json();
  ASSERT_TRUE(snap.is_object());
  EXPECT_EQ(snap.value("my:skip-push", ""), "true");

  // Missing attribute returns false for attr_bool and null for attr
  {
    const auto empty_art = make_sample_article();
    dsl::RuleSet rules;
    rules.filter_expr = R"(not attr_bool("skip-push") and not has_attr("skip-push"))";
    rules.title_expr = R"(attr("skip-push") ?? "absent")";
    auto r = run_coro(ioc, engine.evaluate(rules, empty_art));
    ASSERT_TRUE(r.has_value());
    EXPECT_TRUE(r->matched);
    EXPECT_EQ(r->title, "absent");
  }

  // reference_json reflects updated Map-aware contains/len signatures
  {
    const auto ref = engine.reference_json();
    std::string contains_sig;
    std::string len_sig;
    for (const auto& fn : ref.at("functions")) {
      const auto name = fn.value("name", "");
      if (name == "contains") contains_sig = fn.value("signature", "");
      if (name == "len") len_sig = fn.value("signature", "");
    }
    EXPECT_EQ(contains_sig, "contains(text_or_list_or_map, sub)");
    EXPECT_EQ(len_sig, "len(text_or_list_or_map)");
  }
}
