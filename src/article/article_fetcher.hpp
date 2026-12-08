#pragma once

#include <common/error.hpp>
#include <common/net.hpp>
#include <http/http_client.hpp>

#include <boost/asio/awaitable.hpp>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace rsscat::article {

/// Truncates UTF-8 string cleanly at a valid UTF-8 codepoint boundary <= max_bytes.
[[nodiscard]] std::string truncate_utf8(std::string_view s, std::size_t max_bytes);

/// Truncates UTF-8 string cleanly to at most max_chars Unicode codepoints.
[[nodiscard]] std::string truncate_utf8_chars(std::string_view s, std::size_t max_chars);

/// Truncates UTF-8 string to at most max_chars Unicode codepoints, appending "..."
/// (counted within max_chars when max_chars > 3) if truncation occurred.
[[nodiscard]] std::string truncate_utf8_chars_ellipsis(std::string_view s, std::size_t max_chars);

/// Strips HTML tags/scripts/styles, decodes HTML entities, and normalizes whitespace.
[[nodiscard]] std::string strip_html_to_text(std::string_view html);

/// Extracts readable main article content from a full HTML page (prefers <article>/<main>,
/// removes <nav>/<header>/<footer>/<aside>/<script>/<style>), capped at max_chars bytes.
[[nodiscard]] std::string extract_readable_article(std::string_view html,
                                                   std::size_t max_chars = 64000);

class ArticleFetcher {
 public:
  ArticleFetcher(std::shared_ptr<http::HttpClient> http_client,
                 std::vector<net::CidrBlock> allow_cidrs = {});

  [[nodiscard]] boost::asio::awaitable<Result<std::string>> fetch(std::string_view url) const;

 private:
  std::shared_ptr<http::HttpClient> http_;
  std::vector<net::CidrBlock> allow_cidrs_;
};

}  // namespace rsscat::article
