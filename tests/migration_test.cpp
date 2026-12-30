#include <sys/stat.h>

#include <iostream>

#include "mailai/mail_read_store.h"
#include "mailai/sqlite_database.h"
#include "store/schema.h"
#include "store/sqlite_utils.h"
#include "store_test_support.h"

namespace {
using namespace mailai;
using namespace store_test;

void seed(const Database& db) {
    db.execute(read_file("v1.sql"));
    db.execute("PRAGMA journal_mode=WAL; PRAGMA wal_autocheckpoint=0");
    insert_account(db);
    db.execute(R"sql(
        INSERT INTO sync_state VALUES('school','INBOX',77,105,50,40);
        INSERT INTO messages(id,account_id,folder,uid_validity,uid,sender,subject,body,
                             received_at_utc,raw,parse_state)
        VALUES(42,'school','INBOX',77,101,'test','subject','body',101,x'410042','parsed');
        INSERT INTO attachments VALUES(42,0,'test','text/plain',3);
        INSERT INTO sync_pending VALUES('school','INBOX',77,102,1,'network_error','fetch','test'),
            ('school','INBOX',77,103,0,'remote_gone','fetch','test'),
            ('school','INBOX',77,104,1,'protocol_error','imap.fetch','IMAP message exceeds download size limit');
    )sql");
}

void check_data(const Database& db, int version) {
    expect(db.integer("PRAGMA user_version") == version &&
               db.integer("SELECT last_discovered_uid FROM sync_state") == 105 &&
               db.integer("SELECT id FROM messages WHERE raw=x'410042'") == 42 &&
               db.integer("SELECT mail_id FROM attachments") == 42 &&
               db.integer("SELECT count(*) FROM sync_pending") == 3,
        "cache contents or version lost");
}

void test_migrate() {
    TempDirectory dir;
    auto path = dir.path() / "cache.sqlite3";
    auto backup = dir.path() / "cache.sqlite3.v1.bak";
    Database db(path);
    seed(db);
    expect(std::filesystem::file_size(path.string() + "-wal") > 0, "WAL should contain changes");
    {
        auto readonly = SqliteDatabase::open(path, OpenMode::read_only);
        expect(readonly && MailReadStore{*readonly}.find(42) && !std::filesystem::exists(backup),
            "read v1 without writing");
        check_data(db, 1);
    }
    auto database = SqliteDatabase::open(path, OpenMode::read_write_create);
    expect(database.has_value(), "upgrade v1");
    check_data(db, 2);
    struct stat info{};
    expect(::stat(backup.c_str(), &info) == 0 && (info.st_mode & 0777) == 0600, "private backup");
    check_data(Database(backup, SQLITE_OPEN_READONLY), 1);
    expect(
        db.text("SELECT last_error_code FROM sync_pending WHERE uid=104") == "message_too_large" &&
            db.integer("SELECT retryable FROM sync_pending WHERE uid=104") == 0,
        "known old size failures should pause immediately");
    expect(db.integer("SELECT attempt_count FROM sync_pending WHERE uid=102") == 0 &&
               db.integer("SELECT retryable FROM sync_pending WHERE uid=103") == 0,
        "existing pending jobs preserved");
    expect(SqliteDatabase::open(path, OpenMode::read_write_create).has_value() &&
               !std::filesystem::exists(backup.string() + ".1"),
        "current schema needs no new backup");
}

struct Denial {
    int action;
    sqlite3* db;
};

int deny(void* data, int action, const char* a, const char* b, const char*, const char*) {
    if (action == static_cast<Denial*>(data)->action &&
        (action == SQLITE_ALTER_TABLE ||
            (action == SQLITE_PRAGMA && b && std::string_view{b} == "2") ||
            (action == SQLITE_TRANSACTION && a && std::string_view{a} == "COMMIT" &&
                sqlite3_txn_state(static_cast<Denial*>(data)->db, "main") == SQLITE_TXN_WRITE)))
        return SQLITE_DENY;
    return SQLITE_OK;
}

void test_rollback() {
    for (int action : {SQLITE_ALTER_TABLE, SQLITE_PRAGMA, SQLITE_TRANSACTION}) {
        TempDirectory dir;
        auto path = dir.path() / "old.db";
        Database db(path);
        seed(db);
        const auto before = db.catalog();
        Denial denial{action, db.get()};
        sqlite3_set_authorizer(db.get(), deny, &denial);
        auto result = store_detail::ensure_schema(db.get(), OpenMode::read_write_create);
        sqlite3_set_authorizer(db.get(), nullptr, nullptr);
        expect(!result && before == db.catalog() && sqlite3_get_autocommit(db.get()),
            "migration must roll back");
        check_data(db, 1);
        db.execute("UPDATE messages SET subject='newer'");
        expect(
            SqliteDatabase::open(path, OpenMode::read_write_create).has_value(), "retry migration");
        Database old(dir.path() / "old.db.v1.bak", SQLITE_OPEN_READONLY);
        Database latest(dir.path() / "old.db.v1.bak.1", SQLITE_OPEN_READONLY);
        expect(old.text("SELECT subject FROM messages") == "subject" &&
                   latest.text("SELECT subject FROM messages") == "newer",
            "backups must not be overwritten or reused");
    }
}

void test_change_after_backup() {
    TempDirectory dir;
    auto path = dir.path() / "changed.db";
    Database db(path);
    seed(db);
    Database other(path);
    // 第一次 BEGIN 用于只读校验。第二次 BEGIN 在备份发布之后准备写入。
    struct Writer {
        sqlite3* connection;
        int begins{};
        int status{SQLITE_ERROR};
    } writer{other.get()};
    const auto write_after_copy =
        [](void* data, int action, const char* a, const char*, const char*, const char*) {
            auto& writer = *static_cast<Writer*>(data);
            if (action == SQLITE_TRANSACTION && a && std::string_view{a} == "BEGIN" &&
                ++writer.begins == 2) {
                writer.status = sqlite3_exec(writer.connection,
                    "UPDATE messages SET subject='changed'",
                    nullptr,
                    nullptr,
                    nullptr);
            }
            return SQLITE_OK;
        };
    sqlite3_set_authorizer(db.get(), write_after_copy, &writer);
    auto result = store_detail::ensure_schema(db.get(), OpenMode::read_write_create);
    sqlite3_set_authorizer(db.get(), nullptr, nullptr);
    expect(writer.status == SQLITE_OK && !result && sqlite3_get_autocommit(db.get()),
        "a backup that predates another commit must block migration");
    check_data(db, 1);
    Database old(dir.path() / "changed.db.v1.bak", SQLITE_OPEN_READONLY);
    expect(old.text("SELECT subject FROM messages") == "subject" &&
               db.text("SELECT subject FROM messages") == "changed",
        "preserve both snapshots");
}

void test_backup_failure() {
    for (const auto scenario : {"symlink", "invalid", "orphan-wal"}) {
        TempDirectory dir;
        auto path = dir.path() / "old.db";
        Database db(path);
        seed(db);
        auto backup = dir.path() / "old.db.v1.bak";
        if (std::string_view{scenario} == "symlink")
            std::filesystem::create_symlink(path, backup);
        else if (std::string_view{scenario} == "orphan-wal")
            std::ofstream(backup.string() + "-wal") << "stale";
        else {
            std::ofstream(backup) << "invalid";
            ::chmod(backup.c_str(), 0600);
        }
        expect(!SqliteDatabase::open(path, OpenMode::read_write_create),
            "reject unsafe or corrupt backup");
        check_data(db, 1);
    }
}
}  // namespace

int main() {
    try {
        test_migrate();
        test_rollback();
        test_change_after_backup();
        test_backup_failure();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
