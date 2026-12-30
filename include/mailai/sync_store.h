#pragma once

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <string_view>
#include <vector>

#include "mailai/mime.h"
#include "mailai/sync_types.h"

namespace mailai {

class SqliteDatabase;

class SyncStore {
public:
    explicit SyncStore(SqliteDatabase& database) noexcept : database_(database) {}

    Result<SyncState> state(const AccountId& account_id, std::string_view folder);

    Result<std::vector<RemoteKey>> pending(const AccountId& account_id, std::string_view folder);

    Result<std::size_t> known_count(
        const AccountId& account_id, std::string_view folder, std::uint32_t uid_validity);

    Result<bool> auth_paused(const AccountId& account_id, std::string_view folder);

    Result<std::vector<RemoteKey>> due_downloads(
        const AccountId& account_id, std::string_view folder, std::int64_t now, bool retry);

    // 返回本次真正插入的任务数，包含历史补收。
    Result<std::size_t> schedule(const AccountId& account_id,
        std::string_view folder,
        const MailboxSnapshot& snapshot,
        std::size_t initial_limit,
        std::size_t history_limit = 0);

    // 邮件、附件元数据和待办状态在同一个写事务中提交。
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
    SqliteDatabase& database_;
};

}  // namespace mailai
