#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string_view>
#include <vector>

#include "mailai/accounts.h"
#include "mailai/config.h"
#include "mailai/inbox.h"
#include "mailai/sync_types.h"

namespace mailai {

enum class DataSource { cache, demo };

using ListInbox = std::function<Result<std::vector<InboxItem>>(DataSource, const InboxQuery&)>;
using FindMail = std::function<Result<Mail>(DataSource, MailId)>;
using ListAttachments = std::function<Result<std::vector<AttachmentInfo>>(MailId)>;
// 与 CLI 一致，part 从 1 开始。
using SaveAttachment = std::function<Result<std::filesystem::path>(
    MailId, std::size_t part, const std::filesystem::path&)>;
using SyncInbox = std::function<Result<SyncSummary>(SyncOptions)>;
using LoginDefaults = std::function<Result<Environment>()>;
using Login = std::function<Status(const Environment&, std::string_view)>;
using Logout = std::function<Status()>;

struct AccountOperations {
    std::function<Result<Environment>(const AccountId&)> defaults;
    std::function<Status(const AccountId&)> login_env;
    std::function<Status(const AccountId&)> logout;
    std::function<Status(const AccountId&, bool)> pause;
    std::function<Result<std::vector<AccountSync>>(const AccountSelection&, SyncOptions)> sync;
    std::function<Result<AccountStatuses>(const AccountSelection&, bool diagnose)> inspect;
};

// 入口统一装配，命令处理函数只借用所需的操作。构造时不访问文件或网络。
struct MailOperations {
    ListInbox list;
    FindMail find;
    SyncInbox sync;
    LoginDefaults login_defaults{};
    Login login{};
    Logout logout{};
    ListAttachments list_attachments{};
    SaveAttachment save_attachment{};
    AccountOperations accounts{};
};

// 列表和保存共用同一个无名附件的命名规则。
std::string attachment_filename(const AttachmentInfo& info, std::size_t part);

MailOperations make_runtime_operations(Environment env);

}  // namespace mailai
