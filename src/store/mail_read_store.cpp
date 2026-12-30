#include "mailai/mail_read_store.h"

#include <limits>
#include <string>
#include <string_view>
#include <utility>

#include "mailai/error_message.h"
#include "sqlite_rows.h"
#include "sqlite_search.h"
#include "sqlite_utils.h"

namespace mailai {
using store_detail::decode_attachment;
using store_detail::decode_mail;
using store_detail::decode_scalar;
using store_detail::SqlContext;

Result<std::vector<InboxItem>> MailReadStore::list(const InboxQuery& query) {
    const SqlContext context{database_, "storage.list", query.account_id};
    if (auto valid = validate_inbox_query(query); !valid)
        return context.fail(valid.error());
    auto transaction = context.begin(store_detail::TransactionMode::read);
    if (!transaction)
        return std::unexpected(transaction.error());

    if (query.account_id) {
        auto account = context.query_one(
            "SELECT 1 FROM accounts WHERE id=?1", {*query.account_id}, decode_scalar<std::int64_t>);
        if (!account)
            return std::unexpected(account.error());
        if (!*account)
            return context.fail(ErrorCode::unknown_account, error_message::common::unknown_account);
    }

    auto items = store_detail::search_inbox(context, query);
    if (!items)
        return std::unexpected(items.error());

    auto committed = context.commit(*transaction);
    if (!committed)
        return std::unexpected(committed.error());

    return items;
}

Result<Mail> MailReadStore::find(MailId id) {
    const SqlContext context{database_, "storage.find", {}, id};
    if (auto valid = validate_mail_id(id); !valid)
        return context.fail(valid.error());
    if (id > static_cast<MailId>(std::numeric_limits<std::int64_t>::max()))
        return context.fail(ErrorCode::mail_not_found, error_message::common::mail_not_found, id);

    auto transaction = context.begin(store_detail::TransactionMode::read);
    if (!transaction)
        return std::unexpected(transaction.error());

    constexpr const char* sql = R"sql(
        SELECT account_id, sender, subject, body, received_at_utc,
               folder, uid_validity, uid, parse_state, parse_error, historical,
               message_id, in_reply_to, references_header, length(raw)
        FROM messages
        WHERE id = ?1
    )sql";

    auto found = context.query_one(sql, {static_cast<std::int64_t>(id)}, decode_mail);
    if (!found)
        return std::unexpected(found.error());
    if (!*found)
        return context.fail(ErrorCode::mail_not_found, error_message::common::mail_not_found, id);

    Mail mail = std::move(**found);
    mail.id = id;

    constexpr const char* attachment_sql = R"sql(
        SELECT name, media_type, size_bytes
        FROM attachments
        WHERE mail_id = ?1
        ORDER BY ordinal ASC
    )sql";

    auto attachments =
        context.query_all(attachment_sql, {static_cast<std::int64_t>(id)}, decode_attachment);
    if (!attachments)
        return std::unexpected(attachments.error());
    mail.attachments = std::move(*attachments);

    auto committed = context.commit(*transaction);
    if (!committed)
        return std::unexpected(committed.error());

    return mail;
}

Result<AttachmentSnapshot> MailReadStore::read_attachments(MailId id, AttachmentRead mode) {
    const SqlContext context{database_, "storage.attachments", {}, id};
    if (auto valid = validate_mail_id(id); !valid)
        return context.fail(valid.error());
    if (!std::in_range<std::int64_t>(id))
        return context.fail(ErrorCode::mail_not_found, error_message::common::mail_not_found);
    const auto key = static_cast<std::int64_t>(id);
    auto transaction = context.begin(store_detail::TransactionMode::read);
    if (!transaction)
        return std::unexpected(transaction.error());

    auto state = context.query_one(
        "SELECT parse_state FROM messages WHERE id=?1", {key}, decode_scalar<std::string>);
    if (!state)
        return std::unexpected(state.error());
    if (!*state)
        return context.fail(ErrorCode::mail_not_found, error_message::common::mail_not_found);
    if (**state != "parsed")
        return context.fail(ErrorCode::parse_error, error_message::attachment::unavailable);

    // 不能把缺号后的记录前移，否则同名、同大小的附件可能被误选。
    AttachmentSnapshot snapshot;
    auto rows = context.scan(
        "SELECT ordinal,name,media_type,size_bytes FROM attachments WHERE mail_id=?1 ORDER BY "
        "ordinal",
        {key},
        [&](const store_detail::SqlRow& row) -> Status {
            std::uint64_t ordinal{};
            AttachmentInfo item;
            if (auto status = row.read(ordinal, item.name, item.media_type, item.size_bytes);
                !status)
                return status;
            if (ordinal != snapshot.items.size())
                return row.fail(error_message::attachment::mismatch);
            snapshot.items.push_back(std::move(item));
            return {};
        });
    if (!rows)
        return std::unexpected(rows.error());
    if (mode == AttachmentRead::with_raw) {
        auto raw = read_raw(id);
        if (!raw)
            return std::unexpected(raw.error());
        snapshot.raw = std::move(*raw);
    }
    if (auto committed = context.commit(*transaction); !committed)
        return std::unexpected(committed.error());
    return snapshot;
}

Result<std::string> MailReadStore::read_raw(MailId id) {
    const SqlContext context{database_, "storage.raw", {}, id};
    if (auto valid = validate_mail_id(id); !valid)
        return context.fail(valid.error());
    if (id > static_cast<MailId>(std::numeric_limits<std::int64_t>::max()))
        return context.fail(ErrorCode::mail_not_found, error_message::common::mail_not_found);
    auto found = context.query_one("SELECT raw FROM messages WHERE id = ?1",
        {static_cast<std::int64_t>(id)},
        decode_scalar<store_detail::Blob>);
    if (!found)
        return std::unexpected(found.error());
    if (!*found)
        return context.fail(ErrorCode::mail_not_found, error_message::common::mail_not_found);
    return std::move((**found).bytes);
}

Result<std::vector<MailId>> MailReadStore::failed_parses(const AccountSelection& account) {
    const SqlContext context{database_, "storage.reparse"};
    return context.query_all(
        "SELECT m.id FROM messages AS m JOIN sync_state AS s USING(account_id,folder,uid_validity) "
        "WHERE m.folder='INBOX' AND m.parse_state='failed' AND m.historical=0 "
        "AND (?1 IS NULL OR m.account_id=?1) ORDER BY m.id",
        {account ? store_detail::SqlValue{*account} : store_detail::SqlValue{nullptr}},
        store_detail::decode_scalar<MailId>);
}

}  // namespace mailai
