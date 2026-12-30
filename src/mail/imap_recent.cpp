#include "imap_recent.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <span>

#include "mailai/error_message.h"

namespace mailai::imap_detail {
namespace {

std::string since_command(std::chrono::sys_days day) {
    constexpr std::array<std::string_view, 12> months{
        "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    const std::chrono::year_month_day date{day};
    return "UID SEARCH SINCE " + std::to_string(unsigned(date.day())) + "-" +
           std::string(months[unsigned(date.month()) - 1]) + "-" + std::to_string(int(date.year()));
}

std::string date_command(std::span<const std::uint32_t> uids) {
    std::string cmd = "UID FETCH ";
    for (auto uid : uids) {
        cmd += std::to_string(uid);
        cmd += ',';
    }
    cmd.pop_back();
    return cmd + " (UID INTERNALDATE)";
}

}  // namespace

Result<std::vector<std::uint32_t>> recent_by_arrival(const DiscoveryRequest& request,
    const AccountId& account,
    const MailboxSnapshot& latest,
    const Search& search,
    const FetchDates& dates) {
    auto invalid = [&] {
        return std::unexpected(Error{
            ErrorCode::protocol_error,
            error_message::imap::inconsistent_search,
            account,
            {},
            error_message::imap::snapshot_stage
        });
    };
    const std::size_t count = *latest.exists;
    const auto limit = std::min(count, request.initial_limit + request.history_limit);
    const auto known = request.history_limit && request.previous.uid_validity == latest.uid_validity
                           ? std::min(count - limit, request.known_count)
                           : 0U;
    const auto target = limit + known;
    // 从近期向前扩展。只查询候选的 UID 和接收时间，正文仍由下载队列按需获取。
    const auto today = std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now());
    std::vector<std::uint32_t> candidates;
    for (const int days : {7, 30, 180, 730, 3650, 36500}) {
        auto page = search(since_command(today - std::chrono::days{days}));
        if (!page)
            return std::unexpected(page.error());
        candidates = std::move(page->uids);
        // 新到的邮件交给下一轮增量同步，避免跨越已经确认的最高 UID。
        candidates.erase(
            std::ranges::upper_bound(candidates, latest.uids.back()), candidates.end());
        if (candidates.size() >= target)
            break;
    }
    if (candidates.empty())
        return invalid();

    std::vector<Arrival> arrivals;
    std::span<const std::uint32_t> remaining{candidates};
    while (!remaining.empty()) {
        const auto batch = remaining.first(std::min<std::size_t>(remaining.size(), 100));
        auto rows = dates(date_command(batch), latest.uid_validity);
        if (!rows)
            return std::unexpected(rows.error());
        std::ranges::sort(*rows, {}, &Arrival::second);
        if (!std::ranges::equal(*rows, batch, {}, &Arrival::second))
            return invalid();
        arrivals.insert(arrivals.end(), rows->begin(), rows->end());
        remaining = remaining.subspan(batch.size());
    }
    std::ranges::sort(arrivals);
    std::vector<std::uint32_t> ordered;
    for (const auto& [time, uid] : arrivals) ordered.push_back(uid);
    return ordered;
}

}  // namespace mailai::imap_detail
