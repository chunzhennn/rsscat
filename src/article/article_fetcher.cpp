#include <article/article_fetcher.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdint>

namespace rsscat::article {

namespace {

bool iequals(std::string_view a, std::string_view b) noexcept {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) !=
        std::tolower(static_cast<unsigned char>(b[i]))) {
      return false;
    }
  }
  return true;
}

bool istarts_with(std::string_view s, std::string_view prefix) noexcept {
  return s.size() >= prefix.size() && iequals(s.substr(0, prefix.size()), prefix);
}

void append_utf8(std::string& out, std::uint32_t cp) {
  if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
    return;
  }
  if (cp <= 0x7F) {
    out.push_back(static_cast<char>(cp));
  } else if (cp <= 0x7FF) {
    out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp <= 0xFFFF) {
    out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

std::string decode_entities(std::string_view input) {
  std::string out;
  out.reserve(input.size());
  for (std::size_t i = 0; i < input.size(); ++i) {
    if (input[i] != '&') {
      out.push_back(input[i]);
      continue;
    }
    const auto semi = input.find(';', i + 1);
    if (semi == std::string_view::npos || semi - i > 12) {
      out.push_back('&');
      continue;
    }
    const auto ent = input.substr(i + 1, semi - i - 1);
    bool decoded = true;
    if (ent == "amp") out.push_back('&');
    else if (ent == "lt") out.push_back('<');
    else if (ent == "gt") out.push_back('>');
    else if (ent == "quot") out.push_back('"');
    else if (ent == "apos" || ent == "#39") out.push_back('\'');
    else if (ent == "nbsp") out.push_back(' ');
    else if (ent == "ndash") out += "-";
    else if (ent == "mdash") out += "-";
    else if (ent == "hellip") out += "...";
    else if (ent == "lsquo" || ent == "rsquo") out.push_back('\'');
    else if (ent == "ldquo" || ent == "rdquo") out.push_back('"');
    else if (ent == "copy") out += "(c)";
    else if (!ent.empty() && ent[0] == '#') {
      std::uint32_t cp = 0;
      std::string_view num = ent.substr(1);
      int base = 10;
      if (!num.empty() && (num[0] == 'x' || num[0] == 'X')) {
        base = 16;
        num.remove_prefix(1);
      }
      auto [ptr, ec] = std::from_chars(num.data(), num.data() + num.size(), cp, base);
      if (ec == std::errc{} && ptr == num.data() + num.size()) {
        append_utf8(out, cp);
      } else {
        decoded = false;
      }
    } else {
      decoded = false;
    }

    if (decoded) {
      i = semi;
    } else {
      out.push_back('&');
    }
  }
  return out;
}

bool is_skip_container_tag(std::string_view tag, bool strip_chrome) noexcept {
  if (iequals(tag, "script") || iequals(tag, "style") || iequals(tag, "noscript") ||
      iequals(tag, "svg") || iequals(tag, "template") || iequals(tag, "iframe") ||
      iequals(tag, "head")) {
    return true;
  }
  if (strip_chrome) {
    if (iequals(tag, "nav") || iequals(tag, "header") || iequals(tag, "footer") ||
        iequals(tag, "aside") || iequals(tag, "form") || iequals(tag, "button")) {
      return true;
    }
  }
  return false;
}

bool is_block_tag(std::string_view tag) noexcept {
  return iequals(tag, "p") || iequals(tag, "div") || iequals(tag, "br") || iequals(tag, "li") ||
         iequals(tag, "h1") || iequals(tag, "h2") || iequals(tag, "h3") || iequals(tag, "h4") ||
         iequals(tag, "h5") || iequals(tag, "h6") || iequals(tag, "blockquote") ||
         iequals(tag, "pre") || iequals(tag, "tr") || iequals(tag, "section") ||
         iequals(tag, "article") || iequals(tag, "hr");
}

std::string normalize_whitespace(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  bool prev_space = false;
  int newlines = 0;

  for (char c : text) {
    if (c == '\r') continue;
    if (c == '\n') {
      while (!out.empty() && out.back() == ' ') out.pop_back();
      if (!out.empty() && newlines < 2) {
        out.push_back('\n');
        ++newlines;
      }
      prev_space = false;
    } else if (c == ' ' || c == '\t' || c == '\f' || c == '\v') {
      if (!out.empty() && newlines == 0 && !prev_space) {
        out.push_back(' ');
        prev_space = true;
      }
    } else {
      out.push_back(c);
      prev_space = false;
      newlines = 0;
    }
  }
  while (!out.empty() && (out.back() == ' ' || out.back() == '\n')) {
    out.pop_back();
  }
  return out;
}

std::string strip_html_impl(std::string_view html, bool strip_chrome) {
  std::string raw;
  raw.reserve(html.size() / 2 + 64);

  std::size_t i = 0;
  std::string skip_until_tag;
  int skip_depth = 0;

  while (i < html.size()) {
    if (html[i] != '<') {
      if (skip_depth == 0) {
        raw.push_back(html[i]);
      }
      ++i;
      continue;
    }

    // HTML comment <!-- ... -->
    if (html.substr(i).starts_with("<!--")) {
      const auto end_c = html.find("-->", i + 4);
      i = (end_c == std::string_view::npos) ? html.size() : end_c + 3;
      continue;
    }

    // Find tag end, respecting quotes
    std::size_t j = i + 1;
    char quote = 0;
    while (j < html.size()) {
      if (quote != 0) {
        if (html[j] == quote) quote = 0;
      } else if (html[j] == '"' || html[j] == '\'') {
        quote = html[j];
      } else if (html[j] == '>') {
        break;
      }
      ++j;
    }
    if (j >= html.size()) break;

    std::string_view tag_content = html.substr(i + 1, j - i - 1);
    i = j + 1;

    while (!tag_content.empty() && std::isspace(static_cast<unsigned char>(tag_content.front()))) {
      tag_content.remove_prefix(1);
    }
    if (tag_content.empty() || tag_content[0] == '!' || tag_content[0] == '?') {
      continue;
    }

    const bool closing = tag_content[0] == '/';
    if (closing) tag_content.remove_prefix(1);
    const bool self_closing = !closing && !tag_content.empty() && tag_content.back() == '/';

    std::size_t name_end = 0;
    while (name_end < tag_content.size() &&
           (std::isalnum(static_cast<unsigned char>(tag_content[name_end])) ||
            tag_content[name_end] == '-' || tag_content[name_end] == ':')) {
      ++name_end;
    }
    const std::string_view tag_name = tag_content.substr(0, name_end);
    if (tag_name.empty()) continue;

    if (skip_depth > 0) {
      if (iequals(tag_name, skip_until_tag)) {
        if (closing) {
          --skip_depth;
          if (skip_depth == 0) skip_until_tag.clear();
        } else if (!self_closing) {
          ++skip_depth;
        }
      }
      continue;
    }

    if (!closing && !self_closing && is_skip_container_tag(tag_name, strip_chrome)) {
      skip_until_tag = std::string(tag_name);
      skip_depth = 1;
      continue;
    }

    if (is_block_tag(tag_name)) {
      raw.push_back('\n');
    }
  }

  return normalize_whitespace(decode_entities(raw));
}

/// Finds the largest balanced <tag ...>...</tag> slice in html.
std::string_view find_largest_tag_block(std::string_view html, std::string_view target_tag) {
  std::string_view best;
  std::size_t i = 0;
  while (i < html.size()) {
    const auto lt = html.find('<', i);
    if (lt == std::string_view::npos) break;
    if (html.substr(lt).starts_with("<!--")) {
      const auto end_c = html.find("-->", lt + 4);
      i = (end_c == std::string_view::npos) ? html.size() : end_c + 3;
      continue;
    }
    const auto gt = html.find('>', lt + 1);
    if (gt == std::string_view::npos) break;

    std::string_view inner = html.substr(lt + 1, gt - lt - 1);
    if (!inner.empty() && inner[0] != '/' && istarts_with(inner, target_tag) &&
        (inner.size() == target_tag.size() ||
         std::isspace(static_cast<unsigned char>(inner[target_tag.size()])))) {
      // Find matching close tag with depth tracking
      int depth = 1;
      std::size_t scan = gt + 1;
      while (scan < html.size() && depth > 0) {
        const auto next_lt = html.find('<', scan);
        if (next_lt == std::string_view::npos) break;
        const auto next_gt = html.find('>', next_lt + 1);
        if (next_gt == std::string_view::npos) break;
        std::string_view cand = html.substr(next_lt + 1, next_gt - next_lt - 1);
        if (!cand.empty() && cand[0] == '/') {
          cand.remove_prefix(1);
          if (istarts_with(cand, target_tag) &&
              (cand.size() == target_tag.size() ||
               std::isspace(static_cast<unsigned char>(cand[target_tag.size()])))) {
            --depth;
            if (depth == 0) {
              const std::string_view slice = html.substr(gt + 1, next_lt - (gt + 1));
              if (slice.size() > best.size()) {
                best = slice;
              }
            }
          }
        } else if (istarts_with(cand, target_tag) &&
                   (cand.size() == target_tag.size() ||
                    std::isspace(static_cast<unsigned char>(cand[target_tag.size()])))) {
          ++depth;
        }
        scan = next_gt + 1;
      }
      i = scan;
    } else {
      i = gt + 1;
    }
  }
  return best;
}

}  // namespace

std::string truncate_utf8(std::string_view s, std::size_t max_bytes) {
  if (s.size() <= max_bytes) {
    return std::string(s);
  }
  std::size_t cut = max_bytes;
  // Walk back while pointing at a UTF-8 continuation byte (10xxxxxx)
  while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) {
    --cut;
  }
  return std::string(s.substr(0, cut));
}

namespace {

std::size_t utf8_char_step(unsigned char lead) noexcept {
  if ((lead & 0x80) == 0) return 1;
  if ((lead & 0xE0) == 0xC0) return 2;
  if ((lead & 0xF0) == 0xE0) return 3;
  if ((lead & 0xF8) == 0xF0) return 4;
  return 1;
}

}  // namespace

std::string truncate_utf8_chars(std::string_view s, std::size_t max_chars) {
  if (max_chars == 0 || s.empty()) {
    return {};
  }
  std::size_t chars = 0;
  std::size_t pos = 0;
  while (pos < s.size()) {
    const std::size_t step = utf8_char_step(static_cast<unsigned char>(s[pos]));
    if (pos + step > s.size()) {
      break;
    }
    if (chars == max_chars) {
      return std::string(s.substr(0, pos));
    }
    ++chars;
    pos += step;
  }
  return std::string(s.substr(0, pos));
}

std::string truncate_utf8_chars_ellipsis(std::string_view s, std::size_t max_chars) {
  if (max_chars == 0 || s.empty()) {
    return {};
  }
  std::size_t chars = 0;
  std::size_t pos = 0;
  bool truncated = false;
  while (pos < s.size()) {
    const std::size_t step = utf8_char_step(static_cast<unsigned char>(s[pos]));
    if (pos + step > s.size()) {
      break;
    }
    if (chars == max_chars) {
      truncated = true;
      break;
    }
    ++chars;
    pos += step;
  }
  if (!truncated) {
    return std::string(s.substr(0, pos));
  }
  if (max_chars <= 3) {
    return truncate_utf8_chars(s, max_chars);
  }
  return truncate_utf8_chars(s, max_chars - 3) + "...";
}

std::string strip_html_to_text(std::string_view html) {
  return strip_html_impl(html, false);
}

std::string extract_readable_article(std::string_view html, std::size_t max_chars) {
  if (html.empty()) return {};

  for (std::string_view tag : {"article", "main"}) {
    const auto block = find_largest_tag_block(html, tag);
    if (!block.empty()) {
      auto extracted = strip_html_impl(block, true);
      if (extracted.size() >= 120) {
        return truncate_utf8(extracted, max_chars);
      }
    }
  }

  const auto body = find_largest_tag_block(html, "body");
  auto extracted = strip_html_impl(body.empty() ? html : body, true);
  if (extracted.empty()) {
    extracted = strip_html_impl(html, false);
  }
  return truncate_utf8(extracted, max_chars);
}

ArticleFetcher::ArticleFetcher(std::shared_ptr<http::HttpClient> http_client,
                               std::vector<net::CidrBlock> allow_cidrs)
    : http_(std::move(http_client)), allow_cidrs_(std::move(allow_cidrs)) {}

boost::asio::awaitable<Result<std::string>> ArticleFetcher::fetch(std::string_view url) const {
  if (url.empty()) {
    co_return make_error(ErrorCode::InvalidArgument, "article URL is empty");
  }
  http::ClientRequest req;
  req.method = "GET";
  req.url = std::string(url);
  req.headers = {
      {"Accept", "text/html, application/xhtml+xml, text/plain;q=0.8, */*;q=0.1"},
  };
  req.timeout_ms = 15000;
  req.max_response_bytes = 5U * 1024U * 1024U;
  req.max_redirects = 5;
  req.ssrf_check = true;
  req.allow_cidrs = allow_cidrs_;
  req.accept_gzip = true;

  auto resp = co_await http_->send(std::move(req));
  if (!resp) co_return std::unexpected(resp.error());
  if (resp->status < 200 || resp->status >= 300) {
    co_return make_error(ErrorCode::UpstreamError,
                         "article fetch returned HTTP " + std::to_string(resp->status));
  }

  const std::string ct = resp->header("content-type");
  if (istarts_with(ct, "text/plain") || istarts_with(ct, "text/markdown")) {
    co_return truncate_utf8(normalize_whitespace(resp->body), 64000);
  }
  co_return extract_readable_article(resp->body, 64000);
}

}  // namespace rsscat::article
