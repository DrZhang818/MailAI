#pragma once

#include <cstdint>
#include <functional>

#include "mailai/sync.h"

namespace mailai::sync_detail {

// 只替换远端邮件源，业务流程、MIME 解析和持久化共用真实实现。
// auth_error 表示服务器拒绝认证，本地凭据不可用时使用 config_error。
struct MailSource {
    std::function<Result<MailboxSnapshot>(const RuntimeConfig&, const DiscoveryRequest&)>
        read_snapshot;
    std::function<Result<FetchedMail>(const RuntimeConfig&, const RemoteKey&)> fetch;
    // 省略时使用调用方给定的固定轮次时间。
    std::function<std::int64_t()> now{};
};

Result<SyncSummary> sync_inbox(AccountStore& accounts,
    SyncStore& sync,
    const RuntimeConfig& config,
    const MailSource& source,
    std::int64_t attempted_at,
    std::size_t history_limit = 0,
    bool retry = false);

}  // namespace mailai::sync_detail
