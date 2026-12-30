#include "mailai/account_store.h"
#include "sqlite_utils.h"

namespace mailai {

Result<AccountStatuses> AccountStore::account_statuses() {
    const store_detail::SqlContext context{database_, "storage.status"};
    auto version = context.query_integer("PRAGMA user_version");
    if (!version)
        return std::unexpected(version.error());

    // 分开统计原件与失败任务，避免联接后重复计数。旧库没有认证暂停列。
    std::string sql = R"sql(
        SELECT a.id, s.last_attempt_at, s.last_success_at,
            (SELECT count(*) FROM messages m WHERE m.account_id=a.id),
            (SELECT coalesce(sum(length(m.raw)),0) FROM messages m WHERE m.account_id=a.id),
            (SELECT count(*) FROM sync_pending p WHERE p.account_id=a.id
                AND p.last_error_code IS NOT NULL),
    )sql";
    sql += *version >= 2 ? "coalesce(s.auth_paused,0)" : "0";
    sql += " FROM accounts a LEFT JOIN sync_state s ON s.account_id=a.id AND s.folder='INBOX'";
    AccountStatuses result;
    auto rows = context.scan(sql, {}, [&](const store_detail::SqlRow& row) -> Status {
        AccountId id;
        AccountStatus s;
        auto status = row.read(
            id, s.last_attempt, s.last_success, s.messages, s.raw_bytes, s.failures, s.auth_paused);
        if (!status)
            return status;
        result.emplace(std::move(id), std::move(s));
        return {};
    });
    if (!rows)
        return std::unexpected(rows.error());
    return result;
}

}  // namespace mailai
