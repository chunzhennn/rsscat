#pragma once

#include <article/article_fetcher.hpp>
#include <common/error.hpp>
#include <dsl/ast.hpp>
#include <dsl/value.hpp>
#include <llm/llm_service.hpp>

#include <librss/feed.hpp>

#include <boost/asio/awaitable.hpp>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rsscat::dsl {

struct CustomAttrEntry {
  std::string namespace_uri;
  std::string prefix;
  std::string local_name;
  std::string value;
  std::string parent_element;
  std::string parent_prefix;
  std::string parent_ns_uri;
  bool is_flag = false;
};

[[nodiscard]] std::map<std::string, std::string> parse_namespaces_map(std::string_view json_str);

struct ArticleInput {
  // Article fields
  std::string id;
  std::string title;
  std::string link;
  std::string summary;
  std::string content;
  std::string plain_content;
  std::string author;
  std::vector<std::string> authors;
  std::vector<std::string> tags;
  std::int64_t published_at = 0;
  std::int64_t updated_at = 0;
  std::int64_t word_count = 0;

  // Feed fields
  std::string feed_title;
  std::string feed_url;
  std::string feed_link;
  std::string feed_language;

  // Custom XML namespaces & attributes/extensions
  std::vector<CustomAttrEntry> custom_attrs;
  std::vector<CustomAttrEntry> feed_custom_attrs;
  std::map<std::string, std::string> article_namespaces;
  std::map<std::string, std::string> feed_namespaces;
  std::map<std::string, std::string> custom_namespaces;

  [[nodiscard]] std::map<std::string, std::string> custom_attrs_flat_map() const;
  [[nodiscard]] nlohmann::json custom_attrs_to_json() const;

  [[nodiscard]] static ArticleInput from_librss(
      const librss::Item& item,
      const librss::FeedMetadata& meta,
      std::string_view feed_url,
      std::map<std::string, std::string> configured_namespaces = {});
};

struct RuleSet {
  std::string filter_expr;
  std::string title_expr;
  std::string description_expr;
};

struct ValidationIssue {
  std::string field;     // "filter_expr" | "title_expr" | "description_expr"
  std::string severity;  // "error" | "warning"
  std::size_t line = 1;
  std::size_t column = 1;
  std::string message;
};

struct ValidationResult {
  bool valid = true;
  std::vector<ValidationIssue> issues;

  [[nodiscard]] nlohmann::json to_json() const;
};

struct EvalOptions {
  std::int64_t user_id = 0;
  std::optional<std::int64_t> feed_id;
  bool dry_run_llm = false;
  std::size_t max_steps = 10000;
};

struct EvalResult {
  bool matched = false;
  std::string title;
  std::string description;
  int llm_calls = 0;
  bool fetched_article = false;
  std::vector<std::string> trace;
};

class DslEngine {
 public:
  DslEngine(std::shared_ptr<llm_svc::LlmService> llm_service,
            std::shared_ptr<article::ArticleFetcher> article_fetcher);

  [[nodiscard]] ValidationResult validate(const RuleSet& rules) const;

  [[nodiscard]] boost::asio::awaitable<Result<EvalResult>> evaluate(const RuleSet& rules,
                                                                    const ArticleInput& input,
                                                                    EvalOptions opts = {}) const;

  [[nodiscard]] nlohmann::json reference_json() const;

 private:
  std::shared_ptr<llm_svc::LlmService> llm_;
  std::shared_ptr<article::ArticleFetcher> fetcher_;
};

}  // namespace rsscat::dsl
