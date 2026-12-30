#pragma once

#include "imap_protocol.h"

namespace mailai::imap_detail {

// 先按日期筛选，再精确比较每封邮件的接收时间。
Result<std::vector<std::uint32_t>> recent_by_arrival(const DiscoveryRequest& request,
    const AccountId& account,
    const MailboxSnapshot& latest,
    const Search& search,
    const FetchDates& dates);

}  // namespace mailai::imap_detail
