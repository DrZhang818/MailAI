#pragma once

#include <functional>
#include <string_view>
#include <vector>

#include "mailai/config.h"
#include "mailai/inbox.h"
#include "mailai/sync_types.h"

namespace mailai {

enum class DataSource { cache, demo };

using ListInbox = std::function<Result<std::vector<InboxItem>>(DataSource, const InboxQuery&)>;
using FindMail = std::function<Result<Mail>(DataSource, MailId)>;
using SyncInbox = std::function<Result<SyncSummary>(SyncOptions)>;
using LoginDefaults = std::function<Result<Environment>()>;
using Login = std::function<Status(const Environment&, std::string_view)>;
using Logout = std::function<Status()>;

// 入口统一装配，命令处理函数只借用所需的操作。构造时不访问文件或网络。
struct MailServices {
    ListInbox list;
    FindMail find;
    SyncInbox sync;
    LoginDefaults login_defaults{};
    Login login{};
    Logout logout{};
};

MailServices make_runtime_services(Environment env);

}  // namespace mailai
