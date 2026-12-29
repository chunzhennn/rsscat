#include <dsl/evaluator.hpp>

#include <article/article_fetcher.hpp>
#include <dsl/parser.hpp>

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <unordered_map>

namespace rsscat::dsl {

namespace {

namespace asio = boost::asio;

std::string to_lower_ascii(std::string_view s) {
  std::string out(s);
  std::ranges::transform(out, out.begin(),
                         [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return out;
}

std::string to_upper_ascii(std::string_view s) {
  std::string out(s);
  std::ranges::transform(out, out.begin(),
                         [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
  return out;
}

std::string trim_str(std::string_view s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
  return std::string(s);
}

bool is_standard_feed_ns(std::string_view uri) noexcept {
  static constexpr std::string_view kStandardFeedNsUris[] = {
      "http://www.w3.org/XML/1998/namespace",
      "http://www.w3.org/2005/Atom",
      "http://purl.org/atom/ns#",
      "http://www.w3.org/1999/02/22-rdf-syntax-ns#",
      "http://purl.org/rss/1.0/",
      "http://purl.org/dc/elements/1.1/",
      "http://purl.org/rss/1.0/modules/content/",
      "http://search.yahoo.com/mrss/",
      "https://search.yahoo.com/mrss/",
      "http://www.itunes.com/dtds/podcast-1.0.dtd",
      "http://www.w3.org/1999/xhtml",
  };
  for (const auto known : kStandardFeedNsUris) {
    if (uri == known) return true;
  }
  return false;
}

void record_nonstandard_ns(std::string_view prefix,
                           std::string_view uri,
                           std::map<std::string, std::string>& out_ns) {
  if (!prefix.empty() && !uri.empty() && !is_standard_feed_ns(uri)) {
    out_ns.insert_or_assign(std::string(prefix), std::string(uri));
  }
}

void extract_custom_attrs(const std::vector<librss::ExtensionAttribute>& attrs,
                          const std::vector<librss::ExtensionNode>& extensions,
                          std::vector<CustomAttrEntry>& out_entries,
                          std::map<std::string, std::string>& out_ns) {
  for (const auto& a : attrs) {
    std::string val = trim_str(a.value);
    const bool is_flag = val.empty();
    out_entries.push_back(CustomAttrEntry{
        .namespace_uri = a.namespace_uri,
        .prefix = a.prefix,
        .local_name = a.name,
        .value = std::move(val),
        .is_flag = is_flag,
    });
    record_nonstandard_ns(a.prefix, a.namespace_uri, out_ns);
  }

  for (const auto& ext : extensions) {
    record_nonstandard_ns(ext.prefix, ext.namespace_uri, out_ns);
    std::string trimmed = trim_str(ext.text);
    const bool has_single_value_attr =
        trimmed.empty() && ext.children.empty() && ext.ns_attributes.size() == 1U &&
        ext.ns_attributes[0].prefix.empty() && ext.ns_attributes[0].name == "value";
    if (has_single_value_attr) {
      std::string attr_val = trim_str(ext.ns_attributes[0].value);
      const bool is_flag = attr_val.empty();
      out_entries.push_back(CustomAttrEntry{
          .namespace_uri = ext.namespace_uri,
          .prefix = ext.prefix,
          .local_name = ext.name,
          .value = std::move(attr_val),
          .is_flag = is_flag,
      });
    } else if (ext.children.empty() || !trimmed.empty()) {
      const bool is_flag =
          trimmed.empty() && ext.children.empty() && ext.ns_attributes.empty();
      out_entries.push_back(CustomAttrEntry{
          .namespace_uri = ext.namespace_uri,
          .prefix = ext.prefix,
          .local_name = ext.name,
          .value = std::move(trimmed),
          .is_flag = is_flag,
      });
    }

    for (const auto& sa : ext.ns_attributes) {
      record_nonstandard_ns(sa.prefix, sa.namespace_uri, out_ns);
      std::string val = trim_str(sa.value);
      const bool is_flag = val.empty();
      out_entries.push_back(CustomAttrEntry{
          .namespace_uri = sa.namespace_uri.empty() ? ext.namespace_uri : sa.namespace_uri,
          .prefix = sa.prefix.empty() ? ext.prefix : sa.prefix,
          .local_name = sa.name,
          .value = std::move(val),
          .parent_element = ext.name,
          .parent_prefix = ext.prefix,
          .parent_ns_uri = ext.namespace_uri,
          .is_flag = is_flag,
      });
    }

    for (const auto& sub : ext.children) {
      record_nonstandard_ns(sub.prefix, sub.namespace_uri, out_ns);
      std::string sub_val = trim_str(sub.text);
      const bool is_flag =
          sub_val.empty() && sub.children.empty() && sub.ns_attributes.empty();
      out_entries.push_back(CustomAttrEntry{
          .namespace_uri = sub.namespace_uri,
          .prefix = sub.prefix,
          .local_name = sub.name,
          .value = std::move(sub_val),
          .parent_element = ext.name,
          .parent_prefix = ext.prefix,
          .parent_ns_uri = ext.namespace_uri,
          .is_flag = is_flag,
      });
    }
  }
}

std::string build_uri_alias(const std::map<std::string, std::string>& alias_to_uri,
                            std::string_view uri) {
  if (uri.empty()) return {};
  for (const auto& [alias, mapped_uri] : alias_to_uri) {
    if (mapped_uri == uri) return alias;
  }
  return {};
}

std::string canonical_attr_key(const CustomAttrEntry& entry,
                               const std::map<std::string, std::string>& alias_to_uri) {
  if (!entry.parent_element.empty()) {
    const std::string alias = build_uri_alias(alias_to_uri, entry.parent_ns_uri);
    const std::string_view pfx = !alias.empty() ? std::string_view(alias)
                                                : std::string_view(entry.parent_prefix);
    if (!pfx.empty()) {
      return std::string(pfx) + ":" + entry.parent_element + "@" + entry.local_name;
    }
    return entry.parent_element + "@" + entry.local_name;
  }
  const std::string alias = build_uri_alias(alias_to_uri, entry.namespace_uri);
  const std::string_view pfx = !alias.empty() ? std::string_view(alias)
                                              : std::string_view(entry.prefix);
  if (!pfx.empty()) {
    return std::string(pfx) + ":" + entry.local_name;
  }
  return entry.local_name;
}

std::string entry_display_value(const CustomAttrEntry& entry) {
  if (entry.is_flag && entry.value.empty()) return "true";
  return entry.value;
}

bool eval_attr_bool(const CustomAttrEntry* entry) noexcept {
  if (!entry) return false;
  const std::string low = to_lower_ascii(trim_str(entry->value));
  if (low.empty()) return true;  // self-closing flag element or empty bool attribute
  if (low == "false" || low == "0" || low == "no" || low == "off" || low == "n") {
    return false;
  }
  return true;
}

std::vector<const CustomAttrEntry*> filter_by_ns(
    const std::vector<const CustomAttrEntry*>& candidates,
    const std::map<std::string, std::string>& alias_to_uri,
    std::string_view ns_or_alias,
    bool match_parent_ns) {
  auto get_uri = [&](const CustomAttrEntry& e) -> std::string_view {
    return (match_parent_ns && !e.parent_element.empty()) ? std::string_view(e.parent_ns_uri)
                                                          : std::string_view(e.namespace_uri);
  };
  auto get_pfx = [&](const CustomAttrEntry& e) -> std::string_view {
    return (match_parent_ns && !e.parent_element.empty()) ? std::string_view(e.parent_prefix)
                                                          : std::string_view(e.prefix);
  };

  std::vector<const CustomAttrEntry*> out;
  // Case 2a: explicitly empty namespace means unnamespaced only
  if (ns_or_alias.empty()) {
    for (const auto* e : candidates) {
      if (get_uri(*e).empty() && get_pfx(*e).empty()) out.push_back(e);
    }
    return out;
  }

  // Case 2b: configured alias -> URI lookup
  if (const auto it = alias_to_uri.find(std::string(ns_or_alias)); it != alias_to_uri.end()) {
    const std::string_view target_uri = it->second;
    for (const auto* e : candidates) {
      if (get_uri(*e) == target_uri) out.push_back(e);
    }
    if (!out.empty()) return out;
    for (const auto* e : candidates) {
      if (get_uri(*e).empty() && get_pfx(*e) == ns_or_alias) out.push_back(e);
    }
    return out;
  }

  // Case 2c: direct URI match first, then raw prefix fallback
  for (const auto* e : candidates) {
    if (get_uri(*e) == ns_or_alias) out.push_back(e);
  }
  if (!out.empty()) return out;
  for (const auto* e : candidates) {
    if (get_pfx(*e) == ns_or_alias) out.push_back(e);
  }
  return out;
}

std::vector<const CustomAttrEntry*> find_custom_attrs(
    const std::vector<CustomAttrEntry>& entries,
    const std::map<std::string, std::string>& alias_to_uri,
    std::optional<std::string_view> ns_arg,
    std::string_view key_arg) {
  std::vector<const CustomAttrEntry*> out;
  if (key_arg.empty() && !ns_arg.has_value()) return out;

  // 1-arg special notations: Clark {uri}local or QName prefix:local
  if (!ns_arg.has_value()) {
    if (key_arg.starts_with('{')) {
      if (const auto close = key_arg.find('}'); close != std::string_view::npos) {
        const auto uri = key_arg.substr(1, close - 1);
        const auto local = key_arg.substr(close + 1);
        return find_custom_attrs(entries, alias_to_uri, uri, local);
      }
    }
    const auto at_pos = key_arg.find('@');
    const auto colon_pos = key_arg.find(':');
    if (colon_pos != std::string_view::npos &&
        (at_pos == std::string_view::npos || colon_pos < at_pos)) {
      const auto pfx = key_arg.substr(0, colon_pos);
      const auto rest = key_arg.substr(colon_pos + 1);
      return find_custom_attrs(entries, alias_to_uri, pfx, rest);
    }
  }

  const auto at_pos = key_arg.find('@');
  if (at_pos != std::string_view::npos) {
    const auto elem_local = key_arg.substr(0, at_pos);
    const auto attr_local = key_arg.substr(at_pos + 1);
    std::vector<const CustomAttrEntry*> cands;
    for (const auto& e : entries) {
      if (!e.parent_element.empty() && e.parent_element == elem_local &&
          e.local_name == attr_local) {
        cands.push_back(&e);
      }
    }
    if (!ns_arg.has_value()) return cands;
    auto by_parent = filter_by_ns(cands, alias_to_uri, *ns_arg, true);
    if (!by_parent.empty()) return by_parent;
    return filter_by_ns(cands, alias_to_uri, *ns_arg, false);
  }

  if (ns_arg.has_value()) {
    std::vector<const CustomAttrEntry*> top_cands;
    std::vector<const CustomAttrEntry*> nested_cands;
    for (const auto& e : entries) {
      if (e.local_name != key_arg) continue;
      if (e.parent_element.empty()) top_cands.push_back(&e);
      else nested_cands.push_back(&e);
    }
    auto top_matched = filter_by_ns(top_cands, alias_to_uri, *ns_arg, false);
    if (!top_matched.empty()) return top_matched;
    return filter_by_ns(nested_cands, alias_to_uri, *ns_arg, false);
  }

  // Case 3c: zero-config local_name lookup with deterministic priority
  for (const auto& e : entries) {
    if (e.parent_element.empty() && e.namespace_uri.empty() && e.local_name == key_arg) {
      out.push_back(&e);
    }
  }
  if (!out.empty()) return out;
  for (const auto& e : entries) {
    if (e.parent_element.empty() && e.local_name == key_arg) {
      out.push_back(&e);
    }
  }
  if (!out.empty()) return out;
  for (const auto& e : entries) {
    if (!e.parent_element.empty() && e.local_name == key_arg) {
      out.push_back(&e);
    }
  }
  return out;
}

Map build_attrs_value_map(const std::vector<CustomAttrEntry>& entries,
                          const std::map<std::string, std::string>& alias_to_uri) {
  Map m;
  // Pass 1: top-level unnamespaced local keys win priority for plain names
  for (const auto& e : entries) {
    const std::string val = entry_display_value(e);
    const std::string canon = canonical_attr_key(e, alias_to_uri);
    m.try_emplace(canon, Value(val));
    if (!e.parent_element.empty()) {
      const std::string raw_key =
          e.parent_prefix.empty() ? (e.parent_element + "@" + e.local_name)
                                  : (e.parent_prefix + ":" + e.parent_element + "@" + e.local_name);
      m.try_emplace(raw_key, Value(val));
      m.try_emplace(e.parent_element + "@" + e.local_name, Value(val));
    } else if (!e.prefix.empty()) {
      m.try_emplace(e.prefix + ":" + e.local_name, Value(val));
    }
    if (e.parent_element.empty() && e.namespace_uri.empty()) {
      m.try_emplace(e.local_name, Value(val));
    }
  }
  // Pass 2: fallback local keys for top-level namespaced entries
  for (const auto& e : entries) {
    if (e.parent_element.empty()) {
      m.try_emplace(e.local_name, Value(entry_display_value(e)));
    }
  }
  // Pass 3: fallback local keys for nested entries
  for (const auto& e : entries) {
    if (!e.parent_element.empty()) {
      m.try_emplace(e.local_name, Value(entry_display_value(e)));
    }
  }
  return m;
}

std::int64_t count_words(std::string_view text) noexcept {
  std::int64_t count = 0;
  bool in_word = false;
  for (char c : text) {
    const bool ws = std::isspace(static_cast<unsigned char>(c)) != 0;
    if (!ws && !in_word) {
      ++count;
      in_word = true;
    } else if (ws) {
      in_word = false;
    }
  }
  return count;
}

Result<bool> pcre2_regex_match(std::string_view text, std::string_view pattern) {
  int errnum = 0;
  PCRE2_SIZE erroffset = 0;
  pcre2_code* re = pcre2_compile(reinterpret_cast<PCRE2_SPTR>(pattern.data()), pattern.size(),
                                 PCRE2_UTF, &errnum, &erroffset, nullptr);
  if (!re) {
    PCRE2_UCHAR errbuf[256];
    pcre2_get_error_message(errnum, errbuf, sizeof(errbuf));
    return make_error(ErrorCode::DslRuntimeError,
                      std::string("invalid regex at offset ") + std::to_string(erroffset) + ": " +
                          reinterpret_cast<const char*>(errbuf));
  }
  struct CodeGuard {
    pcre2_code* c;
    ~CodeGuard() { pcre2_code_free(c); }
  } cguard{re};

  pcre2_match_context* mctx = pcre2_match_context_create(nullptr);
  pcre2_match_data* mdata = pcre2_match_data_create_from_pattern(re, nullptr);
  struct MatchGuard {
    pcre2_match_context* mc;
    pcre2_match_data* md;
    ~MatchGuard() {
      if (md) pcre2_match_data_free(md);
      if (mc) pcre2_match_context_free(mc);
    }
  } mguard{mctx, mdata};

  if (!mctx || !mdata) {
    return make_error(ErrorCode::Internal, "failed to allocate PCRE2 match state");
  }
  pcre2_set_match_limit(mctx, 100000);
  pcre2_set_depth_limit(mctx, 1000);

  const int rc = pcre2_match(re, reinterpret_cast<PCRE2_SPTR>(text.data()), text.size(), 0, 0,
                             mdata, mctx);
  if (rc >= 0) return true;
  if (rc == PCRE2_ERROR_NOMATCH) return false;
  if (rc == PCRE2_ERROR_MATCHLIMIT || rc == PCRE2_ERROR_DEPTHLIMIT) {
    return make_error(ErrorCode::DslRuntimeError, "regex match exceeded safety step limit");
  }
  return make_error(ErrorCode::DslRuntimeError, "regex match failed with code " + std::to_string(rc));
}

Result<void> validate_regex_compile(std::string_view pattern) {
  int errnum = 0;
  PCRE2_SIZE erroffset = 0;
  pcre2_code* re = pcre2_compile(reinterpret_cast<PCRE2_SPTR>(pattern.data()), pattern.size(),
                                 PCRE2_UTF, &errnum, &erroffset, nullptr);
  if (!re) {
    PCRE2_UCHAR errbuf[256];
    pcre2_get_error_message(errnum, errbuf, sizeof(errbuf));
    return make_error(ErrorCode::DslSyntaxError,
                      std::string("invalid regex: ") + reinterpret_cast<const char*>(errbuf));
  }
  pcre2_code_free(re);
  return {};
}

struct FunctionSpec {
  std::string_view name;
  std::size_t min_args;
  std::size_t max_args;  // SIZE_MAX = variadic
  std::string_view signature;
  std::string_view description;
  std::string_view example;
};

constexpr std::size_t kVariadic = static_cast<std::size_t>(-1);

const std::vector<FunctionSpec>& builtin_specs() {
  static const std::vector<FunctionSpec> specs = {
      {"contains", 2, 2, "contains(text_or_list_or_map, sub)",
       "Returns true if string contains substring, list contains element, or map contains key.",
       "contains(title, \"C++26\")"},
      {"icontains", 2, 2, "icontains(text, sub)",
       "Case-insensitive substring check.",
       "icontains(title, \"release\")"},
      {"starts_with", 2, 2, "starts_with(text, prefix)",
       "Returns true if text starts with prefix.",
       "starts_with(title, \"[ANN]\")"},
      {"ends_with", 2, 2, "ends_with(text, suffix)",
       "Returns true if text ends with suffix.",
       "ends_with(link, \".html\")"},
      {"matches", 2, 2, "matches(text, regex)",
       "Matches text against a PCRE2 regex (supports (?i) for case-insensitive).",
       "matches(title, \"(?i)v[0-9]+\\\\.[0-9]+\")"},
      {"has_tag", 1, 1, "has_tag(tag)",
       "Case-insensitive check if article has the given category/tag.",
       "has_tag(\"security\")"},
      {"attr", 1, 2, "attr(name) or attr(ns, name)",
       "Returns article custom XML attribute or extension element text, or null if absent.",
       "attr(\"rsscat:topic\") ?? \"未分类\""},
      {"has_attr", 1, 2, "has_attr(name) or has_attr(ns, name)",
       "Returns true if article has the given custom XML attribute or extension element.",
       "has_attr(\"rsscat\", \"draft\")"},
      {"attr_bool", 1, 2, "attr_bool(name) or attr_bool(ns, name)",
       "Reads custom XML attribute/element as boolean (empty flag/true/1/yes -> true, missing/false/0/no -> false).",
       "not attr_bool(\"skip-push\")"},
      {"attr_list", 1, 2, "attr_list(name) or attr_list(ns, name)",
       "Returns all values for matching custom XML attributes or repeated extension elements.",
       "contains(attr_list(\"rsscat:audience\"), \"public\")"},
      {"feed_attr", 1, 2, "feed_attr(name) or feed_attr(ns, name)",
       "Returns feed-level (<channel>/<feed>) custom XML attribute or extension element text, or null.",
       "feed_attr(\"rsscat:tier\")"},
      {"has_feed_attr", 1, 2, "has_feed_attr(name) or has_feed_attr(ns, name)",
       "Returns true if feed has the given custom XML attribute or extension element.",
       "has_feed_attr(\"rsscat:verified\")"},
      {"strip_html", 1, 1, "strip_html(html)",
       "Removes HTML tags and decodes entities into plain text.",
       "strip_html(summary)"},
      {"trim", 1, 1, "trim(text)",
       "Removes leading and trailing whitespace.",
       "trim(title)"},
      {"lower", 1, 1, "lower(text)",
       "Converts ASCII letters to lowercase.",
       "lower(author)"},
      {"upper", 1, 1, "upper(text)",
       "Converts ASCII letters to uppercase.",
       "upper(feed.language)"},
      {"replace", 3, 3, "replace(text, old, new)",
       "Replaces all occurrences of old with new.",
       "replace(title, \"[Draft] \", \"\")"},
      {"truncate", 2, 2, "truncate(text, max_chars)",
       "UTF-8 character-safe truncation with '...' suffix if text exceeds max_chars.",
       "truncate(plain_content, 500)"},
      {"len", 1, 1, "len(text_or_list_or_map)",
       "Returns length of a string, list, or map.",
       "len(plain_content) > 200"},
      {"join", 2, 2, "join(list, separator)",
       "Joins list items into a string.",
       "join(tags, \", \")"},
      {"coalesce", 1, kVariadic, "coalesce(a, b, ...)",
       "Returns the first non-null, non-empty argument.",
       "coalesce(summary, plain_content, title)"},
      {"str", 1, 1, "str(value)",
       "Converts any value to a string.",
       "str(article.word_count)"},
      {"fetch_article", 0, 0, "fetch_article()",
       "Fetches article.link and extracts readable page text (cached per article; fails on network error).",
       "llm_abstract(fetch_article())"},
      {"try_fetch_article", 0, 0, "try_fetch_article()",
       "Like fetch_article(), but returns empty string on fetch failure (pairs cleanly with the ?? operator).",
       "llm_abstract(try_fetch_article() ?? plain_content)"},
      {"llm_abstract", 1, kVariadic, "llm_abstract(...text)",
       "Summarizes one or more strings using the server's default LLM preset.",
       "llm_abstract(title, plain_content)"},
      {"llm_abstract_with", 2, kVariadic, "llm_abstract_with(preset, ...text)",
       "Summarizes one or more strings using a named server-configured LLM preset.",
       "llm_abstract_with(\"zh_brief\", title, try_fetch_article() ?? plain_content)"},
      {"llm_match", 2, kVariadic, "llm_match(preset, ...text)",
       "Evaluates a server-configured boolean LLM classifier preset.",
       "llm_match(\"is_release\", title, summary)"},
  };
  return specs;
}

const FunctionSpec* find_function_spec(std::string_view name) {
  for (const auto& sp : builtin_specs()) {
    if (sp.name == name) return &sp;
  }
  return nullptr;
}

const std::set<std::string_view>& known_root_idents() {
  static const std::set<std::string_view> s = {
      "article", "feed", "title", "link", "summary", "content", "plain_content",
      "author",  "authors", "tags", "attrs",
  };
  return s;
}

const std::set<std::string_view>& known_article_fields() {
  static const std::set<std::string_view> s = {
      "id",     "title",   "link",         "summary",      "content",    "plain_content",
      "author", "authors", "tags",         "published_at", "updated_at", "word_count",
      "attrs",  "namespaces",
  };
  return s;
}

const std::set<std::string_view>& known_feed_fields() {
  static const std::set<std::string_view> s = {
      "title", "url", "link", "language", "attrs", "namespaces",
  };
  return s;
}

// --- Static AST Validator ---

struct Validator {
  const llm_svc::LlmService* llm;
  std::string field_name;
  bool is_filter_field = false;
  ValidationResult& out;

  void add_issue(std::string severity, SourceLoc loc, std::string msg) {
    if (severity == "error") out.valid = false;
    out.issues.push_back(ValidationIssue{
        .field = field_name,
        .severity = std::move(severity),
        .line = loc.line,
        .column = loc.col,
        .message = std::move(msg),
    });
  }

  void check_call(SourceLoc loc, const std::string& callee, const std::vector<ExprPtr>& args,
                  std::size_t implicit_extra_args) {
    const auto* spec = find_function_spec(callee);
    if (!spec) {
      add_issue("error", loc, "unknown function '" + callee + "'");
      return;
    }
    const std::size_t total_args = args.size() + implicit_extra_args;
    if (total_args < spec->min_args ||
        (spec->max_args != kVariadic && total_args > spec->max_args)) {
      add_issue("error", loc,
                "function '" + callee + "' called with invalid argument count (" +
                    std::to_string(total_args) + ")");
      return;
    }

    // Validate literal regex in matches(s, "regex")
    if (callee == "matches") {
      const std::size_t pat_idx = (implicit_extra_args == 0) ? 1 : 0;
      if (pat_idx < args.size()) {
        if (auto* lit = std::get_if<LiteralExpr>(&args[pat_idx]->node); lit && lit->value.is_string()) {
          if (auto r = validate_regex_compile(std::get<std::string>(lit->value.data)); !r) {
            add_issue("error", args[pat_idx]->loc, r.error().message);
          }
        }
      }
    }

    // Validate LLM presets and warn on expensive calls in filter_expr
    if (callee == "llm_abstract" || callee == "llm_abstract_with" || callee == "llm_match") {
      if (is_filter_field) {
        add_issue("warning", loc,
                  "calling '" + callee +
                      "' inside filter_expr runs on every new article; consider guarding with a cheap check using 'and'");
      }
      if (llm) {
        if (callee == "llm_abstract") {
          const auto def_p = llm->default_abstract_preset();
          if (def_p.empty() || !llm->has_preset(def_p, config::LlmPresetMode::Text)) {
            add_issue("error", loc, "server has no default text LLM preset configured");
          }
        } else if (implicit_extra_args == 0 && !args.empty()) {
          if (auto* lit = std::get_if<LiteralExpr>(&args[0]->node); lit && lit->value.is_string()) {
            const auto& pname = std::get<std::string>(lit->value.data);
            const auto expected_mode = (callee == "llm_match") ? config::LlmPresetMode::Bool
                                                               : config::LlmPresetMode::Text;
            if (!llm->has_preset(pname, expected_mode)) {
              add_issue("error", args[0]->loc,
                        "unknown or incompatible LLM preset '" + pname + "' (expected mode '" +
                            std::string(config::to_string(expected_mode)) + "')");
            }
          }
        }
      }
    }
    if ((callee == "fetch_article" || callee == "try_fetch_article") && is_filter_field) {
      add_issue("warning", loc,
                "calling '" + callee +
                    "' inside filter_expr fetches full web pages for every new article");
    }
  }

  void visit(const Expr& e) {
    std::visit(
        [&](const auto& node) {
          using T = std::decay_t<decltype(node)>;
          if constexpr (std::is_same_v<T, LiteralExpr>) {
            return;
          } else if constexpr (std::is_same_v<T, IdentExpr>) {
            if (node.name == "article" || node.name == "feed") {
              add_issue("error", e.loc, "'" + node.name + "' must be accessed with a field (e.g. " + node.name + ".title)");
            } else if (!known_root_idents().contains(node.name)) {
              add_issue("error", e.loc, "unknown variable '" + node.name + "'");
            }
          } else if constexpr (std::is_same_v<T, ListExpr>) {
            for (const auto& elem : node.elements) visit(*elem);
          } else if constexpr (std::is_same_v<T, TemplateStringExpr>) {
            for (const auto& part : node.parts) {
              if (part.is_expr && part.expr) visit(*part.expr);
            }
          } else if constexpr (std::is_same_v<T, MemberExpr>) {
            if (auto* id = std::get_if<IdentExpr>(&node.object->node)) {
              if (id->name == "article") {
                if (!known_article_fields().contains(node.field)) {
                  add_issue("error", e.loc, "unknown article field 'article." + node.field + "'");
                }
                return;
              }
              if (id->name == "feed") {
                if (!known_feed_fields().contains(node.field)) {
                  add_issue("error", e.loc, "unknown feed field 'feed." + node.field + "'");
                }
                return;
              }
            }
            visit(*node.object);
            add_issue("error", e.loc, "member access '." + node.field + "' is only valid on article or feed");
          } else if constexpr (std::is_same_v<T, IndexExpr>) {
            visit(*node.object);
            visit(*node.index);
          } else if constexpr (std::is_same_v<T, UnaryExpr>) {
            visit(*node.operand);
          } else if constexpr (std::is_same_v<T, BinaryExpr>) {
            visit(*node.left);
            visit(*node.right);
          } else if constexpr (std::is_same_v<T, TernaryExpr>) {
            visit(*node.condition);
            visit(*node.then_branch);
            visit(*node.else_branch);
          } else if constexpr (std::is_same_v<T, CallExpr>) {
            check_call(e.loc, node.callee, node.args, 0);
            for (const auto& arg : node.args) visit(*arg);
          } else if constexpr (std::is_same_v<T, MethodCallExpr>) {
            visit(*node.receiver);
            check_call(e.loc, node.method, node.args, 1);
            for (const auto& arg : node.args) visit(*arg);
          }
        },
        e.node);
  }
};

// --- Async Runtime Evaluator ---

struct EvalState {
  const ArticleInput& input;
  const EvalOptions& opts;
  llm_svc::LlmService* llm;
  article::ArticleFetcher* fetcher;
  std::size_t steps = 0;
  int llm_calls = 0;
  bool fetched_article = false;
  std::optional<Result<std::string>> article_fetch_cache;
  std::unordered_map<std::string, Value> llm_cache;
  std::vector<std::string> trace;

  Result<void> tick() {
    if (++steps > opts.max_steps) {
      return make_error(ErrorCode::DslRuntimeError, "expression evaluation exceeded step limit");
    }
    return {};
  }

  Value resolve_ident(std::string_view name) const {
    if (name == "title") return Value(input.title);
    if (name == "link") return Value(input.link);
    if (name == "summary") return Value(input.summary);
    if (name == "content") return Value(input.content);
    if (name == "plain_content") return Value(input.plain_content);
    if (name == "author") return Value(input.author);
    if (name == "authors") {
      List l;
      for (const auto& a : input.authors) l.emplace_back(a);
      return Value(std::move(l));
    }
    if (name == "tags") {
      List l;
      for (const auto& t : input.tags) l.emplace_back(t);
      return Value(std::move(l));
    }
    if (name == "attrs") {
      return Value(build_attrs_value_map(input.custom_attrs, input.custom_namespaces));
    }
    return Value(nullptr);
  }

  Result<Value> resolve_member(std::string_view root, std::string_view field) const {
    if (root == "article") {
      if (field == "id") return Value(input.id);
      if (field == "title") return Value(input.title);
      if (field == "link") return Value(input.link);
      if (field == "summary") return Value(input.summary);
      if (field == "content") return Value(input.content);
      if (field == "plain_content") return Value(input.plain_content);
      if (field == "author") return Value(input.author);
      if (field == "authors") return resolve_ident("authors");
      if (field == "tags") return resolve_ident("tags");
      if (field == "published_at") return Value(input.published_at);
      if (field == "updated_at") return Value(input.updated_at);
      if (field == "word_count") return Value(input.word_count);
      if (field == "attrs") {
        return Value(build_attrs_value_map(input.custom_attrs, input.custom_namespaces));
      }
      if (field == "namespaces") {
        Map ns_map;
        for (const auto& [k, v] : input.feed_namespaces) ns_map.insert_or_assign(k, Value(v));
        for (const auto& [k, v] : input.article_namespaces) ns_map.insert_or_assign(k, Value(v));
        for (const auto& [k, v] : input.custom_namespaces) ns_map.insert_or_assign(k, Value(v));
        return Value(std::move(ns_map));
      }
      return make_error(ErrorCode::DslRuntimeError, "unknown article field: " + std::string(field));
    }
    if (root == "feed") {
      if (field == "title") return Value(input.feed_title);
      if (field == "url") return Value(input.feed_url);
      if (field == "link") return Value(input.feed_link);
      if (field == "language") return Value(input.feed_language);
      if (field == "attrs") {
        return Value(build_attrs_value_map(input.feed_custom_attrs, input.custom_namespaces));
      }
      if (field == "namespaces") {
        Map ns_map;
        for (const auto& [k, v] : input.feed_namespaces) ns_map.insert_or_assign(k, Value(v));
        for (const auto& [k, v] : input.custom_namespaces) ns_map.insert_or_assign(k, Value(v));
        return Value(std::move(ns_map));
      }
      return make_error(ErrorCode::DslRuntimeError, "unknown feed field: " + std::string(field));
    }
    return make_error(ErrorCode::DslRuntimeError,
                      "cannot access member '" + std::string(field) + "' on '" + std::string(root) + "'");
  }

  asio::awaitable<Result<Value>> invoke_function(const std::string& name, std::vector<Value> args) {
    if (name == "contains") {
      if (args.size() != 2) co_return make_error(ErrorCode::DslRuntimeError, "contains expects 2 args");
      if (args[0].is_list()) {
        for (const auto& elem : std::get<List>(args[0].data)) {
          if (elem.equals(args[1])) co_return Value(true);
        }
        co_return Value(false);
      }
      if (args[0].is_map()) {
        co_return Value(std::get<Map>(args[0].data).contains(args[1].to_string()));
      }
      co_return Value(args[0].to_string().find(args[1].to_string()) != std::string::npos);
    }
    if (name == "icontains") {
      if (args.size() != 2) co_return make_error(ErrorCode::DslRuntimeError, "icontains expects 2 args");
      const auto hay = to_lower_ascii(args[0].to_string());
      const auto needle = to_lower_ascii(args[1].to_string());
      co_return Value(hay.find(needle) != std::string::npos);
    }
    if (name == "starts_with") {
      if (args.size() != 2) co_return make_error(ErrorCode::DslRuntimeError, "starts_with expects 2 args");
      co_return Value(args[0].to_string().starts_with(args[1].to_string()));
    }
    if (name == "ends_with") {
      if (args.size() != 2) co_return make_error(ErrorCode::DslRuntimeError, "ends_with expects 2 args");
      co_return Value(args[0].to_string().ends_with(args[1].to_string()));
    }
    if (name == "matches") {
      if (args.size() != 2) co_return make_error(ErrorCode::DslRuntimeError, "matches expects 2 args");
      auto r = pcre2_regex_match(args[0].to_string(), args[1].to_string());
      if (!r) co_return std::unexpected(r.error());
      co_return Value(*r);
    }
    if (name == "has_tag") {
      if (args.size() != 1) co_return make_error(ErrorCode::DslRuntimeError, "has_tag expects 1 arg");
      const auto needle = to_lower_ascii(args[0].to_string());
      for (const auto& t : input.tags) {
        if (to_lower_ascii(t) == needle) co_return Value(true);
      }
      co_return Value(false);
    }
    if (name == "attr" || name == "has_attr" || name == "attr_bool" || name == "attr_list" ||
        name == "feed_attr" || name == "has_feed_attr") {
      if (args.empty() || args.size() > 2) {
        co_return make_error(ErrorCode::DslRuntimeError, name + " expects 1 or 2 args");
      }
      const bool is_feed = (name == "feed_attr" || name == "has_feed_attr");
      const auto& source = is_feed ? input.feed_custom_attrs : input.custom_attrs;
      const std::optional<std::string> ns_str =
          (args.size() == 2) ? std::optional<std::string>(args[0].to_string()) : std::nullopt;
      const std::string key_str = (args.size() == 2) ? args[1].to_string() : args[0].to_string();
      const auto matches = find_custom_attrs(
          source,
          input.custom_namespaces,
          ns_str ? std::optional<std::string_view>(*ns_str) : std::nullopt,
          key_str);
      if (name == "has_attr" || name == "has_feed_attr") {
        co_return Value(!matches.empty());
      }
      if (name == "attr_bool") {
        co_return Value(eval_attr_bool(matches.empty() ? nullptr : matches.front()));
      }
      if (name == "attr_list") {
        List out;
        out.reserve(matches.size());
        for (const auto* entry : matches) {
          out.emplace_back(entry->value);
        }
        co_return Value(std::move(out));
      }
      if (matches.empty()) co_return Value(nullptr);
      co_return Value(matches.front()->value);
    }
    if (name == "strip_html") {
      if (args.size() != 1) co_return make_error(ErrorCode::DslRuntimeError, "strip_html expects 1 arg");
      co_return Value(article::strip_html_to_text(args[0].to_string()));
    }
    if (name == "trim") {
      if (args.size() != 1) co_return make_error(ErrorCode::DslRuntimeError, "trim expects 1 arg");
      co_return Value(trim_str(args[0].to_string()));
    }
    if (name == "lower") {
      if (args.size() != 1) co_return make_error(ErrorCode::DslRuntimeError, "lower expects 1 arg");
      co_return Value(to_lower_ascii(args[0].to_string()));
    }
    if (name == "upper") {
      if (args.size() != 1) co_return make_error(ErrorCode::DslRuntimeError, "upper expects 1 arg");
      co_return Value(to_upper_ascii(args[0].to_string()));
    }
    if (name == "replace") {
      if (args.size() != 3) co_return make_error(ErrorCode::DslRuntimeError, "replace expects 3 args");
      std::string s = args[0].to_string();
      const std::string from = args[1].to_string();
      const std::string to = args[2].to_string();
      if (!from.empty()) {
        std::size_t pos = 0;
        while ((pos = s.find(from, pos)) != std::string::npos) {
          s.replace(pos, from.size(), to);
          pos += to.size();
        }
      }
      co_return Value(std::move(s));
    }
    if (name == "truncate") {
      if (args.size() != 2 || !args[1].is_number()) {
        co_return make_error(ErrorCode::DslRuntimeError, "truncate expects (string, number)");
      }
      const std::string s = args[0].to_string();
      const auto max_chars = static_cast<std::size_t>(
          std::max<std::int64_t>(0, static_cast<std::int64_t>(args[1].as_number())));
      co_return Value(article::truncate_utf8_chars_ellipsis(s, max_chars));
    }
    if (name == "len") {
      if (args.size() != 1) co_return make_error(ErrorCode::DslRuntimeError, "len expects 1 arg");
      if (args[0].is_list()) co_return Value(static_cast<std::int64_t>(std::get<List>(args[0].data).size()));
      if (args[0].is_map()) co_return Value(static_cast<std::int64_t>(std::get<Map>(args[0].data).size()));
      co_return Value(static_cast<std::int64_t>(args[0].to_string().size()));
    }
    if (name == "join") {
      if (args.size() != 2) co_return make_error(ErrorCode::DslRuntimeError, "join expects (list, sep)");
      const std::string sep = args[1].to_string();
      if (!args[0].is_list()) co_return Value(args[0].to_string());
      const auto& l = std::get<List>(args[0].data);
      std::string out;
      for (std::size_t i = 0; i < l.size(); ++i) {
        if (i > 0) out += sep;
        out += l[i].to_string();
      }
      co_return Value(std::move(out));
    }
    if (name == "coalesce") {
      for (auto& a : args) {
        if (!a.is_empty_for_coalesce()) co_return std::move(a);
      }
      co_return Value(std::string{});
    }
    if (name == "str") {
      if (args.size() != 1) co_return make_error(ErrorCode::DslRuntimeError, "str expects 1 arg");
      co_return Value(args[0].to_string());
    }
    if (name == "fetch_article" || name == "try_fetch_article") {
      const bool soft = (name == "try_fetch_article");
      if (!fetcher) {
        if (soft) co_return Value(std::string{});
        co_return make_error(ErrorCode::DslRuntimeError, "article fetcher is not configured");
      }
      if (!article_fetch_cache) {
        fetched_article = true;
        trace.push_back(name + "(" + input.link + ")");
        article_fetch_cache = co_await fetcher->fetch(input.link);
      }
      if (!article_fetch_cache->has_value()) {
        if (soft) co_return Value(std::string{});
        co_return std::unexpected(article_fetch_cache->error());
      }
      co_return Value(**article_fetch_cache);
    }
    if (name == "llm_abstract" || name == "llm_abstract_with" || name == "llm_match") {
      if (!llm) {
        co_return make_error(ErrorCode::DslRuntimeError, "LLM service is not configured");
      }
      std::optional<std::string> preset;
      std::size_t start_idx = 0;
      if (name == "llm_abstract_with" || name == "llm_match") {
        if (args.size() < 2) {
          co_return make_error(ErrorCode::DslRuntimeError, name + " expects (preset, ...text)");
        }
        preset = args[0].to_string();
        start_idx = 1;
      } else if (args.empty()) {
        co_return make_error(ErrorCode::DslRuntimeError, "llm_abstract expects at least 1 text arg");
      }

      std::vector<std::string> parts;
      std::string cache_key = name + '\0' + preset.value_or("");
      for (std::size_t i = start_idx; i < args.size(); ++i) {
        std::string s = args[i].to_string();
        cache_key.push_back('\0');
        cache_key += s;
        parts.push_back(std::move(s));
      }

      if (auto it = llm_cache.find(cache_key); it != llm_cache.end()) {
        trace.push_back(name + " [cache hit]");
        co_return it->second;
      }

      if (llm_calls >= llm->max_calls_per_article()) {
        co_return make_error(ErrorCode::RateLimited,
                             "per-article LLM call limit exceeded (" +
                                 std::to_string(llm->max_calls_per_article()) + ")");
      }
      ++llm_calls;
      trace.push_back(name + "(" + preset.value_or("default") + ")");

      if (name == "llm_match") {
        auto r = co_await llm->match_bool(opts.user_id, opts.feed_id, *preset, parts, opts.dry_run_llm);
        if (!r) co_return std::unexpected(r.error());
        Value v(*r);
        llm_cache.emplace(std::move(cache_key), v);
        co_return v;
      }
      auto r = co_await llm->abstract_text(opts.user_id, opts.feed_id, preset, parts, opts.dry_run_llm);
      if (!r) co_return std::unexpected(r.error());
      Value v(std::move(*r));
      llm_cache.emplace(std::move(cache_key), v);
      co_return v;
    }

    co_return make_error(ErrorCode::DslRuntimeError, "unknown function '" + name + "'");
  }

  asio::awaitable<Result<Value>> eval(const Expr& expr) {
    if (auto t = tick(); !t) co_return std::unexpected(t.error());

    if (auto* lit = std::get_if<LiteralExpr>(&expr.node)) {
      co_return lit->value;
    }
    if (auto* id = std::get_if<IdentExpr>(&expr.node)) {
      co_return resolve_ident(id->name);
    }
    if (auto* list = std::get_if<ListExpr>(&expr.node)) {
      List out;
      out.reserve(list->elements.size());
      for (const auto& elem : list->elements) {
        auto v = co_await eval(*elem);
        if (!v) co_return std::unexpected(v.error());
        out.push_back(std::move(*v));
      }
      co_return Value(std::move(out));
    }
    if (auto* tmpl = std::get_if<TemplateStringExpr>(&expr.node)) {
      std::string out;
      for (const auto& part : tmpl->parts) {
        if (!part.is_expr) {
          out += part.literal;
        } else {
          auto v = co_await eval(*part.expr);
          if (!v) co_return std::unexpected(v.error());
          out += v->to_string();
        }
      }
      co_return Value(std::move(out));
    }
    if (auto* mem = std::get_if<MemberExpr>(&expr.node)) {
      if (auto* root_id = std::get_if<IdentExpr>(&mem->object->node)) {
        co_return resolve_member(root_id->name, mem->field);
      }
      co_return make_error(ErrorCode::DslRuntimeError, "unsupported member access target");
    }
    if (auto* idx = std::get_if<IndexExpr>(&expr.node)) {
      auto obj = co_await eval(*idx->object);
      if (!obj) co_return std::unexpected(obj.error());
      auto iv = co_await eval(*idx->index);
      if (!iv) co_return std::unexpected(iv.error());
      if (obj->is_map()) {
        const auto& m = std::get<Map>(obj->data);
        const std::string key = iv->to_string();
        if (const auto it = m.find(key); it != m.end()) {
          co_return it->second;
        }
        co_return Value(nullptr);
      }
      if (!obj->is_list() || !iv->is_number()) {
        co_return make_error(ErrorCode::DslRuntimeError, "indexing requires list[int] or map[string]");
      }
      const auto& l = std::get<List>(obj->data);
      std::int64_t pos = static_cast<std::int64_t>(iv->as_number());
      if (pos < 0) pos += static_cast<std::int64_t>(l.size());
      if (pos < 0 || static_cast<std::size_t>(pos) >= l.size()) {
        co_return Value(nullptr);
      }
      co_return l[static_cast<std::size_t>(pos)];
    }
    if (auto* un = std::get_if<UnaryExpr>(&expr.node)) {
      auto v = co_await eval(*un->operand);
      if (!v) co_return std::unexpected(v.error());
      if (un->op == UnaryOp::Not) {
        co_return Value(!v->as_bool());
      }
      if (!v->is_number()) {
        co_return make_error(ErrorCode::DslRuntimeError, "unary '-' requires a number");
      }
      if (v->is_int()) co_return Value(-std::get<std::int64_t>(v->data));
      co_return Value(-std::get<double>(v->data));
    }
    if (auto* bin = std::get_if<BinaryExpr>(&expr.node)) {
      // Short-circuiting operators first!
      if (bin->op == BinaryOp::And) {
        auto lv = co_await eval(*bin->left);
        if (!lv) co_return std::unexpected(lv.error());
        if (!lv->as_bool()) co_return Value(false);
        auto rv = co_await eval(*bin->right);
        if (!rv) co_return std::unexpected(rv.error());
        co_return Value(rv->as_bool());
      }
      if (bin->op == BinaryOp::Or) {
        auto lv = co_await eval(*bin->left);
        if (!lv) co_return std::unexpected(lv.error());
        if (lv->as_bool()) co_return Value(true);
        auto rv = co_await eval(*bin->right);
        if (!rv) co_return std::unexpected(rv.error());
        co_return Value(rv->as_bool());
      }
      if (bin->op == BinaryOp::Coalesce) {
        auto lv = co_await eval(*bin->left);
        if (!lv) co_return std::unexpected(lv.error());
        if (!lv->is_empty_for_coalesce()) co_return std::move(*lv);
        co_return co_await eval(*bin->right);
      }

      auto lv = co_await eval(*bin->left);
      if (!lv) co_return std::unexpected(lv.error());
      auto rv = co_await eval(*bin->right);
      if (!rv) co_return std::unexpected(rv.error());

      switch (bin->op) {
        case BinaryOp::Eq: co_return Value(lv->equals(*rv));
        case BinaryOp::Ne: co_return Value(!lv->equals(*rv));
        case BinaryOp::In:
        case BinaryOp::NotIn: {
          bool found = false;
          if (rv->is_list()) {
            for (const auto& e : std::get<List>(rv->data)) {
              if (e.equals(*lv)) {
                found = true;
                break;
              }
            }
          } else if (rv->is_map()) {
            found = std::get<Map>(rv->data).contains(lv->to_string());
          } else {
            found = rv->to_string().find(lv->to_string()) != std::string::npos;
          }
          co_return Value(bin->op == BinaryOp::In ? found : !found);
        }
        case BinaryOp::Lt:
        case BinaryOp::Le:
        case BinaryOp::Gt:
        case BinaryOp::Ge: {
          if (lv->is_number() && rv->is_number()) {
            const double a = lv->as_number();
            const double b = rv->as_number();
            if (bin->op == BinaryOp::Lt) co_return Value(a < b);
            if (bin->op == BinaryOp::Le) co_return Value(a <= b);
            if (bin->op == BinaryOp::Gt) co_return Value(a > b);
            co_return Value(a >= b);
          }
          const std::string a = lv->to_string();
          const std::string b = rv->to_string();
          if (bin->op == BinaryOp::Lt) co_return Value(a < b);
          if (bin->op == BinaryOp::Le) co_return Value(a <= b);
          if (bin->op == BinaryOp::Gt) co_return Value(a > b);
          co_return Value(a >= b);
        }
        case BinaryOp::Add: {
          if (lv->is_int() && rv->is_int()) {
            co_return Value(std::get<std::int64_t>(lv->data) + std::get<std::int64_t>(rv->data));
          }
          if (lv->is_number() && rv->is_number()) {
            co_return Value(lv->as_number() + rv->as_number());
          }
          co_return Value(lv->to_string() + rv->to_string());
        }
        case BinaryOp::Sub:
        case BinaryOp::Mul:
        case BinaryOp::Div:
        case BinaryOp::Mod: {
          if (!lv->is_number() || !rv->is_number()) {
            co_return make_error(ErrorCode::DslRuntimeError, "arithmetic operator requires numbers");
          }
          if (bin->op == BinaryOp::Sub) {
            if (lv->is_int() && rv->is_int()) {
              co_return Value(std::get<std::int64_t>(lv->data) - std::get<std::int64_t>(rv->data));
            }
            co_return Value(lv->as_number() - rv->as_number());
          }
          if (bin->op == BinaryOp::Mul) {
            if (lv->is_int() && rv->is_int()) {
              co_return Value(std::get<std::int64_t>(lv->data) * std::get<std::int64_t>(rv->data));
            }
            co_return Value(lv->as_number() * rv->as_number());
          }
          if (rv->as_number() == 0.0) {
            co_return make_error(ErrorCode::DslRuntimeError, "division by zero");
          }
          if (bin->op == BinaryOp::Div) {
            co_return Value(lv->as_number() / rv->as_number());
          }
          co_return Value(std::fmod(lv->as_number(), rv->as_number()));
        }
        default:
          break;
      }
    }
    if (auto* tern = std::get_if<TernaryExpr>(&expr.node)) {
      auto c = co_await eval(*tern->condition);
      if (!c) co_return std::unexpected(c.error());
      if (c->as_bool()) {
        co_return co_await eval(*tern->then_branch);
      }
      co_return co_await eval(*tern->else_branch);
    }
    if (auto* call = std::get_if<CallExpr>(&expr.node)) {
      std::vector<Value> args;
      args.reserve(call->args.size());
      for (const auto& a : call->args) {
        auto v = co_await eval(*a);
        if (!v) co_return std::unexpected(v.error());
        args.push_back(std::move(*v));
      }
      co_return co_await invoke_function(call->callee, std::move(args));
    }
    if (auto* mcall = std::get_if<MethodCallExpr>(&expr.node)) {
      auto recv = co_await eval(*mcall->receiver);
      if (!recv) co_return std::unexpected(recv.error());
      std::vector<Value> args;
      args.reserve(mcall->args.size() + 1);
      args.push_back(std::move(*recv));
      for (const auto& a : mcall->args) {
        auto v = co_await eval(*a);
        if (!v) co_return std::unexpected(v.error());
        args.push_back(std::move(*v));
      }
      co_return co_await invoke_function(mcall->method, std::move(args));
    }

    co_return make_error(ErrorCode::DslRuntimeError, "unsupported AST expression node");
  }
};

}  // namespace

std::map<std::string, std::string> parse_namespaces_map(std::string_view json_str) {
  std::map<std::string, std::string> out;
  if (json_str.empty()) return out;
  auto parsed = nlohmann::json::parse(json_str, nullptr, false);
  if (parsed.is_discarded() || !parsed.is_object()) return out;
  for (const auto& [k, v] : parsed.items()) {
    if (v.is_string()) {
      const std::string key = trim_str(k);
      const std::string val = trim_str(v.get<std::string>());
      if (!key.empty() && !val.empty()) {
        out.insert_or_assign(key, val);
      }
    }
  }
  return out;
}

std::map<std::string, std::string> ArticleInput::custom_attrs_flat_map() const {
  std::map<std::string, std::string> out;
  for (const auto& entry : custom_attrs) {
    const std::string key = canonical_attr_key(entry, custom_namespaces);
    const std::string val = entry_display_value(entry);
    if (auto it = out.find(key); it != out.end()) {
      if (!val.empty()) {
        if (!it->second.empty()) it->second += ", ";
        it->second += val;
      }
    } else {
      out.emplace(key, val);
    }
  }
  return out;
}

nlohmann::json ArticleInput::custom_attrs_to_json() const {
  constexpr std::size_t kMaxSerializedBytes = 8192;
  nlohmann::json obj = nlohmann::json::object();
  std::size_t approx_bytes = 2;  // "{}"
  for (const auto& [k, v] : custom_attrs_flat_map()) {
    const std::size_t delta =
        nlohmann::json(k).dump().size() + 1 + nlohmann::json(v).dump().size() + (obj.empty() ? 0 : 1);
    if (approx_bytes + delta > kMaxSerializedBytes) break;
    obj[k] = v;
    approx_bytes += delta;
  }
  return obj;
}

ArticleInput ArticleInput::from_librss(const librss::Item& item, const librss::FeedMetadata& meta,
                                       std::string_view feed_url,
                                       std::map<std::string, std::string> configured_namespaces) {
  ArticleInput out;
  out.id = item.id.value_or("");
  out.title = item.title ? trim_str(article::strip_html_to_text(item.title->value)) : "";
  if (auto pl = item.primary_link()) {
    out.link = std::string(*pl);
  }
  out.summary = item.summary ? item.summary->value : "";
  if (const auto* best = item.best_content()) {
    out.content = best->value;
  }
  out.plain_content = article::strip_html_to_text(!out.content.empty() ? out.content : out.summary);
  if (out.summary.empty()) {
    out.summary = out.plain_content;
  } else {
    out.summary = article::strip_html_to_text(out.summary);
  }
  for (const auto& p : item.authors) {
    if (!p.name.empty()) {
      out.authors.push_back(p.name);
    } else if (p.email && !p.email->empty()) {
      out.authors.push_back(*p.email);
    }
  }
  if (!out.authors.empty()) {
    out.author = out.authors.front();
  }
  for (const auto& c : item.categories) {
    if (!c.term.empty()) out.tags.push_back(c.term);
    else if (c.label && !c.label->empty()) out.tags.push_back(*c.label);
  }
  if (item.published) {
    out.published_at = item.published->time_since_epoch().count();
  }
  if (item.updated) {
    out.updated_at = item.updated->time_since_epoch().count();
  }
  out.word_count = count_words(out.plain_content);

  out.feed_title = meta.title ? trim_str(article::strip_html_to_text(meta.title->value)) : "";
  out.feed_url = std::string(feed_url);
  if (auto fl = meta.primary_link()) out.feed_link = std::string(*fl);
  out.feed_language = meta.language.value_or("");

  out.custom_namespaces = std::move(configured_namespaces);
  for (const auto& [pfx, uri] : meta.namespaces) {
    record_nonstandard_ns(pfx, uri, out.feed_namespaces);
  }
  extract_custom_attrs(item.attributes, item.extensions, out.custom_attrs, out.article_namespaces);
  extract_custom_attrs(meta.attributes, meta.extensions, out.feed_custom_attrs, out.feed_namespaces);
  return out;
}

nlohmann::json ValidationResult::to_json() const {
  nlohmann::json arr = nlohmann::json::array();
  for (const auto& iss : issues) {
    arr.push_back({
        {"field", iss.field},
        {"severity", iss.severity},
        {"line", iss.line},
        {"column", iss.column},
        {"message", iss.message},
    });
  }
  return {{"valid", valid}, {"issues", std::move(arr)}};
}

DslEngine::DslEngine(std::shared_ptr<llm_svc::LlmService> llm_service,
                     std::shared_ptr<article::ArticleFetcher> article_fetcher)
    : llm_(std::move(llm_service)), fetcher_(std::move(article_fetcher)) {}

ValidationResult DslEngine::validate(const RuleSet& rules) const {
  ValidationResult res;
  auto check_field = [&](const std::string& field_name, std::string_view src, bool is_filter) {
    const std::string trimmed = trim_str(src);
    if (trimmed.empty()) return;
    auto ast = parse_expression(trimmed);
    if (!ast) {
      res.valid = false;
      std::size_t line = 1;
      std::size_t col = 1;
      if (ast.error().details.is_object()) {
        line = ast.error().details.value("line", std::size_t{1});
        col = ast.error().details.value("column", std::size_t{1});
      }
      res.issues.push_back(ValidationIssue{
          .field = field_name,
          .severity = "error",
          .line = line,
          .column = col,
          .message = ast.error().message,
      });
      return;
    }
    Validator v{llm_.get(), field_name, is_filter, res};
    v.visit(**ast);
  };

  check_field("filter_expr", rules.filter_expr, true);
  check_field("title_expr", rules.title_expr, false);
  check_field("description_expr", rules.description_expr, false);
  return res;
}

asio::awaitable<Result<EvalResult>> DslEngine::evaluate(const RuleSet& rules,
                                                        const ArticleInput& input,
                                                        EvalOptions opts) const {
  EvalState state{input, opts, llm_.get(), fetcher_.get()};
  EvalResult out;

  // 1. Evaluate filter_expr (blank -> true)
  const std::string fsrc = trim_str(rules.filter_expr);
  bool matched = true;
  if (!fsrc.empty()) {
    auto fast = parse_expression(fsrc);
    if (!fast) co_return std::unexpected(fast.error());
    auto fv = co_await state.eval(**fast);
    if (!fv) co_return std::unexpected(fv.error());
    matched = fv->as_bool();
  }

  out.matched = matched;
  if (!matched) {
    out.llm_calls = state.llm_calls;
    out.fetched_article = state.fetched_article;
    out.trace = std::move(state.trace);
    co_return out;
  }

  // 2. Evaluate title_expr (blank -> article.title)
  const std::string tsrc = trim_str(rules.title_expr);
  if (tsrc.empty()) {
    out.title = input.title;
  } else {
    auto tast = parse_expression(tsrc);
    if (!tast) co_return std::unexpected(tast.error());
    auto tv = co_await state.eval(**tast);
    if (!tv) co_return std::unexpected(tv.error());
    out.title = tv->to_string();
  }

  // 3. Evaluate description_expr (blank -> article.summary truncated to 500 chars)
  constexpr std::size_t kDefaultDescriptionMaxChars = 500;
  const std::string dsrc = trim_str(rules.description_expr);
  if (dsrc.empty()) {
    const std::string& raw = !input.summary.empty() ? input.summary : input.plain_content;
    out.description = article::truncate_utf8_chars_ellipsis(raw, kDefaultDescriptionMaxChars);
  } else {
    auto dast = parse_expression(dsrc);
    if (!dast) co_return std::unexpected(dast.error());
    auto dv = co_await state.eval(**dast);
    if (!dv) co_return std::unexpected(dv.error());
    out.description = dv->to_string();
  }

  out.llm_calls = state.llm_calls;
  out.fetched_article = state.fetched_article;
  out.trace = std::move(state.trace);
  co_return out;
}

nlohmann::json DslEngine::reference_json() const {
  nlohmann::json funcs = nlohmann::json::array();
  for (const auto& sp : builtin_specs()) {
    funcs.push_back({
        {"name", std::string(sp.name)},
        {"signature", std::string(sp.signature)},
        {"description", std::string(sp.description)},
        {"example", std::string(sp.example)},
    });
  }

  nlohmann::json ref = {
      {"syntax", {
          {"constants", nlohmann::json::array({"true", "false", "null"})},
          {"operators", nlohmann::json::array({"and / &&", "or / ||", "not / !", "==", "!=", "<", "<=", ">", ">=", "in", "not in", "?? (fallback if empty/null)", "cond ? a : b", "+", "-", "*", "/", "%"})},
          {"template_strings", "Use backticks with ${expr}, e.g. `[${feed.title}] ${title}`"},
          {"method_syntax", "Any function can be called as fn(x, ...) or x.fn(...)"},
          {"comments", "Single-line comments starting with // or #"},
          {"short_circuit", "title_expr and description_expr only run when filter_expr returns true; fetch_article() and llm_*() are memoized per article"},
      }},
      {"variables", {
          {"shortcuts", nlohmann::json::array({"title", "link", "summary", "content", "plain_content", "author", "authors", "tags", "attrs"})},
          {"article", nlohmann::json::array({"article.id", "article.title", "article.link", "article.summary", "article.content", "article.plain_content", "article.author", "article.authors", "article.tags", "article.published_at", "article.updated_at", "article.word_count", "article.attrs", "article.namespaces"})},
          {"feed", nlohmann::json::array({"feed.title", "feed.url", "feed.link", "feed.language", "feed.attrs", "feed.namespaces"})},
      }},
      {"functions", std::move(funcs)},
      {"examples", nlohmann::json::array({
          {
              {"name", "Skip articles marked with custom skip-push attribute or element"},
              {"filter_expr", "not attr_bool(\"skip-push\")"},
              {"title_expr", ""},
              {"description_expr", ""},
          },
          {
              {"name", "Summarize everything with default LLM"},
              {"filter_expr", ""},
              {"title_expr", ""},
              {"description_expr", "llm_abstract(plain_content)"},
          },
          {
              {"name", "Filter ads, fetch full webpage, summarize"},
              {"filter_expr", "not icontains(title, \"[ad]\")"},
              {"title_expr", "`[${feed.title}] ${title}`"},
              {"description_expr", "llm_abstract(try_fetch_article() ?? plain_content)"},
          },
          {
              {"name", "Filter by tag or regex with named LLM preset"},
              {"filter_expr", "has_tag(\"cpp\") or matches(title, \"(?i)c\\\\+\\\\+26\")"},
              {"title_expr", "title"},
              {"description_expr", "llm_abstract_with(\"zh_brief\", title, try_fetch_article() ?? plain_content)"},
          },
      })},
  };

  if (llm_) {
    ref["llm"] = llm_->presets_metadata_json(false);
  }
  return ref;
}

}  // namespace rsscat::dsl
