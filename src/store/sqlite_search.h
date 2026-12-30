#pragma once

#include "mailai/inbox.h"
#include "sqlite_utils.h"

namespace mailai::store_detail {

Result<std::vector<InboxItem>> search_inbox(const SqlContext& context, const InboxQuery& query);

}  // namespace mailai::store_detail
