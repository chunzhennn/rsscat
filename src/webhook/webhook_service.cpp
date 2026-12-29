#include <webhook/webhook_service.hpp>

#include <article/article_fetcher.hpp>
#include <common/crypto.hpp>
#include <common/time.hpp>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>

namespace rsscat::webhook {

namespace {

namespace asio = boost::asio;

std::string trim_ws(std::string_view s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
  return std::string(s);
}

std::string to_lower(std::string_view s) {
  std::string out(s);
  std::ranges::transform(out, out.begin(),
                         [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return out;
}

std::string sanitize_header_value(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    if (c == '\r' || c == '\n' || c == '\0') {
      out.push_back(' ');
    } else {
      out.push_back(c);
    }
  }
  return out;
}

std::string join_tags_csv(const std::vector<std::string>& tags) {
  std::string out;
  for (std::size_t i = 0; i < tags.size(); ++i) {
    if (i > 0) out += ",";
    out += tags[i];
  }
  return out;
}

std::optional<std::string> lookup_string_var(std::string_view key, const WebhookPayload& p) {
  if (key == "title") return p.title;
  if (key == "description") return p.description;
  if (key == "link") return p.link;
  if (key == "author") return p.author;
  if (key == "feed_name") return p.feed_name;
  if (key == "feed_url") return p.feed_url;
  if (key == "article_id") return p.article_id;
  if (key == "tags_csv") return join_tags_csv(p.tags);
  if (key == "tags") return join_tags_csv(p.tags);
  if (key == "published_at") return std::to_string(p.published_at);
  if (key == "published_at_iso") {
    return p.published_at > 0 ? time_util::format_iso8601_utc(p.published_at) : "";
  }
  if (key == "delivered_at") return std::to_string(p.delivered_at);
  if (key == "delivered_at_iso") {
    return p.delivered_at > 0 ? time_util::format_iso8601_utc(p.delivered_at) : "";
  }
  if (key == "custom_attributes_json" || key == "attrs_json") {
    return nlohmann::json(p.custom_attributes).dump();
  }
  if (key.starts_with("attr:")) {
    const std::string_view attr_key = key.substr(5);
    if (auto it = p.custom_attributes.find(std::string(attr_key));
        it != p.custom_attributes.end()) {
      return it->second;
    }
    if (attr_key.find(':') == std::string_view::npos) {
      const std::string suffix = ":" + std::string(attr_key);
      for (const auto& [k, v] : p.custom_attributes) {
        if (k.ends_with(suffix)) return v;
      }
    }
    return std::string{};
  }
  return std::nullopt;
}

std::optional<std::string> lookup_json_literal(std::string_view raw_key, const WebhookPayload& p) {
  std::string_view key = raw_key;
  if (!key.empty() && key[0] == '$') key.remove_prefix(1);

  if (key == "tags") {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& t : p.tags) arr.push_back(t);
    return arr.dump();
  }
  if (key == "custom_attributes" || key == "attrs") {
    return nlohmann::json(p.custom_attributes).dump();
  }
  if (key == "published_at") return std::to_string(p.published_at);
  if (key == "delivered_at") return std::to_string(p.delivered_at);
  if (auto s = lookup_string_var(key, p)) {
    return nlohmann::json(*s).dump();
  }
  return std::nullopt;
}

std::string json_escape_inner(std::string_view value) {
  const std::string dumped = nlohmann::json(std::string(value)).dump();
  if (dumped.size() >= 2 && dumped.front() == '"' && dumped.back() == '"') {
    return dumped.substr(1, dumped.size() - 2);
  }
  return dumped;
}

std::string substitute_plain(std::string_view input, const WebhookPayload& p) {
  std::string out;
  out.reserve(input.size() + 64);
  std::size_t i = 0;
  while (i < input.size()) {
    if (i + 1 < input.size() && input[i] == '{' && input[i + 1] == '{') {
      const auto end = input.find("}}", i + 2);
      if (end != std::string_view::npos) {
        std::string_view key = input.substr(i + 2, end - (i + 2));
        while (!key.empty() && std::isspace(static_cast<unsigned char>(key.front())))
          key.remove_prefix(1);
        while (!key.empty() && std::isspace(static_cast<unsigned char>(key.back())))
          key.remove_suffix(1);
        if (!key.empty() && key[0] == '$') key.remove_prefix(1);
        if (auto val = lookup_string_var(key, p)) {
          out += *val;
          i = end + 2;
          continue;
        }
      }
    }
    out.push_back(input[i++]);
  }
  return out;
}

bool is_forbidden_custom_header(std::string_view lower_name) noexcept {
  return lower_name == "host" || lower_name == "content-length" ||
         lower_name == "transfer-encoding" || lower_name == "connection" ||
         lower_name == "x-rsscat-signature" || lower_name == "x-rsscat-timestamp" ||
         lower_name == "x-rsscat-delivery-id" || lower_name == "x-rsscat-event";
}

bool is_valid_header_name(std::string_view name) noexcept {
  if (name.empty() || name.size() > 128) return false;
  for (char c : name) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (u <= 32 || u >= 127 || c == ':') return false;
  }
  return true;
}

std::int64_t retry_backoff_seconds(int attempt_number) noexcept {
  static constexpr std::array<std::int64_t, 5> kSchedule = {15, 60, 300, 1800, 3600};
  const std::size_t idx =
      static_cast<std::size_t>(std::clamp(attempt_number - 1, 0, static_cast<int>(kSchedule.size()) - 1));
  return kSchedule[idx];
}

}  // namespace

std::string default_body_template() {
  return R"({"event":"article.matched","title":"{{title}}","description":"{{description}}","link":"{{link}}","author":"{{author}}","tags":{{$tags}},"published_at":{{$published_at}},"delivered_at":{{$delivered_at}},"feed":{"name":"{{feed_name}}","url":"{{feed_url}}"}})";
}

nlohmann::json presets_json() {
  return nlohmann::json::array({
      {
          {"id", "libqqbot"},
          {"name", "libqqbot (botd rsscat 插件)"},
          {"http_method", "POST"},
          {"headers", nlohmann::json::object()},
          {"body_template", default_body_template()},
          {"description", "对接 libqqbot botd rsscat_receiver.so 插件（POST /rsscat/webhook），需填写相同的 signing_secret 通过 X-RSSCat-Timestamp / X-RSSCat-Signature HMAC-SHA256 认证。"},
      },
      {
          {"id", "generic"},
          {"name", "Generic JSON Webhook"},
          {"http_method", "POST"},
          {"headers", nlohmann::json::object()},
          {"body_template", default_body_template()},
          {"description", "Standard structured JSON payload with article title, description, link, tags, and feed metadata."},
      },
      {
          {"id", "discord"},
          {"name", "Discord Webhook"},
          {"http_method", "POST"},
          {"headers", nlohmann::json::object()},
          {"body_template", R"({"embeds":[{"title":"{{title}}","description":"{{description}}","url":"{{link}}","footer":{"text":"{{feed_name}}"}}]})"},
          {"description", "Discord channel webhook embed."},
      },
      {
          {"id", "slack"},
          {"name", "Slack Incoming Webhook"},
          {"http_method", "POST"},
          {"headers", nlohmann::json::object()},
          {"body_template", R"({"text":"*<{{link}}|{{title}}>*\n{{description}}"})"},
          {"description", "Slack incoming webhook message with clickable title link."},
      },
      {
          {"id", "feishu"},
          {"name", "Feishu / Lark Bot Webhook"},
          {"http_method", "POST"},
          {"headers", nlohmann::json::object()},
          {"body_template", R"({"msg_type":"post","content":{"post":{"zh_cn":{"title":"{{title}}","content":[[{"tag":"text","text":"{{description}}\n"},{"tag":"a","text":"Read full article","href":"{{link}}"}]]}}}})" },
          {"description", "Feishu / Lark custom group bot rich post message."},
      },
      {
          {"id", "dingtalk"},
          {"name", "DingTalk Robot Webhook"},
          {"http_method", "POST"},
          {"headers", nlohmann::json::object()},
          {"body_template", R"({"msgtype":"markdown","markdown":{"title":"{{title}}","text":"### [{{title}}]({{link}})\n\n{{description}}"}})"},
          {"description", "DingTalk custom robot markdown payload."},
      },
      {
          {"id", "telegram"},
          {"name", "Telegram Bot sendMessage"},
          {"http_method", "POST"},
          {"headers", nlohmann::json::object()},
          {"body_template", R"({"chat_id":"YOUR_CHAT_ID","text":"{{title}}\n\n{{description}}\n\n{{link}}"})"},
          {"description", "Telegram Bot API sendMessage JSON body (set your chat_id and bot URL)."},
      },
      {
          {"id", "ntfy"},
          {"name", "ntfy Push Notification"},
          {"http_method", "POST"},
          {"headers", {{"Title", "{{title}}"}, {"Click", "{{link}}"}, {"Tags", "{{tags_csv}}"}}},
          {"body_template", "{{description}}"},
          {"description", "ntfy.sh plain-text push notification with Title and Click headers."},
      },
  });
}

WebhookPayload sample_payload() {
  WebhookPayload p;
  p.title = "Sample \"RSSCat\" Alert — C++26\nRelease";
  p.description = "This is a test webhook delivery from rsscat.\nEscaping check: \"quotes\", \\backslashes\\, and {{braces}}.";
  p.link = "https://example.com/posts/sample-article";
  p.author = "RSSCat";
  p.feed_name = "Sample Blog";
  p.feed_url = "https://example.com/feed.xml";
  p.article_id = "sample-article-1";
  p.tags = {"test", "rsscat"};
  p.published_at = time_util::now_epoch_sec();
  p.delivered_at = p.published_at;
  return p;
}

Result<RenderedBody> render_webhook_body(std::string_view tmpl, const WebhookPayload& payload) {
  const std::string trimmed = trim_ws(tmpl);
  const std::string effective = trimmed.empty() ? default_body_template() : trimmed;

  const bool expect_json = (!effective.empty() && (effective.front() == '{' || effective.front() == '['));
  if (!expect_json) {
    return RenderedBody{substitute_plain(effective, payload), false};
  }

  std::string out;
  out.reserve(effective.size() + 128);
  bool in_string = false;
  bool escaped = false;
  std::size_t i = 0;

  while (i < effective.size()) {
    const char c = effective[i];
    if (in_string) {
      if (escaped) {
        out.push_back(c);
        escaped = false;
        ++i;
        continue;
      }
      if (c == '\\') {
        out.push_back(c);
        escaped = true;
        ++i;
        continue;
      }
      if (c == '"') {
        out.push_back(c);
        in_string = false;
        ++i;
        continue;
      }
      if (i + 1 < effective.size() && c == '{' && effective[i + 1] == '{') {
        const auto end = effective.find("}}", i + 2);
        if (end != std::string::npos) {
          std::string_view key = std::string_view(effective).substr(i + 2, end - (i + 2));
          while (!key.empty() && std::isspace(static_cast<unsigned char>(key.front())))
            key.remove_prefix(1);
          while (!key.empty() && std::isspace(static_cast<unsigned char>(key.back())))
            key.remove_suffix(1);
          if (!key.empty() && key[0] == '$') key.remove_prefix(1);
          if (auto val = lookup_string_var(key, payload)) {
            out += json_escape_inner(*val);
            i = end + 2;
            continue;
          }
          return make_error(ErrorCode::ValidationFailed,
                            "unknown webhook template variable '{{" + std::string(key) + "}}'");
        }
      }
      out.push_back(c);
      ++i;
    } else {
      if (c == '"') {
        out.push_back(c);
        in_string = true;
        ++i;
        continue;
      }
      if (i + 1 < effective.size() && c == '{' && effective[i + 1] == '{') {
        const auto end = effective.find("}}", i + 2);
        if (end != std::string::npos) {
          std::string_view key = std::string_view(effective).substr(i + 2, end - (i + 2));
          while (!key.empty() && std::isspace(static_cast<unsigned char>(key.front())))
            key.remove_prefix(1);
          while (!key.empty() && std::isspace(static_cast<unsigned char>(key.back())))
            key.remove_suffix(1);
          if (auto jlit = lookup_json_literal(key, payload)) {
            out += *jlit;
            i = end + 2;
            continue;
          }
          return make_error(ErrorCode::ValidationFailed,
                            "unknown webhook template variable '{{" + std::string(key) + "}}'");
        }
      }
      out.push_back(c);
      ++i;
    }
  }

  auto parsed = nlohmann::json::parse(out, nullptr, false);
  if (parsed.is_discarded()) {
    return make_error(ErrorCode::ValidationFailed,
                      "rendered webhook body_template is not valid JSON");
  }
  return RenderedBody{std::move(out), true};
}

Result<std::vector<std::pair<std::string, std::string>>> render_webhook_headers(
    std::string_view headers_json, const WebhookPayload& payload, bool body_is_json) {
  std::vector<std::pair<std::string, std::string>> headers;
  bool has_content_type = false;

  const std::string trimmed = trim_ws(headers_json);
  if (!trimmed.empty() && trimmed != "{}") {
    auto parsed = nlohmann::json::parse(trimmed, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
      return make_error(ErrorCode::ValidationFailed, "webhook headers must be a JSON object");
    }
    for (auto it = parsed.begin(); it != parsed.end(); ++it) {
      const std::string& name = it.key();
      if (!is_valid_header_name(name)) {
        return make_error(ErrorCode::ValidationFailed, "invalid HTTP header name: " + name);
      }
      const std::string lower = to_lower(name);
      if (is_forbidden_custom_header(lower)) {
        return make_error(ErrorCode::ValidationFailed, "header '" + name + "' cannot be overridden");
      }
      if (!it.value().is_string()) {
        return make_error(ErrorCode::ValidationFailed,
                          "header '" + name + "' value must be a string");
      }
      if (lower == "content-type") {
        has_content_type = true;
      }
      const std::string val = sanitize_header_value(substitute_plain(it.value().get<std::string>(), payload));
      headers.emplace_back(name, val);
    }
  }

  if (!has_content_type) {
    headers.emplace_back("Content-Type",
                         body_is_json ? "application/json; charset=utf-8" : "text/plain; charset=utf-8");
  }
  return headers;
}

Result<void> validate_webhook(const db::Webhook& wh) {
  if (trim_ws(wh.name).empty()) {
    return make_error(ErrorCode::ValidationFailed, "webhook name is required");
  }
  if (wh.name.size() > 120) {
    return make_error(ErrorCode::ValidationFailed, "webhook name is too long (max 120 chars)");
  }
  auto parsed_url = net::parse_http_url(wh.url);
  if (!parsed_url) {
    return make_error(ErrorCode::ValidationFailed, "invalid webhook URL: " + parsed_url.error().message);
  }
  if (wh.http_method != "POST" && wh.http_method != "PUT" && wh.http_method != "PATCH") {
    return make_error(ErrorCode::ValidationFailed, "webhook http_method must be POST, PUT, or PATCH");
  }
  if (wh.timeout_ms < 1000 || wh.timeout_ms > 60000) {
    return make_error(ErrorCode::ValidationFailed, "webhook timeout_ms must be between 1000 and 60000");
  }
  if (wh.body_template.size() > 65536) {
    return make_error(ErrorCode::ValidationFailed, "webhook body_template exceeds 64 KiB");
  }

  const auto sample = sample_payload();
  auto body = render_webhook_body(wh.body_template, sample);
  if (!body) return std::unexpected(body.error());

  auto hdrs = render_webhook_headers(wh.headers_json, sample, body->is_json);
  if (!hdrs) return std::unexpected(hdrs.error());

  return {};
}

Result<db::Delivery> build_delivery_record(const db::Webhook& wh, std::int64_t feed_id,
                                           const WebhookPayload& payload, std::int64_t now) {
  auto body = render_webhook_body(wh.body_template, payload);
  if (!body) return std::unexpected(body.error());

  auto hdrs = render_webhook_headers(wh.headers_json, payload, body->is_json);
  if (!hdrs) return std::unexpected(hdrs.error());

  nlohmann::json hdr_obj = nlohmann::json::object();
  for (const auto& [k, v] : *hdrs) {
    hdr_obj[k] = v;
  }

  db::Delivery d;
  d.user_id = wh.user_id;
  d.feed_id = feed_id;
  d.webhook_id = wh.id;
  d.target_url = wh.url;
  d.http_method = wh.http_method;
  d.request_headers_json = hdr_obj.dump();
  d.request_body = std::move(body->body);
  d.signing_secret = wh.signing_secret;
  d.timeout_ms = wh.timeout_ms;
  d.status = "pending";
  d.attempt_count = 0;
  d.max_attempts = 5;
  d.next_attempt_at = now;
  d.created_at = now;
  return d;
}

std::string compute_signature_header(std::string_view secret, std::string_view timestamp,
                                     std::string_view body) {
  std::string msg;
  msg.reserve(timestamp.size() + 1 + body.size());
  msg.append(timestamp);
  msg.push_back('.');
  msg.append(body);
  return "sha256=" + crypto::hmac_sha256_hex(secret, msg);
}

DeliveryWorker::DeliveryWorker(asio::io_context& io, std::shared_ptr<db::Database> db,
                               std::shared_ptr<http::HttpClient> http_client,
                               std::vector<net::CidrBlock> allow_cidrs,
                               std::uint32_t max_concurrency)
    : io_(io),
      db_(std::move(db)),
      http_(std::move(http_client)),
      allow_cidrs_(std::move(allow_cidrs)),
      sem_(max_concurrency),
      wake_timer_(io) {}

void DeliveryWorker::start() {
  bool expected = false;
  if (!started_.compare_exchange_strong(expected, true)) return;
  stopping_.store(false);
  auto self = shared_from_this();
  asio::co_spawn(io_, [self]() -> asio::awaitable<void> { co_await self->run_loop(); }, asio::detached);
}

void DeliveryWorker::stop() {
  stopping_.store(true);
  wake_timer_.cancel();
}

void DeliveryWorker::notify() {
  wake_timer_.cancel();
}

asio::awaitable<Result<TestDeliveryResult>> DeliveryWorker::send_test(const db::Webhook& wh) const {
  if (auto v = validate_webhook(wh); !v) {
    co_return std::unexpected(v.error());
  }

  const auto sample = sample_payload();
  auto body = render_webhook_body(wh.body_template, sample);
  if (!body) co_return std::unexpected(body.error());

  auto hdrs = render_webhook_headers(wh.headers_json, sample, body->is_json);
  if (!hdrs) co_return std::unexpected(hdrs.error());

  http::ClientRequest req;
  req.method = wh.http_method;
  req.url = wh.url;
  req.headers = std::move(*hdrs);
  req.headers.emplace_back("X-RSSCat-Event", "webhook.test");
  req.headers.emplace_back("X-RSSCat-Delivery-Id", "test");
  if (!wh.signing_secret.empty()) {
    const std::string ts = std::to_string(time_util::now_epoch_sec());
    req.headers.emplace_back("X-RSSCat-Timestamp", ts);
    req.headers.emplace_back("X-RSSCat-Signature",
                             compute_signature_header(wh.signing_secret, ts, body->body));
  }
  req.body = std::move(body->body);
  req.timeout_ms = wh.timeout_ms;
  req.max_response_bytes = 64U * 1024U;
  req.max_redirects = 0;
  req.ssrf_check = true;
  req.allow_cidrs = allow_cidrs_;
  req.accept_gzip = false;

  const auto t0 = time_util::now_epoch_ms();
  auto resp = co_await http_->send(std::move(req));
  const auto elapsed = std::max<std::int64_t>(0, time_util::now_epoch_ms() - t0);

  TestDeliveryResult out;
  out.latency_ms = elapsed;
  if (!resp) {
    out.ok = false;
    out.error = resp.error().message;
    co_return out;
  }

  out.http_status = resp->status;
  out.ok = (resp->status >= 200 && resp->status < 300);
  out.response_snippet = article::truncate_utf8(resp->body, 512);
  if (!out.ok) {
    out.error = "webhook endpoint returned HTTP " + std::to_string(resp->status);
  }
  co_return out;
}

asio::awaitable<void> DeliveryWorker::process_delivery(db::Delivery d) {
  auto permit = co_await sem_.acquire();

  http::ClientRequest req;
  req.method = d.http_method;
  req.url = d.target_url;
  req.body = d.request_body;
  req.timeout_ms = d.timeout_ms;
  req.max_response_bytes = 64U * 1024U;
  req.max_redirects = 0;
  req.ssrf_check = true;
  req.allow_cidrs = allow_cidrs_;
  req.accept_gzip = false;

  auto parsed_hdrs = nlohmann::json::parse(d.request_headers_json, nullptr, false);
  if (parsed_hdrs.is_object()) {
    for (auto it = parsed_hdrs.begin(); it != parsed_hdrs.end(); ++it) {
      if (it.value().is_string()) {
        req.headers.emplace_back(it.key(), it.value().get<std::string>());
      }
    }
  }
  req.headers.emplace_back("X-RSSCat-Event", "article.matched");
  req.headers.emplace_back("X-RSSCat-Delivery-Id", std::to_string(d.id));
  if (!d.signing_secret.empty()) {
    const std::string ts = std::to_string(time_util::now_epoch_sec());
    req.headers.emplace_back("X-RSSCat-Timestamp", ts);
    req.headers.emplace_back("X-RSSCat-Signature",
                             compute_signature_header(d.signing_secret, ts, d.request_body));
  }

  auto resp = co_await http_->send(std::move(req));
  permit.release();

  const auto now = time_util::now_epoch_sec();
  const int next_attempt_num = d.attempt_count + 1;

  if (resp && resp->status >= 200 && resp->status < 300) {
    auto r = co_await db_->exec([id = d.id, st = resp->status, now](db::Repository& repo) {
      return repo.mark_delivery_succeeded(id, st, now);
    });
    if (!r) {
      spdlog::warn("Failed to mark delivery {} succeeded: {}", d.id, r.error().message);
    }
    co_return;
  }

  std::optional<int> status_code;
  std::string err_msg;
  bool permanent = false;

  if (!resp) {
    err_msg = resp.error().message;
    if (resp.error().code == ErrorCode::SsrfBlocked ||
        resp.error().code == ErrorCode::InvalidArgument) {
      permanent = true;
    }
  } else {
    status_code = resp->status;
    err_msg = "HTTP " + std::to_string(resp->status);
    if (!resp->body.empty()) {
      err_msg += ": " + article::truncate_utf8(resp->body, 256);
    }
    const bool retryable_http =
        (resp->status == 408 || resp->status == 429 || resp->status >= 500);
    if (!retryable_http) {
      permanent = true;
    }
  }

  if (next_attempt_num >= d.max_attempts) {
    permanent = true;
  }

  std::optional<std::int64_t> next_at;
  if (!permanent) {
    next_at = now + retry_backoff_seconds(next_attempt_num);
  }

  auto r = co_await db_->exec(
      [id = d.id, status_code, err_msg, next_at, permanent, now](db::Repository& repo) {
        return repo.mark_delivery_attempt_failed(id, status_code, err_msg, next_at, permanent, now);
      });
  if (!r) {
    spdlog::warn("Failed to update failed delivery {}: {}", d.id, r.error().message);
  }
}

asio::awaitable<void> DeliveryWorker::run_loop() {
  while (!stopping_.load()) {
    const auto now = time_util::now_epoch_sec();
    auto due = co_await db_->exec([now](db::Repository& repo) {
      return repo.list_due_deliveries(now, 16);
    });

    if (due && !due->empty()) {
      for (auto& d : *due) {
        {
          std::lock_guard lock(inflight_mu_);
          if (inflight_.contains(d.id)) continue;
          inflight_.insert(d.id);
        }
        auto self = shared_from_this();
        const std::int64_t id = d.id;
        asio::co_spawn(
            io_,
            [self, delivery = std::move(d), id]() mutable -> asio::awaitable<void> {
              co_await self->process_delivery(std::move(delivery));
              std::lock_guard lock(self->inflight_mu_);
              self->inflight_.erase(id);
            },
            asio::detached);
      }
    }

    if (stopping_.load()) break;

    boost::system::error_code ec;
    wake_timer_.expires_after(std::chrono::milliseconds(500));
    co_await wake_timer_.async_wait(asio::redirect_error(asio::use_awaitable, ec));
  }
}

}  // namespace rsscat::webhook
