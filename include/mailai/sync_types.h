#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "mailai/model.h"

namespace mailai {

struct RemoteKey {
    AccountId account_id;
    std::string folder;
    std::uint32_t uid_validity{};
    std::uint32_t uid{};

    bool operator==(const RemoteKey&) const = default;
};

struct MailboxSnapshot {
    std::uint32_t uid_validity{};
    std::vector<std::uint32_t> uids;
    std::optional<std::uint32_t> exists{};
    // 按实际接收时间从早到晚排列的候选，与用于推进增量水位的 UID 分开。
    std::vector<std::uint32_t> arrival_uids{};
};

struct FetchedMail {
    RemoteKey key;
    std::int64_t received_at_utc{};
    std::string raw;
};

struct SyncState {
    std::optional<std::uint32_t> uid_validity;
    std::uint32_t last_discovered_uid{};
    std::optional<std::int64_t> last_attempt_at;
    std::optional<std::int64_t> last_success_at;
};

struct DiscoveryRequest {
    SyncState previous;
    std::size_t initial_limit{20};
    std::size_t history_limit{};
    // 仅用于有限补收。已缓存或已登记的邮件不占用补收名额。
    std::size_t known_count{};
};

enum class SyncMode { normal, retry, reparse };

struct SyncOptions {
    std::size_t history_limit{};
    SyncMode mode{SyncMode::normal};

    constexpr bool valid() const {
        return mode == SyncMode::normal ||
               ((mode == SyncMode::retry || mode == SyncMode::reparse) && history_limit == 0);
    }
};

struct SyncFailure {
    RemoteKey key;
    Error error;
};

struct SyncSummary {
    std::size_t discovered{};
    std::size_t success{};
    std::size_t failed{};
    bool reindexed{};
    std::vector<SyncFailure> failures;
};

}  // namespace mailai
