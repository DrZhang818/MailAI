#pragma once

#include <iosfwd>
#include <span>

#include "mailai/operations.h"

namespace mailai::cli {

int run_account_command(std::span<const std::string> args,
    const AccountOperations& accounts,
    std::ostream& out,
    std::ostream& err);
int print_account_sync(
    const Result<std::vector<AccountSync>>& results, std::ostream& out, std::ostream& err);

}  // namespace mailai::cli
