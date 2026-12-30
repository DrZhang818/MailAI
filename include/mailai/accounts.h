#pragma once

#include <cstdint>
#include <map>
#include <optional>

#include "mailai/config.h"
#include "mailai/sync_types.h"

namespace mailai {

struct AccountStatus {
    std::optional<std::int64_t> last_attempt{}, last_success{};
    std::uint64_t messages{}, failures{}, raw_bytes{};
    bool auth_paused{};
    bool configured{}, paused{}, signed_out{};
    std::optional<Error> problem{};
};

using AccountStatuses = std::map<AccountId, AccountStatus>;

struct AccountSync {
    AccountId id;
    Result<SyncSummary> outcome;
    bool skipped{};
};

using AccountSelection = std::optional<AccountId>;

}  // namespace mailai
