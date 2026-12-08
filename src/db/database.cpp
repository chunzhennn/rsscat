#include <db/database.hpp>

#include <db/migrations.hpp>

namespace rsscat::db {

Database::Database(SqliteConn conn) : conn_(std::move(conn)) {}

Database::~Database() {
  shutdown();
}

Result<std::shared_ptr<Database>> Database::open(const std::string& path) {
  auto conn = SqliteConn::open(path);
  if (!conn) return std::unexpected(conn.error());
  if (auto v = run_migrations(*conn); !v) return std::unexpected(v.error());
  return std::shared_ptr<Database>(new Database(std::move(*conn)));
}

void Database::shutdown() {
  if (stopped_) return;
  stopped_ = true;
  pool_.join();
  (void)conn_.checkpoint_wal();
}

}  // namespace rsscat::db
