#pragma once

#include "login_service.h"
#include "mailai/operations.h"

namespace mailai::account_detail {

Result<SyncSummary> sync_one(const Environment& env,
    const CredentialStore& credentials,
    SyncOptions options,
    const AccountSelection& account = {});
AccountOperations make_account_operations(const Environment& env,
    const CredentialStore& credentials,
    const login_detail::VerifyLogin& verify);

}  // namespace mailai::account_detail
