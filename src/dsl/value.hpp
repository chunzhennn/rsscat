#pragma once

#include <cstdint>
#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <variant>
#include <vector>

namespace rsscat::dsl {

struct Value;
using List = std::vector<Value>;
using Map = std::map<std::string, Value>;

struct Value {
  using Storage = std::variant<std::monostate, bool, std::int64_t, double, std::string, List, Map>;
  Storage data = std::monostate{};

  Value() = default;
  Value(std::nullptr_t) : data(std::monostate{}) {}
  Value(bool b) : data(b) {}
  Value(std::int64_t i) : data(i) {}
  Value(int i) : data(static_cast<std::int64_t>(i)) {}
  Value(double d) : data(d) {}
  Value(std::string s) : data(std::move(s)) {}
  Value(const char* s) : data(std::string(s)) {}
  Value(List l) : data(std::move(l)) {}
  Value(Map m) : data(std::move(m)) {}

  [[nodiscard]] bool is_null() const noexcept { return std::holds_alternative<std::monostate>(data); }
  [[nodiscard]] bool is_bool() const noexcept { return std::holds_alternative<bool>(data); }
  [[nodiscard]] bool is_int() const noexcept { return std::holds_alternative<std::int64_t>(data); }
  [[nodiscard]] bool is_double() const noexcept { return std::holds_alternative<double>(data); }
  [[nodiscard]] bool is_number() const noexcept { return is_int() || is_double(); }
  [[nodiscard]] bool is_string() const noexcept { return std::holds_alternative<std::string>(data); }
  [[nodiscard]] bool is_list() const noexcept { return std::holds_alternative<List>(data); }
  [[nodiscard]] bool is_map() const noexcept { return std::holds_alternative<Map>(data); }

  [[nodiscard]] bool as_bool() const noexcept {
    if (auto* b = std::get_if<bool>(&data)) return *b;
    if (auto* i = std::get_if<std::int64_t>(&data)) return *i != 0;
    if (auto* d = std::get_if<double>(&data)) return *d != 0.0;
    if (auto* s = std::get_if<std::string>(&data)) return !s->empty();
    if (auto* l = std::get_if<List>(&data)) return !l->empty();
    if (auto* m = std::get_if<Map>(&data)) return !m->empty();
    return false;
  }

  [[nodiscard]] bool is_empty_for_coalesce() const noexcept {
    if (is_null()) return true;
    if (auto* s = std::get_if<std::string>(&data)) return s->empty();
    if (auto* l = std::get_if<List>(&data)) return l->empty();
    if (auto* m = std::get_if<Map>(&data)) return m->empty();
    return false;
  }

  [[nodiscard]] double as_number() const noexcept {
    if (auto* i = std::get_if<std::int64_t>(&data)) return static_cast<double>(*i);
    if (auto* d = std::get_if<double>(&data)) return *d;
    return 0.0;
  }

  [[nodiscard]] std::string to_string() const {
    if (is_null()) return {};
    if (auto* b = std::get_if<bool>(&data)) return *b ? "true" : "false";
    if (auto* i = std::get_if<std::int64_t>(&data)) return std::to_string(*i);
    if (auto* d = std::get_if<double>(&data)) {
      std::string s = std::to_string(*d);
      while (s.find('.') != std::string::npos && (s.back() == '0' || s.back() == '.')) {
        bool dot = (s.back() == '.');
        s.pop_back();
        if (dot) break;
      }
      return s;
    }
    if (auto* s = std::get_if<std::string>(&data)) return *s;
    if (auto* l = std::get_if<List>(&data)) {
      std::string out;
      for (std::size_t i = 0; i < l->size(); ++i) {
        if (i > 0) out += ", ";
        out += (*l)[i].to_string();
      }
      return out;
    }
    if (std::holds_alternative<Map>(data)) return to_json().dump();
    return {};
  }

  [[nodiscard]] nlohmann::json to_json() const {
    if (is_null()) return nullptr;
    if (auto* b = std::get_if<bool>(&data)) return *b;
    if (auto* i = std::get_if<std::int64_t>(&data)) return *i;
    if (auto* d = std::get_if<double>(&data)) return *d;
    if (auto* s = std::get_if<std::string>(&data)) return *s;
    if (auto* l = std::get_if<List>(&data)) {
      nlohmann::json arr = nlohmann::json::array();
      for (const auto& elem : *l) arr.push_back(elem.to_json());
      return arr;
    }
    if (auto* m = std::get_if<Map>(&data)) {
      nlohmann::json obj = nlohmann::json::object();
      for (const auto& [k, v] : *m) obj[k] = v.to_json();
      return obj;
    }
    return nullptr;
  }

  [[nodiscard]] bool equals(const Value& other) const noexcept {
    if (is_number() && other.is_number()) {
      return as_number() == other.as_number();
    }
    if (data.index() != other.data.index()) return false;
    if (is_null()) return true;
    if (is_bool()) return std::get<bool>(data) == std::get<bool>(other.data);
    if (is_string()) return std::get<std::string>(data) == std::get<std::string>(other.data);
    if (is_list()) {
      const auto& a = std::get<List>(data);
      const auto& b = std::get<List>(other.data);
      if (a.size() != b.size()) return false;
      for (std::size_t i = 0; i < a.size(); ++i) {
        if (!a[i].equals(b[i])) return false;
      }
      return true;
    }
    if (is_map()) {
      const auto& a = std::get<Map>(data);
      const auto& b = std::get<Map>(other.data);
      if (a.size() != b.size()) return false;
      for (const auto& [k, v] : a) {
        const auto it = b.find(k);
        if (it == b.end() || !v.equals(it->second)) return false;
      }
      return true;
    }
    return false;
  }
};

}  // namespace rsscat::dsl
