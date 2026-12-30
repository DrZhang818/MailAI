#pragma once

#include "mailai/accounts.h"
#include "mailai/credential_store.h"

namespace mailai::login_detail {

using VerifyLogin = std::function<Result<MailboxSnapshot>(const RuntimeConfig&)>;

bool explicit_mailbox(const Environment& env);
AccountId profile_id(const Environment& profile);
bool signed_out(const Environment& profile);
Result<std::vector<AccountId>> saved_ids(const Environment& env);
Result<Environment> saved_profile(const Environment& env, const AccountId& id);

Result<Environment> login_defaults(const Environment& env, const AccountSelection& id = {});
Result<std::filesystem::path> resolve_cache_directory(const Environment& env);
Result<RuntimeConfig> resolve_sync_settings(
    const Environment& env, const CredentialStore& credentials, const AccountSelection& id = {});
Status remember_login(const Environment& env,
    const Environment& input,
    std::string_view password,
    const CredentialStore& credentials,
    const VerifyLogin& verify,
    bool environment_login = false);
Status forget_login(
    const Environment& env, const CredentialStore& credentials, const AccountSelection& id = {});
Status set_paused(const Environment& env, const AccountId& id, bool paused);

}  // namespace mailai::login_detail
