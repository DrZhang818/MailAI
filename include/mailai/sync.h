#pragma once

#include <cstddef>

#include "mailai/config.h"
#include "mailai/sync_types.h"

namespace mailai {

class AccountStore;
class MailReadStore;
class SyncStore;

// 调用方负责持有数据目录写锁。两个 Store 借用同一可写数据库。
// 单封失败随本轮统计返回；无法继续同步时返回错误。
// history_limit 表示正常同步之外最多补收的历史邮件数量，默认为 0。
Result<SyncSummary> sync_inbox(AccountStore& accounts,
    SyncStore& sync,
    const RuntimeConfig& config,
    std::size_t history_limit = 0,
    bool retry = false);

// 只处理当前 INBOX 已保存的解析失败原文，不更新在线同步时间。
Result<SyncSummary> reparse_inbox(
    MailReadStore& mails, SyncStore& sync, const std::optional<AccountId>& account = {});

}  // namespace mailai
