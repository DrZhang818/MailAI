#pragma once

#include "mailai/accounts.h"

namespace mailai {

class SqliteDatabase;

class AccountStore {
public:
    explicit AccountStore(SqliteDatabase& database) noexcept : database_(database) {}

    Status ensure_account(const Account& account, const ImapSettings& imap);

    Status check_account_identity(const Account& account, const ImapSettings& imap);

    Result<AccountStatuses> account_statuses();

private:
    SqliteDatabase& database_;
};

}  // namespace mailai
