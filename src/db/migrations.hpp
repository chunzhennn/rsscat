#pragma once

#include <common/error.hpp>
#include <db/sqlite_conn.hpp>

namespace rsscat::db {

[[nodiscard]] Result<int> run_migrations(SqliteConn& conn);

}  // namespace rsscat::db
