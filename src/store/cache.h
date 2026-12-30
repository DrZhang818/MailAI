#pragma once

#include <filesystem>
#include <optional>

#include "mailai/data_dir_lock.h"
#include "mailai/sqlite_database.h"

namespace mailai::cache {

// 按成员声明的逆序析构，确保关闭数据库之后才释放写锁。
struct Writer {
    DataDirLock lock;
    SqliteDatabase database;
};

enum class Creation { existing_only, allow };

// 目录或文件缺失时，只读及 existing_only 返回空值，其他错误按原样上报。
Result<std::optional<SqliteDatabase>> open_reader(const std::filesystem::path& directory);
Result<std::optional<Writer>> open_writer(
    const std::filesystem::path& directory, Creation creation);

}  // namespace mailai::cache
