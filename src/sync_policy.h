#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <string_view>

#include "mailai/model.h"

namespace mailai::sync_policy {

enum class Retry { next_sync, backoff, manual, local, never };

struct FailurePolicy {
    Retry retry{Retry::next_sync};
    RecoveryAction recovery{RecoveryAction::none};

    constexpr bool automatic() const {
        return retry == Retry::next_sync || retry == Retry::backoff;
    }
};

// 缓存已有的稳定错误名和新错误共用一份规则，未知的已停止任务不能被手动激活。
constexpr FailurePolicy classify(std::string_view name) {
    struct Rule {
        ErrorCode code;
        FailurePolicy policy;
    };
    constexpr std::array rules{
        Rule{ErrorCode::network_error, {Retry::backoff}},
        Rule{ErrorCode::message_too_large, {Retry::manual, RecoveryAction::retry_download}},
        Rule{ErrorCode::parse_error, {Retry::local, RecoveryAction::reparse}},
        Rule{ErrorCode::remote_gone, {Retry::never}}
    };
    for (const auto& rule : rules)
        if (error_code_name(rule.code) == name)
            return rule.policy;
    return {};
}

constexpr FailurePolicy classify(ErrorCode code) {
    return classify(error_code_name(code));
}

constexpr bool accepts_download(bool retryable, std::string_view last_error) {
    return retryable || classify(last_error).retry == Retry::manual;
}

constexpr std::int64_t retry_time(std::int64_t failed_at, std::uint64_t prior_failures) {
    // 按连续失败次数退避，首轮 60 秒，上限 1 小时。
    const auto delay =
        std::min<std::int64_t>(3600, 60 << std::min<std::uint64_t>(6, prior_failures));
    return std::min(failed_at, std::numeric_limits<std::int64_t>::max() - delay) + delay;
}

// MailSource 只用 auth_error 表示远端拒绝认证。配置错误同样会中止本轮，但不暂停账户。
constexpr bool pauses_account(ErrorCode code) {
    return code == ErrorCode::auth_error;
}

constexpr bool stops_round(ErrorCode code) {
    return pauses_account(code) || code == ErrorCode::config_error;
}

}  // namespace mailai::sync_policy
