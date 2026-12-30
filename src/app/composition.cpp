#include <optional>
#include <utility>

#include "account_operations.h"
#include "attachments.h"
#include "cache_catalog.h"
#include "demo_catalog.h"
#include "login_service.h"
#include "mail_catalog.h"
#include "mailai/credential_store.h"
#include "mailai/error_message.h"
#include "mailai/imap.h"
#include "mailai/operations.h"
#include "store/attachment_file.h"

namespace mailai {
namespace {

template <class T>
Result<T> invalid_data_source(
    std::optional<AccountId> account_id = {}, std::optional<MailId> mail_id = {}) {
    return std::unexpected(Error{
        ErrorCode::invalid_argument,
        error_message::common::invalid_source,
        std::move(account_id),
        mail_id,
        {}
    });
}

}  // namespace

MailOperations make_runtime_operations(Environment env) {
    const auto credentials = make_keychain_store();
    const auto demo = catalog_detail::make_demo_catalog();
    const auto cache = catalog_detail::make_cache_catalog(env);
    const auto read_attachments = [env](MailId id,
                                      AttachmentRead mode) -> Result<AttachmentSnapshot> {
        return catalog_detail::read_cached_attachment(env, id, mode);
    };

    return {
        .list = [demo, cache](
                    DataSource source, const InboxQuery& query) -> Result<std::vector<InboxItem>> {
            if (auto valid = validate_inbox_query(query); !valid)
                return std::unexpected(valid.error());
            const auto* catalog = catalog_detail::select_mail_catalog(source, demo, cache);
            if (!catalog)
                return invalid_data_source<std::vector<InboxItem>>(query.account_id);
            return catalog->list(query);
        },
        .find = [demo, cache](DataSource source, MailId id) -> Result<Mail> {
            if (auto valid = validate_mail_id(id); !valid)
                return std::unexpected(valid.error());
            const auto* catalog = catalog_detail::select_mail_catalog(source, demo, cache);
            if (!catalog)
                return invalid_data_source<Mail>({}, id);
            return catalog->find(id);
        },
        .sync =
            [env, credentials](SyncOptions options) {
                return account_detail::sync_one(env, credentials, options);
            },
        .login_defaults = [env] { return login_detail::login_defaults(env); },
        .login =
            [env, credentials](const Environment& input, std::string_view password) {
                return login_detail::remember_login(
                    env, input, password, credentials, read_mailbox_snapshot);
            },
        .logout = [env, credentials] { return login_detail::forget_login(env, credentials); },
        .list_attachments = [read_attachments](MailId id) -> Result<std::vector<AttachmentInfo>> {
            auto snapshot = read_attachments(id, AttachmentRead::metadata);
            if (!snapshot)
                return std::unexpected(snapshot.error());
            return std::move(snapshot->items);
        },
        .save_attachment =
            attachment_detail::make_save_attachment(read_attachments, write_attachment_file),
        .accounts = account_detail::make_account_operations(env, credentials, read_mailbox_snapshot)
    };
}

}  // namespace mailai
