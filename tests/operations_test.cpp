#include "mailai/operations.h"

#include <filesystem>
#include <fstream>
#include <iostream>

#include "mailai/sqlite_database.h"
#include "store_test_support.h"

namespace {
using namespace mailai;

void check_arguments(const MailOperations& operations, DataSource source) {
    for (const auto& invalid :
        {InboxQuery{.account_id = "missing", .limit = 0},
            InboxQuery{.account_id = "missing", .offset = -1},
            InboxQuery{.account_id = "missing", .order = static_cast<InboxOrder>(42)}}) {
        const auto list = operations.list(source, invalid);
        expect(!list && list.error().code == ErrorCode::invalid_argument &&
                   list.error().account_id == invalid.account_id,
            "invalid query must precede account and cache lookup");
    }
    const auto zero = operations.find(source, 0);
    expect(!zero && zero.error().code == ErrorCode::invalid_argument && zero.error().mail_id == 0,
        "mail ID zero is always invalid");
}

void check_empty_cache(const MailOperations& operations) {
    check_arguments(operations, DataSource::cache);
    const auto all = operations.list(DataSource::cache, {});
    expect(all && all->empty(), "a missing or empty cache has no messages");
    const auto filtered = operations.list(DataSource::cache, {.account_id = "missing"});
    expect(!filtered && filtered.error().code == ErrorCode::unknown_account,
        "a missing or empty cache has no matching account");
    const auto missing = operations.find(DataSource::cache, 1);
    expect(!missing && missing.error().code == ErrorCode::mail_not_found,
        "a valid ID in an empty cache is a lookup miss");
}

void test_read_contract() {
    store_test::TempDirectory dir;
    const auto cache = dir.path() / "cache";
    const auto operations = make_runtime_operations({{"MAILAI_DATA_DIR", cache.string()}});
    check_arguments(operations, DataSource::demo);
    check_empty_cache(operations);
    expect(!std::filesystem::exists(cache), "reading must not create a cache directory");
    std::filesystem::create_directory(cache);
    const auto path = cache / "cache.sqlite3";
    expect(!SqliteDatabase::open(path, OpenMode::read_write_existing) &&
               !std::filesystem::exists(path),
        "opening an existing writer cannot silently recreate a missing database");
    std::ofstream{path} << "broken cache";
    check_arguments(operations, DataSource::cache);
    const auto unknown = static_cast<DataSource>(42);
    const auto list = operations.list(unknown, {});
    const auto find = operations.find(unknown, 1);
    expect(!list && list.error().code == ErrorCode::invalid_argument && !find &&
               find.error().code == ErrorCode::invalid_argument,
        "an invalid source cannot fall through to the real cache");
    const auto failed = operations.list(DataSource::cache, {});
    expect(!failed && failed.error().code == ErrorCode::storage_error,
        "valid requests must report a broken cache");
    std::filesystem::remove(path);
    expect(
        SqliteDatabase::open(path, OpenMode::read_write_create).has_value(), "create empty cache");
    check_empty_cache(operations);
}

void test_invalid_sync_options() {
    const auto operations = make_runtime_operations({});
    for (const auto mode : {SyncMode::retry, SyncMode::reparse, static_cast<SyncMode>(42)}) {
        const auto result = operations.sync({.history_limit = 1, .mode = mode});
        expect(!result && result.error().code == ErrorCode::invalid_argument,
            "reject incompatible sync options before reading configuration");
    }
}
}  // namespace

int main() {
    try {
        test_read_contract();
        test_invalid_sync_options();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
