#include "mailai/sync_store.h"

#include <algorithm>
#include <array>
#include <functional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "mailai/error_message.h"
#include "sqlite_rows.h"
#include "sqlite_sync.h"
#include "sqlite_utils.h"
#include "sync_policy.h"

namespace mailai {
using store_detail::SqlContext;
using store_detail::SqlRow;
using store_detail::SqlValue;

namespace {
struct PendingCollector {
    const AccountId& account_id;
    std::string_view folder;
    std::vector<RemoteKey>& jobs;

    Status operator()(const SqlRow& row) const {
        std::optional<std::uint32_t> validity;
        std::optional<std::uint32_t> uid;
        auto decoded = row.read(validity, uid);
        if (!decoded)
            return decoded;
        if (!validity && !uid)
            return {};
        if (!validity || !uid || *validity == 0 || *uid == 0)
            return row.fail(error_message::storage::invalid_pending_job);

        jobs.emplace_back(account_id, std::string{folder}, *validity, *uid);
        return {};
    }
};

Status retire_previous_range(const SqlContext& context,
    const AccountId& account_id,
    std::string_view folder,
    std::uint32_t validity) {
    constexpr const char* cleanup_sql[]{
        R"sql(
                UPDATE messages SET historical = 1
                WHERE account_id = ?1 AND folder = ?2 AND uid_validity <> ?3
            )sql",
        R"sql(
                DELETE FROM sync_pending
                WHERE account_id = ?1 AND folder = ?2 AND uid_validity <> ?3
            )sql"
    };
    for (const auto* cleanup : cleanup_sql) {
        auto cleaned = context.execute(cleanup, {account_id, folder, validity});
        if (!cleaned)
            return cleaned;
    }
    return {};
}

Status save_discovery(const SqlContext& context,
    const AccountId& account_id,
    std::string_view folder,
    std::uint32_t validity,
    std::uint32_t discovered) {
    constexpr const char* save_state_sql = R"sql(
        INSERT INTO sync_state(account_id, folder, uid_validity, last_discovered_uid)
        VALUES (?1, ?2, ?3, ?4)
        ON CONFLICT(account_id, folder) DO UPDATE SET
            uid_validity = excluded.uid_validity,
            last_discovered_uid = excluded.last_discovered_uid
    )sql";
    return context.execute(save_state_sql, {account_id, folder, validity, discovered});
}

Status register_pending(const SqlContext& context,
    const AccountId& account_id,
    std::string_view folder,
    std::uint32_t validity,
    std::span<const std::uint32_t> uids) {
    constexpr const char* save_job_sql = R"sql(
        INSERT INTO sync_pending(account_id, folder, uid_validity, uid)
        SELECT ?1, ?2, ?3, ?4
        WHERE NOT EXISTS (
            SELECT 1 FROM messages
            WHERE account_id = ?1 AND folder = ?2 AND uid_validity = ?3
                AND uid = ?4 AND parse_state = 'parsed'
        )
        ON CONFLICT(account_id, folder, uid_validity, uid) DO NOTHING
    )sql";
    auto rows = uids | std::views::transform(
                           [](std::uint32_t uid) { return std::array<SqlValue, 1>{uid}; });
    return context.execute_many(save_job_sql, {account_id, folder, validity}, rows);
}

Status register_history(const SqlContext& context,
    const AccountId& account_id,
    std::string_view folder,
    std::uint32_t validity,
    std::span<const std::uint32_t> candidates,
    std::size_t limit) {
    if (candidates.empty() || limit == 0)
        return {};

    // 不占用历史补收名额的 UID 包括已经缓存的邮件，以及所有已登记的任务（含停止重试的任务）。
    constexpr const char* known_sql = R"sql(
        SELECT uid FROM messages
        WHERE account_id = ?1 AND folder = ?2 AND uid_validity = ?3 AND uid BETWEEN ?4 AND ?5
        UNION
        SELECT uid FROM sync_pending
        WHERE account_id = ?1 AND folder = ?2 AND uid_validity = ?3 AND uid BETWEEN ?4 AND ?5
        ORDER BY uid
    )sql";
    const auto [low, high] = std::ranges::minmax(candidates);
    auto known = context.query_all(known_sql,
        {account_id, folder, validity, low, high},
        store_detail::decode_scalar<std::uint32_t>);
    if (!known)
        return std::unexpected(known.error());

    std::vector<std::uint32_t> selected;
    selected.reserve(std::min(limit, candidates.size()));
    for (const auto uid : candidates | std::views::reverse) {
        if (std::ranges::binary_search(*known, uid))
            continue;
        selected.push_back(uid);
        if (selected.size() == limit)
            break;
    }
    return register_pending(context, account_id, folder, validity, selected);
}
}  // namespace

namespace store_detail {
Result<SyncState> load_sync_state(
    const SqlContext& context, const AccountId& account_id, std::string_view folder) {
    constexpr const char* sql = R"sql(
        SELECT s.uid_validity, COALESCE(s.last_discovered_uid, 0),
               s.last_attempt_at, s.last_success_at
        FROM accounts AS a
        LEFT JOIN sync_state AS s ON s.account_id = a.id AND s.folder = ?2
        WHERE a.id = ?1
    )sql";

    auto found = context.query_one(sql, {account_id, folder}, decode_sync_state);
    if (!found)
        return std::unexpected(found.error());
    if (!*found)
        return context.fail(ErrorCode::unknown_account, error_message::common::unknown_account);

    return std::move(**found);
}
}  // namespace store_detail

Result<SyncState> SyncStore::state(const AccountId& account_id, std::string_view folder) {
    const SqlContext context{database_, "storage.state", account_id};
    if (account_id.empty() || folder.empty()) {
        return context.fail(
            ErrorCode::invalid_argument, error_message::storage::account_folder_required);
    }
    return store_detail::load_sync_state(context, account_id, folder);
}

Result<std::vector<RemoteKey>> SyncStore::pending(
    const AccountId& account_id, std::string_view folder) {
    const SqlContext context{database_, "storage.pending", account_id};
    if (account_id.empty() || folder.empty()) {
        return context.fail(
            ErrorCode::invalid_argument, error_message::storage::account_folder_required);
    }

    constexpr const char* sql = R"sql(
        SELECT p.uid_validity, p.uid
        FROM accounts AS a
        LEFT JOIN sync_state AS s
            ON s.account_id = a.id AND s.folder = ?2
        LEFT JOIN sync_pending AS p
            ON p.account_id = s.account_id
            AND p.folder = s.folder
            AND p.uid_validity = s.uid_validity
            AND p.retryable = 1
        WHERE a.id = ?1
        ORDER BY p.uid ASC
    )sql";

    std::vector<RemoteKey> result;
    auto rows =
        context.scan(sql, {account_id, folder}, PendingCollector{account_id, folder, result});
    if (!rows)
        return std::unexpected(rows.error());
    if (!*rows)
        return context.fail(ErrorCode::unknown_account, error_message::common::unknown_account);

    return result;
}

Result<std::size_t> SyncStore::known_count(
    const AccountId& account_id, std::string_view folder, std::uint32_t uid_validity) {
    const SqlContext context{database_, "storage.history", account_id};
    // 分别走两个远端键索引。解析失败可能重复计数，只会略微扩大查询范围。
    constexpr const char* sql = R"sql(
        SELECT (SELECT count(*) FROM messages
                WHERE account_id=?1 AND folder=?2 AND uid_validity=?3)
             + (SELECT count(*) FROM sync_pending
                WHERE account_id=?1 AND folder=?2 AND uid_validity=?3)
    )sql";
    auto count = context.query_one(
        sql, {account_id, folder, uid_validity}, store_detail::decode_scalar<std::uint64_t>);
    if (!count)
        return std::unexpected(count.error());
    return count->value_or(0);
}

Result<bool> SyncStore::auth_paused(const AccountId& account_id, std::string_view folder) {
    const SqlContext context{database_, "storage.state", account_id};
    auto paused =
        context.query_one("SELECT auth_paused FROM sync_state WHERE account_id=?1 AND folder=?2",
            {account_id, folder},
            store_detail::decode_scalar<bool>);
    if (!paused)
        return std::unexpected(paused.error());
    return paused->value_or(false);
}

Result<std::vector<RemoteKey>> SyncStore::due_downloads(
    const AccountId& account_id, std::string_view folder, std::int64_t now, bool retry) {
    const SqlContext context{database_, "storage.pending", account_id};
    constexpr const char* sql = R"sql(
        SELECT p.uid_validity, p.uid, p.retryable, coalesce(p.last_error_code,'')
        FROM sync_pending AS p JOIN sync_state AS s USING(account_id,folder,uid_validity)
        WHERE p.account_id=?1 AND p.folder=?2
          AND (?4 OR (p.retryable=1 AND (p.next_retry_at IS NULL OR p.next_retry_at<=?3)))
        ORDER BY p.uid
    )sql";
    std::vector<RemoteKey> result;
    auto rows =
        context.scan(sql, {account_id, folder, now, retry}, [&](const SqlRow& row) -> Status {
            std::uint32_t validity{}, uid{};
            bool retryable{};
            std::string last_error;
            if (auto decoded = row.read(validity, uid, retryable, last_error); !decoded)
                return decoded;
            if (!sync_policy::accepts_download(retryable, last_error))
                return {};
            if (!validity || !uid)
                return row.fail(error_message::storage::invalid_pending_job);
            result.emplace_back(account_id, std::string{folder}, validity, uid);
            return {};
        });
    if (!rows)
        return std::unexpected(rows.error());
    return result;
}

Result<std::size_t> SyncStore::schedule(const AccountId& account_id,
    std::string_view folder,
    const MailboxSnapshot& snapshot,
    std::size_t initial_limit,
    std::size_t history_limit) {
    const SqlContext context{database_, "storage.schedule", account_id};
    if (account_id.empty() || folder.empty() || snapshot.uid_validity == 0 || initial_limit == 0) {
        return context.fail(
            ErrorCode::invalid_argument, error_message::storage::invalid_discovery_settings);
    }
    if (std::ranges::contains(snapshot.uids, 0U) ||
        std::ranges::contains(snapshot.arrival_uids, 0U)) {
        return context.fail(ErrorCode::invalid_argument, error_message::storage::zero_uid);
    }

    // 协议层通常已经给出严格递增序列，直接借用它。仅为无序或重复输入分配副本。
    std::span<const std::uint32_t> uids = snapshot.uids;
    std::vector<std::uint32_t> normalized;
    if (std::ranges::adjacent_find(uids, std::greater_equal{}) != uids.end()) {
        normalized = snapshot.uids;
        std::ranges::sort(normalized);
        normalized.erase(std::unique(normalized.begin(), normalized.end()), normalized.end());
        uids = normalized;
    }

    auto transaction = context.begin(store_detail::TransactionMode::write);
    if (!transaction)
        return std::unexpected(transaction.error());

    auto current = store_detail::load_sync_state(context, account_id, folder);
    if (!current)
        return std::unexpected(current.error());

    const bool new_range =
        !current->uid_validity || *current->uid_validity != snapshot.uid_validity;
    const bool range_changed =
        current->uid_validity && *current->uid_validity != snapshot.uid_validity;

    auto first = uids.begin();
    if (new_range)
        first = snapshot.arrival_uids.empty() ? uids.end() - std::min(uids.size(), initial_limit)
                                              : uids.end();
    else
        first = std::upper_bound(uids.begin(), uids.end(), current->last_discovered_uid);

    std::uint32_t discovered = uids.empty() ? 0 : uids.back();
    if (!new_range)
        discovered = std::max(discovered, current->last_discovered_uid);

    if (range_changed) {
        auto retired = retire_previous_range(context, account_id, folder, snapshot.uid_validity);
        if (!retired)
            return std::unexpected(retired.error());
    }

    auto saved = save_discovery(context, account_id, folder, snapshot.uid_validity, discovered);
    if (!saved)
        return std::unexpected(saved.error());

    const auto before = context.total_changes();
    auto registered =
        register_pending(context, account_id, folder, snapshot.uid_validity, {first, uids.end()});
    if (!registered)
        return std::unexpected(registered.error());

    std::span<const std::uint32_t> older{uids.begin(), first};
    if (!snapshot.arrival_uids.empty()) {
        // 旧版按大 UID 首次同步，可能漏掉水位以下的近期邮件。按接收时间补齐，
        // 已缓存或等待重试的任务保持原状，不能再往前多补一页。
        const std::span<const std::uint32_t> ordered{snapshot.arrival_uids};
        const auto recent = ordered.last(std::min(initial_limit, ordered.size()));
        auto added = register_history(
            context, account_id, folder, snapshot.uid_validity, recent, recent.size());
        if (!added)
            return std::unexpected(added.error());
        older = ordered.first(ordered.size() - recent.size());
    }
    auto history =
        register_history(context, account_id, folder, snapshot.uid_validity, older, history_limit);
    if (!history)
        return std::unexpected(history.error());

    const auto inserted = context.total_changes() - before;
    if (auto committed = context.commit(*transaction); !committed)
        return std::unexpected(committed.error());
    return static_cast<std::size_t>(inserted);
}

}  // namespace mailai
