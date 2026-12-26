#pragma once

#include <cstddef>
#include <ctime>
#include <filesystem>
#include <string_view>
#include <vector>

#include "mailai/config.h"
#include "mailai/inbox.h"
#include "mailai/mime.h"
#include "mailai/model.h"
#include "mailai/sync_types.h"

struct sqlite3;

namespace mailai {

enum class OpenMode { read_only, read_write_create, read_write_existing };

class SqliteStore {
public:
    static Result<SqliteStore> open(const std::filesystem::path& path, OpenMode mode);

    ~SqliteStore();

    SqliteStore(const SqliteStore&) = delete;
    SqliteStore& operator=(const SqliteStore&) = delete;

    SqliteStore(SqliteStore&& other) noexcept;
    SqliteStore& operator=(SqliteStore&& other) noexcept;

    Status ensure_account(const Account& account, const ImapSettings& imap);

    Status check_account_identity(const Account& account, const ImapSettings& imap);

    Result<std::vector<InboxItem>> list(const InboxQuery& query);

    Result<Mail> find(MailId id);

    Result<std::string> read_raw(MailId id);

    Result<SyncState> state(const AccountId& account_id, std::string_view folder);

    Result<std::vector<RemoteKey>> pending(const AccountId& account_id, std::string_view folder);

    Result<std::size_t> known_count(
        const AccountId& account_id, std::string_view folder, std::uint32_t uid_validity);

    Result<bool> auth_paused(const AccountId& account_id, std::string_view folder);

    Result<std::vector<RemoteKey>> due_downloads(
        const AccountId& account_id, std::string_view folder, std::int64_t now, bool retry);

    Result<std::vector<MailId>> failed_parses();

    // 返回本次真正插入的任务数，包含历史补收。
    Result<std::size_t> schedule(const AccountId& account_id,
        std::string_view folder,
        const MailboxSnapshot& snapshot,
        std::size_t initial_limit,
        std::size_t history_limit = 0);

    // 返回 ID 表示持久化成功，包括解析失败但已保存的情况。
    // 只有解析和持久化均成功时，才将邮件计为同步成功。
    Result<MailId> complete(const FetchedMail& mail, const Result<ParsedMail>& parsed);

    Status fail(
        const RemoteKey& key, const Error& error, std::int64_t failed_at = std::time(nullptr));

    Status record_outcome(const AccountId& account_id,
        std::string_view folder,
        const Result<SyncSummary>& outcome,
        std::int64_t attempted_at);

private:
    explicit SqliteStore(sqlite3* db) noexcept;

    sqlite3* db_{nullptr};
};

}  // namespace mailai
