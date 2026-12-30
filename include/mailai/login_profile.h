#pragma once

#include "mailai/config.h"

namespace mailai {

Result<std::filesystem::path> resolve_login_profile_dir(const Environment& env);

Status ensure_login_profile_dir(const Environment& env);

// 空 slot 对应原有 login.conf，其他配置由账号 ID 定位。
bool valid_account_id(std::string_view id);
Result<std::vector<AccountId>> additional_profile_ids(const Environment& env);
Result<std::optional<Environment>> load_login_profile(
    const Environment& env, std::string_view slot = {});

Status save_login_profile(
    const Environment& env, const Environment& profile, std::string_view slot = {});

}  // namespace mailai
