#include "mailai/account_store.h"

#include <string_view>

#include "mailai/error_message.h"
#include "sqlite_utils.h"

namespace mailai {
using store_detail::decode_scalar;
using store_detail::SqlContext;

Status AccountStore::ensure_account(const Account& account, const ImapSettings& imap) {
    const SqlContext context{database_, "storage.account", account.id};
    if (account.id.empty() || account.address.empty() || imap.host.empty() ||
        imap.username.empty() || imap.credential_env.empty() || imap.port == 0) {
        return context.fail(
            ErrorCode::invalid_argument, error_message::storage::required_account_settings);
    }
    if (tls_mode_name(imap.tls_mode).empty()) {
        return context.fail(ErrorCode::invalid_argument, error_message::storage::invalid_tls_mode);
    }
    if (!valid_credential_reference(imap.credential_env)) {
        return context.fail(
            ErrorCode::config_error, error_message::config::invalid_credential_reference);
    }

    constexpr const char* sql = R"sql(
        INSERT INTO accounts (
            id, display_name, address, imap_host, imap_port,
            imap_username, credential_env, tls_mode
        ) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8)
        ON CONFLICT(id) DO UPDATE SET
            display_name = excluded.display_name,
            address = excluded.address,
            credential_env = excluded.credential_env,
            tls_mode = excluded.tls_mode
        WHERE accounts.imap_host = excluded.imap_host
          AND accounts.imap_port = excluded.imap_port
          AND accounts.imap_username = excluded.imap_username;
    )sql";

    const std::string_view tls = tls_mode_name(imap.tls_mode);
    auto saved = context.execute(sql,
        {account.id,
            account.display_name,
            account.address,
            imap.host,
            imap.port,
            imap.username,
            imap.credential_env,
            tls});
    if (!saved)
        return saved;

    if (context.changes() == 0)
        return context.fail(
            ErrorCode::config_error, error_message::storage::account_identity_mismatch);

    return {};
}

Status AccountStore::check_account_identity(const Account& account, const ImapSettings& imap) {
    const SqlContext context{database_, "storage.account", account.id};
    auto found = context.query_one(
        "SELECT imap_host = ?2 AND imap_port = ?3 AND imap_username = ?4 FROM accounts WHERE id = "
        "?1",
        {account.id, imap.host, imap.port, imap.username},
        decode_scalar<bool>);
    if (!found)
        return std::unexpected(found.error());
    if (*found && !**found)
        return context.fail(
            ErrorCode::config_error, error_message::storage::account_identity_mismatch);
    return {};
}

}  // namespace mailai
