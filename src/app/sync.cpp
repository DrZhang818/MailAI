#include "mailai/sync.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "mailai/account_store.h"
#include "mailai/error_message.h"
#include "mailai/imap.h"
#include "mailai/mail_read_store.h"
#include "mailai/mime.h"
#include "mailai/sync_store.h"
#include "sync_policy.h"
#include "sync_source.h"

namespace mailai {
namespace {

namespace errors = error_message::sync;

constexpr std::string_view inbox_folder = "INBOX";

std::int64_t unix_seconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch())
        .count();
}

void add_failure(SyncSummary& summary, const RemoteKey& key, Error error) {
    error.account_id = key.account_id;
    error.recovery = sync_policy::classify(error.code).recovery;
    summary.failures.push_back({key, std::move(error)});
    ++summary.failed;
}

Status record_failure(SyncStore& sync,
    const RemoteKey& key,
    Error error,
    SyncSummary& summary,
    std::int64_t attempted_at) {
    auto recorded = sync.fail(key, error, attempted_at);
    if (!recorded)
        return recorded;
    add_failure(summary, key, std::move(error));
    return {};
}

Status parse_and_save(SyncStore& sync, const FetchedMail& mail, SyncSummary& summary) {
    auto parsed = parse_message(mail.raw);
    auto saved = sync.complete(mail, parsed);
    if (!saved)
        return std::unexpected(saved.error());

    if (parsed) {
        ++summary.success;
    } else {
        // complete 已经在同一事务中保存原文、解析错误和待办状态。
        parsed.error().mail_id = *saved;
        add_failure(summary, mail.key, std::move(parsed.error()));
    }
    return {};
}

Status process_mail(SyncStore& sync,
    const RuntimeConfig& config,
    const sync_detail::MailSource& source,
    const RemoteKey& key,
    SyncSummary& summary,
    std::int64_t attempted_at) {
    auto downloaded = source.fetch(config, key);
    const auto failed_at = [&] { return source.now ? source.now() : attempted_at; };
    if (!downloaded) {
        // 认证和配置属于整个账号，不能对队列中每一封邮件重复尝试。
        if (sync_policy::stops_round(downloaded.error().code))
            return std::unexpected(downloaded.error());
        return record_failure(sync, key, std::move(downloaded.error()), summary, failed_at());
    }

    if (downloaded->key != key) {
        return record_failure(sync,
            key,
            {ErrorCode::protocol_error,
                errors::unexpected_remote_key,
                key.account_id,
                std::nullopt,
                errors::fetch_stage},
            summary,
            failed_at());
    }

    auto saved = parse_and_save(sync, *downloaded, summary);
    if (!saved)
        return record_failure(sync, key, std::move(saved.error()), summary, failed_at());
    return {};
}

// 日期候选按接收时间升序排列。优先下载最近的邮件，其余待办沿用原顺序。
void prioritize_recent(std::vector<RemoteKey>& jobs, const std::vector<std::uint32_t>& arrivals) {
    if (arrivals.empty() || jobs.size() < 2)
        return;
    std::unordered_map<std::uint32_t, std::size_t> ranks;
    for (std::size_t i = 0; i < arrivals.size(); ++i) ranks.emplace(arrivals[i], i + 1);
    std::ranges::stable_sort(jobs, std::greater{}, [&](const RemoteKey& job) {
        const auto it = ranks.find(job.uid);
        return it == ranks.end() ? std::size_t{0} : it->second;
    });
}

Result<SyncSummary> run_sync_round(SyncStore& sync,
    const RuntimeConfig& config,
    const sync_detail::MailSource& source,
    std::size_t history_limit,
    std::int64_t attempted_at,
    bool retry) {
    const auto& account_id = config.account.id;
    auto previous = sync.state(account_id, inbox_folder);
    if (!previous)
        return std::unexpected(previous.error());

    DiscoveryRequest request{.previous = *previous, .history_limit = history_limit};
    if (previous->uid_validity && history_limit > 0 && history_limit < UINT32_MAX) {
        auto known = sync.known_count(account_id, inbox_folder, *previous->uid_validity);
        if (!known)
            return std::unexpected(known.error());
        request.known_count = *known;
    }
    auto snapshot = source.read_snapshot(config, request);
    if (!snapshot)
        return std::unexpected(snapshot.error());

    SyncSummary summary;
    summary.reindexed = previous->uid_validity && *previous->uid_validity != snapshot->uid_validity;
    auto scheduled =
        sync.schedule(account_id, inbox_folder, *snapshot, request.initial_limit, history_limit);
    if (!scheduled)
        return std::unexpected(scheduled.error());

    auto jobs = sync.due_downloads(
        account_id, inbox_folder, source.now ? source.now() : attempted_at, retry);
    if (!jobs)
        return std::unexpected(jobs.error());

    prioritize_recent(*jobs, snapshot->arrival_uids);
    summary.discovered = *scheduled;

    // 此时发现进度和待办已经提交，网络请求期间不持有写事务。
    for (const auto& key : *jobs) {
        auto processed = process_mail(sync, config, source, key, summary, attempted_at);
        if (!processed)
            return std::unexpected(processed.error());
    }
    return summary;
}

}  // namespace

namespace sync_detail {

Result<SyncSummary> sync_inbox(AccountStore& accounts,
    SyncStore& sync,
    const RuntimeConfig& config,
    const MailSource& source,
    std::int64_t attempted_at,
    std::size_t history_limit,
    bool retry) {
    if (!source.read_snapshot || !source.fetch) {
        return std::unexpected(Error{
            ErrorCode::invalid_argument,
            errors::invalid_mail_source,
            config.account.id,
            std::nullopt,
            errors::source_stage
        });
    }

    auto account = accounts.ensure_account(config.account, config.imap);
    if (!account)
        return std::unexpected(account.error());

    auto paused = sync.auth_paused(config.account.id, inbox_folder);
    if (!paused)
        return std::unexpected(paused.error());
    if (*paused && !retry)
        return std::unexpected(Error{
            ErrorCode::auth_error,
            errors::auth_required,
            config.account.id,
            std::nullopt,
            errors::source_stage,
            RecoveryAction::resume_sync
        });
    auto outcome = run_sync_round(sync, config, source, history_limit, attempted_at, retry);
    auto recorded = sync.record_outcome(config.account.id, inbox_folder, outcome, attempted_at);
    if (!recorded)
        return std::unexpected(recorded.error());
    if (!outcome && sync_policy::pauses_account(outcome.error().code))
        outcome.error().recovery = RecoveryAction::resume_sync;
    return outcome;
}

}  // namespace sync_detail

Result<SyncSummary> sync_inbox(AccountStore& accounts,
    SyncStore& sync,
    const RuntimeConfig& config,
    std::size_t history_limit,
    bool retry) {
    const auto attempted_at = unix_seconds();
    ImapSession session{config};
    const sync_detail::MailSource source{
        [&session](const RuntimeConfig&, const DiscoveryRequest& request) {
            return session.read_mailbox_snapshot(request);
        },
        [&session](const RuntimeConfig&, const RemoteKey& key) { return session.fetch_mail(key); },
        unix_seconds
    };
    return sync_detail::sync_inbox(
        accounts, sync, config, source, attempted_at, history_limit, retry);
}

Result<SyncSummary> reparse_inbox(
    MailReadStore& mails, SyncStore& sync, const std::optional<AccountId>& account) {
    if (account) {
        auto state = sync.state(*account, inbox_folder);
        if (!state)
            return std::unexpected(state.error());
    }
    auto ids = mails.failed_parses(account);
    if (!ids)
        return std::unexpected(ids.error());
    SyncSummary summary;
    for (const auto id : *ids) {
        auto mail = mails.find(id);
        if (!mail)
            return std::unexpected(mail.error());
        auto raw = mails.read_raw(id);
        if (!raw)
            return std::unexpected(raw.error());
        FetchedMail cached{
            {mail->account_id, mail->folder, mail->uid_validity, mail->uid},
            mail->received_at_utc,
            std::move(*raw)
        };
        if (auto saved = parse_and_save(sync, cached, summary); !saved)
            return std::unexpected(saved.error());
    }
    return summary;
}

}  // namespace mailai
