#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "mailai/model.h"

namespace mailai {

enum class InboxOrder { time, id };

struct InboxQuery {
    std::optional<AccountId> account_id;
    std::optional<std::string> keyword{};
    InboxOrder order{InboxOrder::time};
    std::optional<std::int64_t> limit{};
    std::int64_t offset{};

    bool valid() const {
        return (!limit || *limit > 0) && offset >= 0 &&
               (order == InboxOrder::time || order == InboxOrder::id);
    }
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
};

Status validate_inbox_query(const InboxQuery& query);
Status validate_mail_id(MailId id);

Result<std::vector<InboxItem>> list_inbox(
    const std::vector<Account>& accounts, const std::vector<Mail>& mails, const InboxQuery& query);

Result<Mail> find_mail(const std::vector<Mail>& mails, MailId id);

}  // namespace mailai
