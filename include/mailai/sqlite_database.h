#pragma once

#include <filesystem>

#include "mailai/model.h"

struct sqlite3;

namespace mailai {

namespace store_detail {
class SqlContext;
}

enum class OpenMode { read_only, read_write_create, read_write_existing };

// 独占连接。先将数据库移到最终位置，再构造借用它的 Store，借用期间不得移动或销毁。
class SqliteDatabase {
public:
    static Result<SqliteDatabase> open(const std::filesystem::path& path, OpenMode mode);

    ~SqliteDatabase();

    SqliteDatabase(const SqliteDatabase&) = delete;
    SqliteDatabase& operator=(const SqliteDatabase&) = delete;

    SqliteDatabase(SqliteDatabase&& other) noexcept;
    SqliteDatabase& operator=(SqliteDatabase&& other) noexcept;

private:
    friend class store_detail::SqlContext;

    explicit SqliteDatabase(sqlite3* db) noexcept;

    sqlite3* db_{nullptr};
};

}  // namespace mailai
