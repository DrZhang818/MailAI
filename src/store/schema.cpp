#include "schema.h"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "mailai/error_message.h"
#include "sqlite_utils.h"

namespace mailai::store_detail {
namespace {
// 保留版本 1 的 SQL 文本，因为 SQLite 会保存其中的空白字符。
constexpr std::array version_one_sql{
    R"sql(CREATE TABLE accounts (
                id TEXT PRIMARY KEY NOT NULL,
                display_name TEXT NOT NULL,
                address TEXT NOT NULL,
                imap_host TEXT NOT NULL,
                imap_port INTEGER NOT NULL,
                imap_username TEXT NOT NULL,
                credential_env TEXT NOT NULL,
                tls_mode TEXT NOT NULL
            );)sql",
    R"sql(CREATE TABLE sync_state (
        account_id TEXT NOT NULL REFERENCES accounts(id) ON DELETE RESTRICT,
        folder TEXT NOT NULL CHECK(length(folder)>0),
        uid_validity INTEGER CHECK(uid_validity BETWEEN 1 AND 4294967295),
        last_discovered_uid INTEGER NOT NULL DEFAULT 0 CHECK(last_discovered_uid BETWEEN 0 AND 4294967295),
        last_attempt_at INTEGER,
        last_success_at INTEGER,
        PRIMARY KEY(account_id,folder),
        CHECK(uid_validity IS NOT NULL OR last_discovered_uid=0)
    );)sql",
    R"sql(CREATE TABLE sync_pending (
        account_id TEXT NOT NULL,
        folder TEXT NOT NULL,
        uid_validity INTEGER NOT NULL CHECK(uid_validity BETWEEN 1 AND 4294967295),
        uid INTEGER NOT NULL CHECK(uid BETWEEN 1 AND 4294967295),
        retryable INTEGER NOT NULL DEFAULT 1 CHECK(retryable IN (0,1)),
        last_error_code TEXT,
        last_error_stage TEXT NOT NULL DEFAULT '',
        last_error_message TEXT NOT NULL DEFAULT '',
        PRIMARY KEY(account_id,folder,uid_validity,uid),
        FOREIGN KEY(account_id,folder) REFERENCES sync_state(account_id,folder) ON DELETE RESTRICT,
        CHECK(last_error_code IS NOT NULL OR (last_error_stage='' AND last_error_message=''))
    );)sql",
    R"sql(CREATE TABLE messages (
        id INTEGER PRIMARY KEY AUTOINCREMENT,
        account_id TEXT NOT NULL REFERENCES accounts(id) ON DELETE RESTRICT,
        folder TEXT NOT NULL CHECK(length(folder)>0),
        uid_validity INTEGER NOT NULL CHECK(uid_validity BETWEEN 1 AND 4294967295),
        uid INTEGER NOT NULL CHECK(uid BETWEEN 1 AND 4294967295),
        sender TEXT NOT NULL,
        subject TEXT NOT NULL,
        body TEXT NOT NULL,
        received_at_utc INTEGER NOT NULL,
        raw BLOB NOT NULL,
        parse_state TEXT NOT NULL CHECK(parse_state IN ('parsed','failed')),
        parse_error TEXT NOT NULL DEFAULT '',
        historical INTEGER NOT NULL DEFAULT 0 CHECK(historical IN (0,1)),
        message_id TEXT NOT NULL DEFAULT '',
        in_reply_to TEXT NOT NULL DEFAULT '',
        references_header TEXT NOT NULL DEFAULT '',
        UNIQUE(account_id,folder,uid_validity,uid),
        CHECK((parse_state='parsed' AND parse_error='') OR
              (parse_state='failed' AND length(parse_error)>0 AND subject='(解析失败)' AND body=''))
    );)sql",
    R"sql(CREATE TABLE attachments (
        mail_id INTEGER NOT NULL REFERENCES messages(id) ON DELETE CASCADE,
        ordinal INTEGER NOT NULL CHECK(ordinal>=0),
        name TEXT NOT NULL,
        media_type TEXT NOT NULL,
        size_bytes INTEGER NOT NULL CHECK(size_bytes>=0),
        PRIMARY KEY(mail_id,ordinal)
    );)sql",
    "CREATE INDEX messages_inbox_order ON messages(received_at_utc DESC,id ASC);",
    "CREATE INDEX messages_account_order ON messages(account_id,received_at_utc DESC,id ASC);"
};

constexpr std::array version_two_sql{
    "ALTER TABLE sync_pending ADD COLUMN attempt_count INTEGER NOT NULL DEFAULT 0 "
    "CHECK(attempt_count>=0)",
    "ALTER TABLE sync_pending ADD COLUMN next_retry_at INTEGER",
    "ALTER TABLE sync_state ADD COLUMN auth_paused INTEGER NOT NULL DEFAULT 0 CHECK(auth_paused IN "
    "(0,1))"
};

Status create_tables(const SqlContext& context, const auto& statements) {
    for (const auto* sql : statements) {
        if (auto status = context.execute(sql); !status)
            return status;
    }
    return {};
}

// 提交 d0c9410 中 accounts 表的 SQLite 目录文本。
constexpr std::string_view alternate_accounts_schema = R"sql(CREATE TABLE accounts (
        id TEXT PRIMARY KEY NOT NULL,
        display_name TEXT NOT NULL,
        address TEXT NOT NULL,
        imap_host TEXT NOT NULL,
        imap_port INTEGER NOT NULL,
        imap_username TEXT NOT NULL,
        credential_env TEXT NOT NULL,
        tls_mode TEXT NOT NULL
    ))sql";

struct Object {
    std::string type;
    std::string name;
    std::string table;
    std::optional<std::string> sql;
};
using Catalog = std::vector<Object>;

Error schema_error(std::string message) {
    return {
        ErrorCode::storage_error, std::move(message), std::nullopt, std::nullopt, "storage.schema"
    };
}

Result<Object> decode_object(const SqlRow& row) {
    Object object;
    auto decoded = row.read(object.type, object.name, object.table, object.sql);
    if (!decoded)
        return std::unexpected(decoded.error());
    return object;
}

Result<Catalog> read_catalog(sqlite3* db) {
    const SqlContext sql{db, "storage.schema"};
    return sql.query_all(
        "SELECT type,name,tbl_name,sql FROM main.sqlite_schema "
        "WHERE name NOT IN ('sqlite_stat1','sqlite_stat4') ORDER BY type,name",
        {},
        decode_object);
}

Result<Catalog> build_catalog(int version) {
    sqlite3* raw = nullptr;
    const int rc =
        sqlite3_open_v2(":memory:", &raw, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);

    const std::unique_ptr<sqlite3, decltype(&sqlite3_close_v2)> reference{raw, &sqlite3_close_v2};
    if (rc != SQLITE_OK)
        return std::unexpected(sqlite_error(raw, rc, "storage.schema"));

    const SqlContext context{raw, "storage.schema"};
    if (auto created = create_tables(context, version_one_sql); !created)
        return std::unexpected(created.error());
    if (version == 2) {
        if (auto created = create_tables(context, version_two_sql); !created)
            return std::unexpected(created.error());
    }
    return read_catalog(raw);
}

// 同一进程内各版本的目录只构造一次，不保留临时连接。
const Result<Catalog>& reference_catalog(int version) {
    if (version == 1) {
        static const auto legacy = build_catalog(1);
        return legacy;
    }
    static const auto current = build_catalog(schema_version);
    return current;
}

bool matches_object(const Object& actual, const Object& expected) {
    if (actual.type != expected.type || actual.name != expected.name ||
        actual.table != expected.table) {
        return false;
    }
    return actual.sql == expected.sql || (actual.type == "table" && actual.name == "accounts" &&
                                             actual.sql == alternate_accounts_schema);
}

Status compare_catalogs(const Catalog& actual, const Catalog& expected) {
    std::size_t i = 0;
    while (i < actual.size() && i < expected.size() && matches_object(actual[i], expected[i])) ++i;

    if (i == actual.size() && i == expected.size())
        return {};

    if (i == actual.size())
        return std::unexpected(
            schema_error(error_message::storage::missing_schema_object + expected[i].name));

    if (i == expected.size())
        return std::unexpected(
            schema_error(error_message::storage::unexpected_schema_object + actual[i].name));

    const auto actual_key = std::tie(actual[i].type, actual[i].name);
    const auto expected_key = std::tie(expected[i].type, expected[i].name);

    if (actual_key < expected_key)
        return std::unexpected(
            schema_error(error_message::storage::unexpected_schema_object + actual[i].name));

    if (expected_key < actual_key)
        return std::unexpected(
            schema_error(error_message::storage::missing_schema_object + expected[i].name));

    return std::unexpected(
        schema_error(error_message::storage::schema_mismatch + expected[i].name));
}
Status validate_catalog(sqlite3* db, int version) {
    auto actual = read_catalog(db);
    if (!actual)
        return std::unexpected(actual.error());
    const auto& expected = reference_catalog(version);
    if (!expected)
        return std::unexpected(expected.error());
    return compare_catalogs(*actual, *expected);
}

Status migrate_to_two(sqlite3* db, const SqlContext& context) {
    auto created = create_tables(context, version_two_sql);
    if (!created)
        return created;
    // v1 只能通过当时保存的诊断识别超限。冻结旧文本，避免新版提示变动影响迁移。
    constexpr std::string_view legacy_size_error = "IMAP message exceeds download size limit";
    auto paused = context.execute(
        "UPDATE sync_pending SET retryable=0,last_error_code='message_too_large' "
        "WHERE retryable=1 AND last_error_code='protocol_error' AND last_error_message=?1",
        {legacy_size_error});
    if (!paused)
        return paused;
    auto local =
        context.execute("UPDATE sync_pending SET retryable=0 WHERE last_error_code='parse_error'");
    if (!local)
        return local;
    if (auto valid = validate_catalog(db, 2); !valid)
        return valid;
    return context.execute("PRAGMA main.user_version=2");
}
}  // namespace

Status ensure_schema(sqlite3* db, OpenMode mode) {
    const SqlContext context{db, "storage.schema"};
    const bool writable = mode != OpenMode::read_only;
    std::optional<std::int64_t> backed_up;
    if (writable) {
        auto version = context.query_integer("PRAGMA main.user_version");
        if (!version)
            return std::unexpected(version.error());
        if (*version == 1) {
            auto stamp = context.query_integer("PRAGMA main.data_version");
            if (!stamp)
                return std::unexpected(stamp.error());
            if (auto valid = ensure_schema(db, OpenMode::read_only); !valid)
                return valid;
            if (auto backup = backup_version_one(db); !backup)
                return backup;
            backed_up = *stamp;
        }
    }
    auto transaction = context.begin(writable ? TransactionMode::write : TransactionMode::read);
    if (!transaction)
        return std::unexpected(transaction.error());
    auto version = context.query_integer("PRAGMA main.user_version");
    if (!version)
        return std::unexpected(version.error());
    if (*version < 0 || *version > schema_version)
        return std::unexpected(schema_error(
            error_message::storage::unsupported_database_version + std::to_string(*version)));

    const SqlContext initialize{db, "storage.initialize"};
    if (*version == 0) {
        auto actual = read_catalog(db);
        if (!actual)
            return std::unexpected(actual.error());
        if (!actual->empty())
            return std::unexpected(
                schema_error(error_message::storage::nonempty_unversioned_database));
        if (!writable)
            return std::unexpected(schema_error(error_message::storage::readonly_initialization));
        if (auto created = create_tables(initialize, version_one_sql); !created)
            return created;
    } else {
        if (auto valid = validate_catalog(db, static_cast<int>(*version)); !valid)
            return valid;
    }
    if (writable && *version == 1) {
        auto stamp = context.query_integer("PRAGMA main.data_version");
        if (!stamp)
            return std::unexpected(stamp.error());
        if (backed_up != *stamp)
            return std::unexpected(schema_error(error_message::storage::source_changed));
    }
    if (writable && *version < 2) {
        const SqlContext upgrade{db, "storage.migrate"};
        if (auto migrated = migrate_to_two(db, *version == 0 ? initialize : upgrade); !migrated)
            return migrated;
    }
    return context.commit(*transaction);
}
}  // namespace mailai::store_detail
