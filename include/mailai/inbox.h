#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "mailai/model.h"

namespace mailai {

enum class InboxOrder { time, id };

struct SizeRange {
    std::optional<std::int64_t> min{}, max{};

    bool valid() const {
        return (!min || *min >= 0) && (!max || *max >= 0) && (!min || !max || *min <= *max);
    }

    bool contains(std::uint64_t bytes) const {
        return (!min || bytes >= static_cast<std::uint64_t>(*min)) &&
               (!max || bytes <= static_cast<std::uint64_t>(*max));
    }
};

struct AttachmentFilter {
    std::optional<std::string> name{}, type{};
    SizeRange size{};

    bool active() const {
        return name || type || size.min || size.max;
    }
};

struct InboxQuery {
    std::optional<AccountId> account_id;
    std::optional<std::string> keyword{};
    InboxOrder order{InboxOrder::time};
    std::optional<std::int64_t> limit{};
    std::int64_t offset{};
    std::optional<std::string> sender{}, subject{};
    std::optional<std::int64_t> since{}, until{};
    SizeRange size{};
    std::optional<bool> has_attachment{};
    AttachmentFilter attachment{};
    bool attachment_rows{};

    bool valid() const {
        return size.valid() && attachment.size.valid() && (!since || !until || *since < *until) &&
               (has_attachment.value_or(true) || (!attachment.active() && !attachment_rows)) &&
               (!limit || *limit > 0) && offset >= 0 &&
               (order == InboxOrder::time || order == InboxOrder::id);
    }
};

struct AttachmentHit {
    std::uint64_t ordinal{};
    AttachmentInfo info;
};

struct InboxItem {
    MailId id{};
    AccountId account_id;
    std::string account_name;
    std::string sender;
    std::string subject;
    std::int64_t received_at_utc{};
    ParseState parse_state{ParseState::parsed};
    bool historical{false};
    std::optional<AttachmentHit> attachment{};
};

Status validate_inbox_query(const InboxQuery& query);
Status validate_mail_id(MailId id);

Result<std::vector<InboxItem>> list_inbox(
    const std::vector<Account>& accounts, const std::vector<Mail>& mails, const InboxQuery& query);

Result<Mail> find_mail(const std::vector<Mail>& mails, MailId id);

}  // namespace mailai
