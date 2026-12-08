#include <db/sqlite_conn.hpp>

#include <filesystem>

namespace rsscat::db {

Statement::~Statement() {
  if (stmt_) {
    sqlite3_finalize(stmt_);
  }
}

Statement::Statement(Statement&& other) noexcept : stmt_(other.stmt_), db_(other.db_) {
  other.stmt_ = nullptr;
  other.db_ = nullptr;
}

Statement& Statement::operator=(Statement&& other) noexcept {
  if (this != &other) {
    if (stmt_) {
      sqlite3_finalize(stmt_);
    }
    stmt_ = other.stmt_;
    db_ = other.db_;
    other.stmt_ = nullptr;
    other.db_ = nullptr;
  }
  return *this;
}

Result<void> Statement::bind_null(int idx) {
  if (sqlite3_bind_null(stmt_, idx) != SQLITE_OK) {
    return make_error(ErrorCode::DatabaseError, sqlite3_errmsg(db_));
  }
  return {};
}

Result<void> Statement::bind_int64(int idx, std::int64_t val) {
  if (sqlite3_bind_int64(stmt_, idx, val) != SQLITE_OK) {
    return make_error(ErrorCode::DatabaseError, sqlite3_errmsg(db_));
  }
  return {};
}

Result<void> Statement::bind_int(int idx, int val) {
  if (sqlite3_bind_int(stmt_, idx, val) != SQLITE_OK) {
    return make_error(ErrorCode::DatabaseError, sqlite3_errmsg(db_));
  }
  return {};
}

Result<void> Statement::bind_bool(int idx, bool val) {
  return bind_int(idx, val ? 1 : 0);
}

Result<void> Statement::bind_text(int idx, std::string_view val) {
  if (sqlite3_bind_text64(stmt_, idx, val.data(), static_cast<sqlite3_uint64>(val.size()),
                          SQLITE_TRANSIENT, SQLITE_UTF8) != SQLITE_OK) {
    return make_error(ErrorCode::DatabaseError, sqlite3_errmsg(db_));
  }
  return {};
}

Result<void> Statement::bind_blob(int idx, std::span<const std::uint8_t> val) {
  if (sqlite3_bind_blob64(stmt_, idx, val.data(), static_cast<sqlite3_uint64>(val.size()),
                          SQLITE_TRANSIENT) != SQLITE_OK) {
    return make_error(ErrorCode::DatabaseError, sqlite3_errmsg(db_));
  }
  return {};
}

Result<void> Statement::bind_opt_text(int idx, const std::optional<std::string>& val) {
  if (!val) return bind_null(idx);
  return bind_text(idx, *val);
}

Result<void> Statement::bind_opt_int64(int idx, const std::optional<std::int64_t>& val) {
  if (!val) return bind_null(idx);
  return bind_int64(idx, *val);
}

Result<bool> Statement::step() {
  const int rc = sqlite3_step(stmt_);
  if (rc == SQLITE_ROW) return true;
  if (rc == SQLITE_DONE) return false;
  if (rc == SQLITE_CONSTRAINT || rc == SQLITE_CONSTRAINT_UNIQUE ||
      rc == SQLITE_CONSTRAINT_PRIMARYKEY) {
    return make_error(ErrorCode::Conflict, sqlite3_errmsg(db_));
  }
  return make_error(ErrorCode::DatabaseError, sqlite3_errmsg(db_));
}

Result<void> Statement::step_done() {
  auto r = step();
  if (!r) return std::unexpected(r.error());
  return {};
}

void Statement::reset() noexcept {
  if (stmt_) {
    sqlite3_reset(stmt_);
    sqlite3_clear_bindings(stmt_);
  }
}

bool Statement::col_is_null(int col) const noexcept {
  return sqlite3_column_type(stmt_, col) == SQLITE_NULL;
}

std::int64_t Statement::col_int64(int col) const noexcept {
  return sqlite3_column_int64(stmt_, col);
}

int Statement::col_int(int col) const noexcept {
  return sqlite3_column_int(stmt_, col);
}

bool Statement::col_bool(int col) const noexcept {
  return sqlite3_column_int(stmt_, col) != 0;
}

std::string Statement::col_text(int col) const {
  const unsigned char* txt = sqlite3_column_text(stmt_, col);
  const int len = sqlite3_column_bytes(stmt_, col);
  if (!txt || len <= 0) return {};
  return std::string(reinterpret_cast<const char*>(txt), static_cast<std::size_t>(len));
}

std::vector<std::uint8_t> Statement::col_blob(int col) const {
  const void* ptr = sqlite3_column_blob(stmt_, col);
  const int len = sqlite3_column_bytes(stmt_, col);
  if (!ptr || len <= 0) return {};
  const auto* bytes = static_cast<const std::uint8_t*>(ptr);
  return std::vector<std::uint8_t>(bytes, bytes + len);
}

std::optional<std::string> Statement::col_opt_text(int col) const {
  if (col_is_null(col)) return std::nullopt;
  return col_text(col);
}

std::optional<std::int64_t> Statement::col_opt_int64(int col) const noexcept {
  if (col_is_null(col)) return std::nullopt;
  return col_int64(col);
}

SqliteConn::~SqliteConn() {
  if (db_) {
    sqlite3_close_v2(db_);
  }
}

SqliteConn::SqliteConn(SqliteConn&& other) noexcept : db_(other.db_) {
  other.db_ = nullptr;
}

SqliteConn& SqliteConn::operator=(SqliteConn&& other) noexcept {
  if (this != &other) {
    if (db_) {
      sqlite3_close_v2(db_);
    }
    db_ = other.db_;
    other.db_ = nullptr;
  }
  return *this;
}

Result<SqliteConn> SqliteConn::open(const std::string& path) {
  if (path != ":memory:" && !path.starts_with("file:")) {
    std::error_code ec;
    auto parent = std::filesystem::path(path).parent_path();
    if (!parent.empty()) {
      std::filesystem::create_directories(parent, ec);
      if (ec) {
        return make_error(ErrorCode::DatabaseError,
                          "failed to create database directory: " + ec.message());
      }
    }
  }

  sqlite3* raw = nullptr;
  const int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX |
                    (path.starts_with("file:") ? SQLITE_OPEN_URI : 0);
  if (sqlite3_open_v2(path.c_str(), &raw, flags, nullptr) != SQLITE_OK) {
    std::string msg = raw ? sqlite3_errmsg(raw) : "sqlite3_open_v2 failed";
    if (raw) sqlite3_close_v2(raw);
    return make_error(ErrorCode::DatabaseError, std::move(msg));
  }

  SqliteConn conn(raw);
  sqlite3_busy_timeout(raw, 5000);
  if (auto r = conn.exec("PRAGMA foreign_keys = ON;"); !r) return std::unexpected(r.error());
  if (path != ":memory:") {
    if (auto r = conn.exec("PRAGMA journal_mode = WAL;"); !r) return std::unexpected(r.error());
    if (auto r = conn.exec("PRAGMA synchronous = NORMAL;"); !r) return std::unexpected(r.error());
  }
  return conn;
}

Result<void> SqliteConn::exec(std::string_view sql) {
  char* errmsg = nullptr;
  std::string owned(sql);
  const int rc = sqlite3_exec(db_, owned.c_str(), nullptr, nullptr, &errmsg);
  if (rc != SQLITE_OK) {
    std::string msg = errmsg ? errmsg : sqlite3_errmsg(db_);
    if (errmsg) sqlite3_free(errmsg);
    return make_error(ErrorCode::DatabaseError, std::move(msg));
  }
  return {};
}

Result<Statement> SqliteConn::prepare(std::string_view sql) {
  sqlite3_stmt* stmt = nullptr;
  const int rc =
      sqlite3_prepare_v2(db_, sql.data(), static_cast<int>(sql.size()), &stmt, nullptr);
  if (rc != SQLITE_OK) {
    return make_error(ErrorCode::DatabaseError, sqlite3_errmsg(db_));
  }
  return Statement(stmt, db_);
}

std::int64_t SqliteConn::last_insert_rowid() const noexcept {
  return sqlite3_last_insert_rowid(db_);
}

int SqliteConn::changes() const noexcept {
  return sqlite3_changes(db_);
}

std::string SqliteConn::last_error() const {
  return db_ ? sqlite3_errmsg(db_) : "no database connection";
}

Result<void> SqliteConn::checkpoint_wal() {
  int log_frames = 0;
  int ckpt_frames = 0;
  const int rc = sqlite3_wal_checkpoint_v2(db_, nullptr, SQLITE_CHECKPOINT_TRUNCATE, &log_frames,
                                           &ckpt_frames);
  if (rc != SQLITE_OK) {
    return make_error(ErrorCode::DatabaseError, sqlite3_errmsg(db_));
  }
  return {};
}

Transaction::Transaction(SqliteConn& conn) : conn_(conn) {}

Transaction::~Transaction() {
  if (active_) {
    rollback();
  }
}

Result<void> Transaction::begin() {
  if (auto r = conn_.exec("BEGIN IMMEDIATE;"); !r) {
    return std::unexpected(r.error());
  }
  active_ = true;
  return {};
}

Result<void> Transaction::commit() {
  if (!active_) return {};
  if (auto r = conn_.exec("COMMIT;"); !r) {
    return std::unexpected(r.error());
  }
  active_ = false;
  return {};
}

void Transaction::rollback() noexcept {
  if (!active_) return;
  (void)conn_.exec("ROLLBACK;");
  active_ = false;
}

}  // namespace rsscat::db
