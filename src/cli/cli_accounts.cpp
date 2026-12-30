#include "cli_accounts.h"

#include <ostream>

#include "cli_output.h"
#include "mailai/error_message.h"
#include "mailai/login_profile.h"

namespace mailai::cli {
namespace {

int invalid(std::ostream& err) {
    err << error_message::accounts::usage << '\n';
    return 2;
}

int toggle(std::span<const std::string> args,
    const AccountOperations& operations,
    std::ostream& out,
    std::ostream& err) {
    if (args.size() != 3 || (args[1] != "pause" && args[1] != "resume") ||
        !valid_account_id(args[2]))
        return invalid(err);
    if (!operations.pause) {
        err << error_message::cli::service_unavailable << '\n';
        return 1;
    }
    const bool pause = args[1] == "pause";
    auto result = operations.pause(args[2], pause);
    if (!result) {
        print_error(err, result.error());
        return 1;
    }
    print_text(out, args[2]);
    out << (pause ? " 已暂停同步\n" : " 已恢复同步\n");
    return 0;
}

}  // namespace

int run_account_command(std::span<const std::string> args,
    const AccountOperations& accounts,
    std::ostream& out,
    std::ostream& err) {
    const bool doctor = args.front() == "doctor";
    const bool list = args.front() == "account";
    if (list && (args.size() < 2 || args[1] != "list"))
        return toggle(args, accounts, out, err);
    args = args.subspan(list ? 2 : 1);
    AccountSelection selected;
    if (!args.empty()) {
        if (args.size() != 2 || args[0] != "--account" || args[1].empty() ||
            args[1].starts_with("--"))
            return invalid(err);
        if (args[1] != "all")
            selected = args[1];
    }
    if (!accounts.inspect) {
        err << error_message::cli::service_unavailable << '\n';
        return 1;
    }
    auto rows = accounts.inspect(selected, doctor);
    if (!rows) {
        print_error(err, rows.error());
        return 1;
    }
    bool failed = false;
    for (const auto& [id, s] : *rows) {
        print_text(out, id);
        if (s.problem) {
            out << "  配置异常\n";
            auto error = *s.problem;
            error.account_id = id;
            print_error(err, error);
            failed = true;
            continue;
        }
        if (doctor && !s.paused)
            out << "  OK";
        if (!s.configured)
            out << "  仅缓存";
        else if (s.signed_out)
            out << "  已退出";
        else if (s.paused)
            out << "  已暂停";
        else if (!s.auth_paused)
            out << "  已配置";
        if (s.auth_paused)
            out << "  认证暂停";
        out << '\n';
        if (!list && !doctor)
            out << "  最近尝试 " << (s.last_attempt ? display_time(*s.last_attempt) : "无")
                << "  最近成功 " << (s.last_success ? display_time(*s.last_success) : "无")
                << "\n  邮件 " << s.messages << " 封  失败 " << s.failures << " 封  原文缓存 "
                << s.raw_bytes << " 字节\n";
    }
    out << "共 " << rows->size() << " 个账号\n";
    return failed ? 1 : 0;
}

int print_account_sync(
    const Result<std::vector<AccountSync>>& results, std::ostream& out, std::ostream& err) {
    if (!results) {
        print_error(err, results.error());
        return 1;
    }
    bool success = false, failure = false;
    for (const auto& [id, result, skipped] : *results) {
        if (!result) {
            failure = true;
            print_error(err, result.error());
            continue;
        }
        if (!id.empty()) {
            out << '[';
            print_text(out, id);
            out << "] ";
        }
        if (skipped) {
            out << "已跳过（暂停或退出）\n";
            continue;
        }
        print_sync_summary(out, err, *result);
        success |= result->success != 0 || result->failed == 0;
        failure |= result->failed != 0;
    }
    return failure ? (success ? 3 : 1) : 0;
}

}  // namespace mailai::cli
