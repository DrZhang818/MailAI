#include "mailai/sqlite_database.h"

#include <system_error>
#include <utility>

#include "schema.h"
#include "sqlite_utils.h"

namespace mailai {

SqliteDatabase::SqliteDatabase(sqlite3* db) noexcept : db_(db) {}

SqliteDatabase::~SqliteDatabase() {
    sqlite3_close_v2(db_);
}

SqliteDatabase::SqliteDatabase(SqliteDatabase&& other) noexcept
    : db_(std::exchange(other.db_, nullptr)) {}

SqliteDatabase& SqliteDatabase::operator=(SqliteDatabase&& other) noexcept {
    if (this != &other) {
        sqlite3_close_v2(db_);
        db_ = std::exchange(other.db_, nullptr);
    }
    return *this;
}

Result<SqliteDatabase> SqliteDatabase::open(const std::filesystem::path& path, OpenMode mode) {
    int flags = mode == OpenMode::read_only ? SQLITE_OPEN_READONLY : SQLITE_OPEN_READWRITE;
    if (mode == OpenMode::read_write_create)
        flags |= SQLITE_OPEN_CREATE;
    auto database_path = path;
#ifdef SQLITE_OPEN_NOFOLLOW
    flags |= SQLITE_OPEN_NOFOLLOW;
    // 兼容 macOS 的 /var 等目录别名，数据库文件名本身交给 SQLite 做无链接检查。
    if (const auto parent = path.parent_path(); !parent.empty()) {
        std::error_code error;
        const auto directory = std::filesystem::canonical(parent, error);
        if (!error)
            database_path = directory / path.filename();
    }
#endif
    sqlite3* db = nullptr;
    const int rc = sqlite3_open_v2(database_path.c_str(), &db, flags, nullptr);
    SqliteDatabase database(db);
    if (rc != SQLITE_OK)
        return std::unexpected(store_detail::sqlite_error(db, rc, "storage.open"));

    auto configured = store_detail::configure_connection(db);
    if (!configured)
        return std::unexpected(configured.error());

    auto schema = store_detail::ensure_schema(db, mode);
    if (!schema)
        return std::unexpected(schema.error());

    if (mode != OpenMode::read_only) {
        auto wal = store_detail::configure_wal(db);
        if (!wal)
            return std::unexpected(wal.error());
    }

    return database;
}

}  // namespace mailai
