#pragma once

#include <string>
#include <vector>

#include "mailai/accounts.h"
#include "mailai/inbox.h"

namespace mailai {

class SqliteDatabase;

class MailReadStore {
public:
    explicit MailReadStore(SqliteDatabase& database) noexcept : database_(database) {}

    Result<std::vector<InboxItem>> list(const InboxQuery& query);

    Result<Mail> find(MailId id);

    Result<AttachmentSnapshot> read_attachments(MailId id, AttachmentRead mode);

    Result<std::string> read_raw(MailId id);

    Result<std::vector<MailId>> failed_parses(const AccountSelection& account = {});

private:
    SqliteDatabase& database_;
};

}  // namespace mailai
