#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>

#include "mailai/error_message.h"
#include "schema.h"
#include "sqlite_utils.h"
#include "util/secure_fs.h"

namespace mailai::store_detail {
namespace {
using Connection = std::unique_ptr<sqlite3, decltype(&sqlite3_close_v2)>;
namespace fs = std::filesystem;
constexpr auto stage = "storage.backup";

std::unexpected<Error> backup_error() {
    return std::unexpected(
        Error{ErrorCode::storage_error, error_message::storage::backup_failed, {}, {}, stage});
}

Result<Connection> open_backup(const fs::path& path, int flags) {
    sqlite3* raw = nullptr;
    const int rc = sqlite3_open_v2(path.c_str(), &raw, flags | SQLITE_OPEN_NOFOLLOW, nullptr);
    Connection db{raw, &sqlite3_close_v2};
    if (rc != SQLITE_OK)
        return std::unexpected(sqlite_error(raw, rc, stage));
    return db;
}

Status copy_snapshot(sqlite3* source, const fs::path& target) {
    auto destination = open_backup(target, SQLITE_OPEN_READWRITE);
    if (!destination)
        return std::unexpected(destination.error());
    auto* db = destination->get();
    auto* backup = sqlite3_backup_init(db, "main", source, "main");
    if (!backup)
        return std::unexpected(sqlite_error(db, sqlite3_errcode(db), stage));
    const int step = sqlite3_backup_step(backup, -1);
    const int finish = sqlite3_backup_finish(backup);
    if (step != SQLITE_DONE || finish != SQLITE_OK)
        return std::unexpected(sqlite_error(db, step == SQLITE_DONE ? finish : step, stage));
    // 备份独立于源库及其 WAL，发布时只需要一个文件。
    const SqlContext context{db, stage};
    auto mode = context.query_one("PRAGMA journal_mode=DELETE", {}, decode_scalar<std::string>);
    if (!mode || *mode != "delete")
        return backup_error();
    return {};
}

// 已发布的备份应是独立文件，拒绝任何同名的旧日志或链接。
bool has_sidecars(const fs::path& path) {
    for (const auto suffix : {"-wal", "-shm", "-journal"}) {
        struct stat info{};
        if (::lstat((path.string() + suffix).c_str(), &info) == 0 || errno != ENOENT)
            return true;
    }
    return false;
}

Status verify_backup(const fs::path& path) {
    struct stat info{};
    if (has_sidecars(path) || ::lstat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode) ||
        !secure_fs::owned_by_current_user(info) || info.st_nlink != 1 ||
        (info.st_mode & 07777) != 0600)
        return backup_error();
    auto connection = open_backup(path, SQLITE_OPEN_READONLY);
    if (!connection)
        return std::unexpected(connection.error());
    auto* db = connection->get();
    const SqlContext context{db, stage};
    auto version = context.query_integer("PRAGMA user_version");
    if (!version || *version != 1)
        return backup_error();
    if (auto schema = ensure_schema(db, OpenMode::read_only); !schema)
        return schema;
    auto check = context.query_one("PRAGMA quick_check(1)", {}, decode_scalar<std::string>);
    if (!check || *check != "ok")
        return backup_error();
    return {};
}

struct TemporaryBackup {
    std::string path;
    ~TemporaryBackup() {
        if (!path.empty())
            ::unlink(path.c_str());
    }
};
}  // namespace

Status backup_version_one(sqlite3* db) {
    const char* filename = sqlite3_db_filename(db, "main");
    if (!filename || !*filename)
        return backup_error();
    const fs::path source{filename};
    auto directory = secure_fs::open_directory(source.parent_path(), secure_fs::FollowLink::no);
    if (!directory)
        return backup_error();

    const std::string base = source.string() + ".v1.bak";
    std::string target = base;
    struct stat info{};
    for (std::size_t i = 1; ::lstat(target.c_str(), &info) == 0; ++i) {
        if (auto valid = verify_backup(target); !valid)
            return valid;
        target = base + "." + std::to_string(i);
    }
    if (errno != ENOENT || has_sidecars(target))
        return backup_error();

    std::string pattern = base + ".tmp.XXXXXX";
    secure_fs::UniqueFd file{::mkstemp(pattern.data())};
    if (!file)
        return backup_error();
    TemporaryBackup temp{std::move(pattern)};
    if (::fchmod(file.get(), 0600) != 0)
        return backup_error();
    if (auto copied = copy_snapshot(db, temp.path); !copied)
        return copied;
    if (auto valid = verify_backup(temp.path); !valid)
        return valid;

    // 同目录硬链接原子发布，目标若已存在绝不覆盖。
    while (::fsync(file.get()) != 0) {
        if (errno != EINTR)
            return backup_error();
    }
    if (::link(temp.path.c_str(), target.c_str()) != 0 || ::unlink(temp.path.c_str()) != 0)
        return backup_error();
    temp.path.clear();
    if (secure_fs::sync_directory(directory->get()))
        return backup_error();
    return {};
}
}  // namespace mailai::store_detail
