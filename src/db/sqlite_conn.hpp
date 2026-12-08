#pragma once

#include <common/error.hpp>

#include <sqlite3.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rsscat::db {

class Statement {
 public:
  Statement() = default;
  explicit Statement(sqlite3_stmt* stmt, sqlite3* db) : stmt_(stmt), db_(db) {}
  ~Statement();

  Statement(const Statement&) = delete;
  Statement& operator=(const Statement&) = delete;
  Statement(Statement&& other) noexcept;
  Statement& operator=(Statement&& other) noexcept;

  Result<void> bind_null(int idx);
  Result<void> bind_int64(int idx, std::int64_t val);
  Result<void> bind_int(int idx, int val);
  Result<void> bind_bool(int idx, bool val);
  Result<void> bind_text(int idx, std::string_view val);
  Result<void> bind_blob(int idx, std::span<const std::uint8_t> val);
  Result<void> bind_opt_text(int idx, const std::optional<std::string>& val);
  Result<void> bind_opt_int64(int idx, const std::optional<std::int64_t>& val);

  /// Returns true if a row is available (SQLITE_ROW), false if done (SQLITE_DONE), or Error.
  Result<bool> step();
  Result<void> step_done();
  void reset() noexcept;

  [[nodiscard]] bool col_is_null(int col) const noexcept;
  [[nodiscard]] std::int64_t col_int64(int col) const noexcept;
  [[nodiscard]] int col_int(int col) const noexcept;
  [[nodiscard]] bool col_bool(int col) const noexcept;
  [[nodiscard]] std::string col_text(int col) const;
  [[nodiscard]] std::vector<std::uint8_t> col_blob(int col) const;
  [[nodiscard]] std::optional<std::string> col_opt_text(int col) const;
  [[nodiscard]] std::optional<std::int64_t> col_opt_int64(int col) const noexcept;

 private:
  sqlite3_stmt* stmt_ = nullptr;
  sqlite3* db_ = nullptr;
};

class SqliteConn {
 public:
  SqliteConn() = default;
  ~SqliteConn();

  SqliteConn(const SqliteConn&) = delete;
  SqliteConn& operator=(const SqliteConn&) = delete;
  SqliteConn(SqliteConn&& other) noexcept;
  SqliteConn& operator=(SqliteConn&& other) noexcept;

  [[nodiscard]] static Result<SqliteConn> open(const std::string& path);

  Result<void> exec(std::string_view sql);
  Result<Statement> prepare(std::string_view sql);
  [[nodiscard]] std::int64_t last_insert_rowid() const noexcept;
  [[nodiscard]] int changes() const noexcept;
  [[nodiscard]] std::string last_error() const;
  Result<void> checkpoint_wal();
  [[nodiscard]] sqlite3* raw() const noexcept { return db_; }

 private:
  explicit SqliteConn(sqlite3* db) : db_(db) {}
  sqlite3* db_ = nullptr;
};

class Transaction {
 public:
  explicit Transaction(SqliteConn& conn);
  ~Transaction();

  Transaction(const Transaction&) = delete;
  Transaction& operator=(const Transaction&) = delete;

  Result<void> begin();
  Result<void> commit();
  void rollback() noexcept;

 private:
  SqliteConn& conn_;
  bool active_ = false;
};

}  // namespace rsscat::db
