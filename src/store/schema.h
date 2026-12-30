#pragma once

#include "mailai/sqlite_database.h"

namespace mailai::store_detail {
inline constexpr int schema_version = 2;
Status backup_version_one(sqlite3* db);
Status ensure_schema(sqlite3* db, OpenMode mode);
}  // namespace mailai::store_detail
