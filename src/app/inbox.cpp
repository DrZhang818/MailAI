#include "mailai/inbox.h"

#include <algorithm>

#include "mailai/error_message.h"

namespace mailai {

namespace {

bool contains_keyword(std::string_view text, std::string_view keyword) {
    const auto fold = [](unsigned char ch) { return ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch; };
    return std::ranges::search(text, keyword, [&](unsigned char a, unsigned char b) {
        return fold(a) == fold(b);
    }).begin() != text.end();
}

std::string lowercase(std::string value) {
    for (auto& c : value)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return value;
}

bool matches(const AttachmentInfo& info, const AttachmentFilter& filter) {
    if (!filter.size.contains(info.size_bytes) ||
        (filter.name && !contains_keyword(info.name, *filter.name)))
        return false;
    if (!filter.type)
        return true;
    const auto type = lowercase(*filter.type);
    const auto mime = lowercase(info.media_type);
    if (type.ends_with("/*"))
        return mime.starts_with(type.substr(0, type.size() - 1));
    if (type.contains('/'))
        return mime == type;
    return mime.ends_with("/" + type) || lowercase(info.name).ends_with("." + type);
}

bool matches(const Mail& mail, const InboxQuery& query) {
    if (query.account_id && mail.account_id != query.account_id) {
        return false;
    }

    if ((query.sender && !contains_keyword(mail.sender, *query.sender)) ||
        (query.subject && !contains_keyword(mail.subject, *query.subject)) ||
        (query.since && mail.received_at_utc < *query.since) ||
        (query.until && mail.received_at_utc >= *query.until) ||
        (query.has_attachment && *query.has_attachment != !mail.attachments.empty()) ||
        !query.size.contains(mail.raw_size_bytes))
        return false;

    return !query.keyword || query.keyword->empty() ||
           contains_keyword(mail.subject, *query.keyword) ||
           contains_keyword(mail.sender, *query.keyword) ||
           contains_keyword(mail.body, *query.keyword);
}

}  // namespace

Status validate_inbox_query(const InboxQuery& query) {
    if (!query.valid())
        return std::unexpected(Error{
            ErrorCode::invalid_argument,
            error_message::common::invalid_query,
            query.account_id,
            std::nullopt
        });
    return {};
}

Status validate_mail_id(MailId id) {
    if (id == 0) {
        return std::unexpected(Error{
            ErrorCode::invalid_argument, error_message::common::invalid_mail_id, std::nullopt, id
        });
    }
    return {};
}

Result<std::vector<InboxItem>> list_inbox(
    const std::vector<Account>& accounts, const std::vector<Mail>& mails, const InboxQuery& query) {
    if (auto valid = validate_inbox_query(query); !valid)
        return std::unexpected(valid.error());
    if (query.account_id) {
        const auto account = std::ranges::find(accounts, *query.account_id, &Account::id);
        if (account == accounts.end()) {
            return std::unexpected(Error{
                ErrorCode::unknown_account,
                error_message::common::unknown_account,
                query.account_id,
                std::nullopt
            });
        }
    }

    std::vector<InboxItem> items;

    for (const auto& mail : mails) {
        if (!matches(mail, query)) {
            continue;
        }
        const auto account = std::ranges::find(accounts, mail.account_id, &Account::id);
        if (account == accounts.end()) {
            return std::unexpected(Error{
                ErrorCode::unknown_account,
                error_message::common::mail_account_missing,
                mail.account_id,
                mail.id
            });
        }
        InboxItem item{
            mail.id,
            mail.account_id,
            account->display_name,
            mail.sender,
            mail.subject,
            mail.received_at_utc,
            mail.parse_state,
            mail.historical
        };
        if (!query.attachment_rows && !query.attachment.active()) {
            items.push_back(std::move(item));
            continue;
        }
        for (std::size_t i = 0; i < mail.attachments.size(); ++i) {
            if (!matches(mail.attachments[i], query.attachment))
                continue;
            if (!query.attachment_rows) {
                items.push_back(std::move(item));
                break;
            }
            item.attachment = AttachmentHit{i, mail.attachments[i]};
            items.push_back(item);
        }
    }

    std::ranges::stable_sort(items, [&](const InboxItem& a, const InboxItem& b) {
        if (query.order == InboxOrder::time && a.received_at_utc != b.received_at_utc) {
            return a.received_at_utc > b.received_at_utc;
        }
        return a.id < b.id;
    });

    const auto skip = std::min(items.size(), static_cast<std::size_t>(query.offset));
    items.erase(items.begin(), items.begin() + skip);
    if (query.limit && static_cast<std::size_t>(*query.limit) < items.size())
        items.resize(static_cast<std::size_t>(*query.limit));
    return items;
}

Result<Mail> find_mail(const std::vector<Mail>& mails, MailId id) {
    if (auto valid = validate_mail_id(id); !valid)
        return std::unexpected(valid.error());

    const auto mail = std::ranges::find(mails, id, &Mail::id);

    if (mail == mails.end()) {
        return std::unexpected(Error{
            ErrorCode::mail_not_found, error_message::common::mail_not_found, std::nullopt, id
        });
    }

    return *mail;
}

}  // namespace mailai
