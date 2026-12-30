#include "cli_search.h"

#include <charconv>
#include <chrono>
#include <ctime>
#include <limits>
#include <set>

#include "mailai/error_message.h"

namespace mailai::cli {
namespace {

using Number = std::optional<std::int64_t>;

Number number(std::string_view text) {
    std::uint64_t n{};
    const auto* end = text.data() + text.size();
    auto [ptr, ec] = std::from_chars(text.data(), end, n);
    if (ec != std::errc{} || ptr != end || n > std::numeric_limits<std::int64_t>::max())
        return {};
    return n;
}

Number bytes(std::string_view input) {
    const auto split = input.find_first_not_of("0123456789");
    auto n = number(input.substr(0, split));
    if (split == input.npos)
        return n;
    const auto suffix = input.substr(split);
    for (const auto& [unit, factor] :
        {std::pair{"B", 1},
            {"KB", 1000},
            {"MB", 1000000},
            {"GB", 1000000000},
            {"KiB", 1024},
            {"MiB", 1048576},
            {"GiB", 1073741824}})
        if (suffix == unit && n && *n <= std::numeric_limits<std::int64_t>::max() / factor)
            return *n * factor;
    return {};
}

Number timestamp(std::string_view value, std::int64_t now) {
    using namespace std::chrono;
    if (value.size() == 10 && value[4] == '-' && value[7] == '-') {
        const auto y = number(value.substr(0, 4)), m = number(value.substr(5, 2)),
                   d = number(value.substr(8));
        if (!y || !m || !d || !*y)
            return {};
        const year_month_day date{year{int(*y)}, month{unsigned(*m)}, day{unsigned(*d)}};
        if (!date.ok())
            return {};
        return duration_cast<seconds>(sys_days{date}.time_since_epoch()).count();
    }
    if (value.ends_with('d') || value.ends_with('h')) {
        const auto n = number(value.substr(0, value.size() - 1));
        const int scale = value.ends_with('d') ? 86400 : 3600;
        if (!n || !*n || *n > std::numeric_limits<std::int64_t>::max() / scale)
            return {};
        return now - *n * scale;
    }
    return number(value);
}

}  // namespace

std::expected<InboxQuery, std::string_view> parse_search(
    std::span<const std::string> args, bool attachments) {
    const bool find = args.front() == "find";
    const auto invalid = std::unexpected(std::string_view{
        attachments ? error_message::cli::attachment_find_usage
        : find      ? error_message::cli::find_usage
                    : error_message::cli::inbox_usage
    });
    InboxQuery q;
    q.attachment_rows = attachments;
    if (find || attachments)
        q.order = InboxOrder::id;
    const auto now = std::time(nullptr);
    std::size_t i = attachments ? 2 : 1;
    if (find && i == args.size())
        return invalid;
    if (find && !args[i].starts_with("--")) {
        if (args[i].empty())
            return invalid;
        q.keyword = args[i++];
    }
    std::set<std::string_view> seen;
    while (i < args.size()) {
        std::string_view opt = args[i++];
        if (attachments) {
            if (opt == "--name")
                opt = "--attachment-name";
            if (opt == "--type")
                opt = "--attachment-type";
            if (opt == "--min-size")
                opt = "--min-attachment-size";
            if (opt == "--max-size")
                opt = "--max-attachment-size";
        }
        if (!seen.insert(opt).second)
            return invalid;
        if (opt == "--has-attachment" || opt == "--no-attachment") {
            if (q.has_attachment)
                return invalid;
            q.has_attachment = opt == "--has-attachment";
            continue;
        }
        if (i == args.size() || args[i].empty() || args[i].starts_with("--"))
            return invalid;
        const auto& value = args[i++];
        if (opt == "--account") {
            if (value != "all")
                q.account_id = value;
        } else if (opt == "--sort") {
            if (value != "time" && value != "id")
                return invalid;
            q.order = value == "time" ? InboxOrder::time : InboxOrder::id;
        } else if (opt == "--limit" || opt == "--offset") {
            auto n = number(value);
            if (!n)
                return invalid;
            if (opt == "--limit")
                q.limit = *n;
            else
                q.offset = *n;
        } else if (opt == "--from")
            q.sender = value;
        else if (opt == "--subject")
            q.subject = value;
        else if (opt == "--attachment-name")
            q.attachment.name = value;
        else if (opt == "--attachment-type")
            q.attachment.type = value;
        else if (opt == "--since" || opt == "--until") {
            auto t = timestamp(value, now);
            if (!t)
                return invalid;
            (opt == "--since" ? q.since : q.until) = *t;
        } else if (opt == "--min-size" || opt == "--max-size" || opt == "--min-attachment-size" ||
                   opt == "--max-attachment-size") {
            auto n = bytes(value);
            if (!n)
                return invalid;
            auto& range = opt.contains("attachment") ? q.attachment.size : q.size;
            (opt.starts_with("--min") ? range.min : range.max) = *n;
        } else
            return invalid;
    }
    if (!q.valid())
        return invalid;
    return q;
}

}  // namespace mailai::cli
