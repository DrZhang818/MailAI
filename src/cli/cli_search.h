#pragma once

#include <span>

#include "mailai/inbox.h"

namespace mailai::cli {

std::expected<InboxQuery, std::string_view> parse_search(
    std::span<const std::string> args, bool attachments);

}  // namespace mailai::cli
