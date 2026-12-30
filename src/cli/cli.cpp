#include "cli.h"

#include <charconv>
#include <cstdint>
#include <expected>
#include <limits>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "cli_accounts.h"
#include "cli_output.h"
#include "cli_search.h"
#include "mailai/error_message.h"
#include "mailai/login_profile.h"

namespace mailai::cli {
namespace {

enum class CommandKind { help, inbox, show, sync, login, logout, attachment_list, attachment_save };

struct Command {
    CommandKind kind{CommandKind::help};
    DataSource source{DataSource::cache};
    InboxQuery query;
    MailId id{};
    SyncOptions options;
    AccountSelection account{};
    bool advanced_login{};
    bool env_login{};
    std::size_t part{};
    std::filesystem::path directory;
};

using ParseResult = std::expected<Command, std::string_view>;

ParseResult parse_inbox(std::span<const std::string> args, Command command) {
    auto query = parse_search(args, args.front() == "attachment");
    if (!query)
        return std::unexpected(query.error());
    command.kind = CommandKind::inbox;
    command.query = std::move(*query);
    return command;
}

template <class Integer>
bool parse_positive(std::string_view value, Integer& number) {
    const auto* end = value.data() + value.size();
    const auto [ptr, ec] = std::from_chars(value.data(), end, number);
    return ec == std::errc{} && ptr == end && number != 0;
}

ParseResult parse_show(std::span<const std::string> args, Command command) {
    if (args.size() != 2)
        return std::unexpected(error_message::cli::show_usage);
    if (!parse_positive(args[1], command.id))
        return std::unexpected(error_message::cli::invalid_id);
    return command;
}

ParseResult parse_attachment(std::span<const std::string> args, Command command) {
    const auto invalid = std::unexpected(std::string_view{error_message::cli::attachment_usage});
    if (command.source != DataSource::cache || args.size() < 2)
        return invalid;
    if (args[1] == "find")
        return parse_inbox(args, command);
    const bool save = args[1] == "save";
    if ((!save && args[1] != "list") || args.size() % 2 != 0)
        return invalid;
    command.kind = save ? CommandKind::attachment_save : CommandKind::attachment_list;
    for (std::size_t i = 2; i < args.size(); i += 2) {
        const auto& value = args[i + 1];
        if (args[i] == "--mail" && command.id == 0) {
            if (!parse_positive(value, command.id))
                return invalid;
        } else if (save && args[i] == "--part" && command.part == 0) {
            if (!parse_positive(value, command.part))
                return invalid;
        } else if (save && args[i] == "--dir" && command.directory.empty() && !value.empty() &&
                   !value.starts_with("--")) {
            command.directory = value;
        } else {
            return invalid;
        }
    }
    if (command.id == 0 || (save && (command.part == 0 || command.directory.empty())))
        return invalid;
    return command;
}

ParseResult parse_sync(std::span<const std::string> args, Command command) {
    if (command.source == DataSource::demo)
        return std::unexpected(error_message::cli::demo_sync_forbidden);
    bool action = false, account = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--account" && !account && i + 1 < args.size()) {
            const auto& id = args[++i];
            if (id.empty() || id.starts_with("--"))
                return std::unexpected(error_message::cli::sync_usage);
            if (id != "all")
                command.account = id;
            account = true;
            continue;
        }
        if (action)
            return std::unexpected(error_message::cli::sync_usage);
        action = true;
        if (args[i] == "--retry")
            command.options.mode = SyncMode::retry;
        else if (args[i] == "--reparse")
            command.options.mode = SyncMode::reparse;
        else if (args[i] == "--all")
            command.options.history_limit = std::numeric_limits<std::size_t>::max();
        else if (args[i] == "--history" && i + 1 < args.size()) {
            if (!parse_positive(args[++i], command.options.history_limit))
                return std::unexpected(error_message::cli::invalid_history_count);
        } else
            return std::unexpected(error_message::cli::sync_usage);
    }
    return command;
}

ParseResult parse_login(std::span<const std::string> args, Command command) {
    const bool login = command.kind == CommandKind::login;
    const auto usage =
        login ? error_message::login_cli::login_usage : error_message::login_cli::logout_usage;
    for (std::size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--account" && !command.account && i + 1 < args.size()) {
            if (!valid_account_id(args[++i]))
                return std::unexpected(error_message::accounts::invalid_id);
            command.account = args[i];
        } else if (login && args[i] == "--advanced" && !command.advanced_login)
            command.advanced_login = true;
        else if (login && args[i] == "--env" && !command.env_login)
            command.env_login = true;
        else
            return std::unexpected(usage);
    }
    if (command.env_login && (!command.account || command.advanced_login))
        return std::unexpected(usage);
    return command;
}

ParseResult parse_command(std::span<const std::string> args) {
    Command command;
    if (args.empty())
        return command;
    if (args.front() == "--demo") {
        command.source = DataSource::demo;
        args = args.subspan(1);
        if (args.empty())
            return std::unexpected(error_message::cli::demo_command_required);
    }
    if (args.size() == 1 && args.front() == "--help")
        return command;

    if (args.front() == "inbox" || args.front() == "find")
        command.kind = CommandKind::inbox;
    else if (args.front() == "show")
        command.kind = CommandKind::show;
    else if (args.front() == "attachment")
        command.kind = CommandKind::attachment_list;
    else if (args.front() == "sync")
        command.kind = CommandKind::sync;
    else if (args.front() == "login")
        command.kind = CommandKind::login;
    else if (args.front() == "logout")
        command.kind = CommandKind::logout;
    else
        return std::unexpected(error_message::cli::unknown_command);

    if (command.source == DataSource::demo &&
        (command.kind == CommandKind::login || command.kind == CommandKind::logout))
        return std::unexpected(error_message::login_cli::demo_forbidden);

    if (args.size() == 2 && args[1] == "--help") {
        command.kind = CommandKind::help;
        return command;
    }

    switch (command.kind) {
        case CommandKind::inbox:
            return parse_inbox(args, command);
        case CommandKind::show:
            return parse_show(args, command);
        case CommandKind::sync:
            return parse_sync(args, command);
        case CommandKind::login:
        case CommandKind::logout:
            return parse_login(args, command);
        case CommandKind::attachment_list:
        case CommandKind::attachment_save:
            return parse_attachment(args, command);
        case CommandKind::help:
            return command;
    }
    return std::unexpected(error_message::cli::invalid_command);
}

int execute_inbox(const Command& command,
    const ListInbox& list,
    std::ostream& out,
    std::ostream& err,
    const TerminalOptions& terminal) {
    if (!list) {
        err << error_message::cli::service_unavailable << '\n';
        return 1;
    }
    auto result = list(command.source, command.query);
    if (!result) {
        print_error(err, result.error());
        return 1;
    }
    if (command.query.attachment_rows)
        print_attachment_hits(out, *result);
    else
        print_inbox(out, command.source, *result, terminal);
    return 0;
}

int execute_show(const Command& command,
    const FindMail& find,
    std::ostream& out,
    std::ostream& err,
    const TerminalOptions& terminal) {
    if (!find) {
        err << error_message::cli::service_unavailable << '\n';
        return 1;
    }
    auto result = find(command.source, command.id);
    if (!result) {
        print_error(err, result.error());
        return 1;
    }
    print_mail(out, command.source, *result, terminal);
    return 0;
}

template <class Operation, class Render, class... Args>
int execute_attachment(const Operation& operation,
    Render render,
    std::ostream& out,
    std::ostream& err,
    const Args&... args) {
    if (!operation) {
        err << error_message::cli::service_unavailable << '\n';
        return 1;
    }
    auto result = operation(args...);
    if (!result) {
        print_error(err, result.error());
        return 1;
    }
    render(out, *result);
    return 0;
}

int execute_sync(const Command& command,
    const SyncInbox& sync,
    const AccountOperations& accounts,
    std::ostream& out,
    std::ostream& err) {
    if (accounts.sync)
        return print_account_sync(accounts.sync(command.account, command.options), out, err);
    if (!sync || command.account) {
        err << error_message::cli::service_unavailable << '\n';
        return 1;
    }
    return print_account_sync(std::vector<AccountSync>{{"", sync(command.options)}}, out, err);
}

int account_login(const Command& command,
    const MailOperations& operations,
    std::ostream& out,
    std::ostream& err,
    const LoginInput& input) {
    const auto& id = *command.account;
    const auto& accounts = operations.accounts;
    if (command.env_login && accounts.login_env) {
        auto result = accounts.login_env(id);
        if (!result) {
            print_error(err, result.error());
            return 1;
        }
        out << "登录成功。\n";
        return 0;
    }
    if (!command.env_login && accounts.defaults && operations.login) {
        return execute_login([&] { return accounts.defaults(id); },
            [&](const Environment& config, std::string_view password) {
                auto named = config;
                named["MAILAI_ACCOUNT_ID"] = id;
                if (!named.contains("MAILAI_ACCOUNT_NAME"))
                    named["MAILAI_ACCOUNT_NAME"] = id;
                return operations.login(named, password);
            },
            out,
            err,
            input,
            command.advanced_login);
    }
    err << error_message::cli::service_unavailable << '\n';
    return 1;
}

}  // namespace

int run_cli(const std::vector<std::string>& args,
    const MailOperations& operations,
    std::ostream& out,
    std::ostream& err,
    const TerminalOptions& terminal,
    const LoginInput& login_input) {
    // 参数全部校验通过后才允许调用业务服务。
    if (!args.empty() && (args[0] == "account" || args[0] == "doctor" || args[0] == "status")) {
        if (args.size() == 2 && args[1] == "--help") {
            print_help(out);
            return 0;
        }
        return run_account_command(args, operations.accounts, out, err);
    }
    auto command = parse_command(args);
    if (!command) {
        err << command.error() << '\n';
        return 2;
    }

    switch (command->kind) {
        case CommandKind::help:
            print_help(out);
            return 0;
        case CommandKind::inbox:
            return execute_inbox(*command, operations.list, out, err, terminal);
        case CommandKind::show:
            return execute_show(*command, operations.find, out, err, terminal);
        case CommandKind::attachment_list:
            return execute_attachment(
                operations.list_attachments, print_attachment_list, out, err, command->id);
        case CommandKind::attachment_save:
            return execute_attachment(operations.save_attachment,
                print_saved_attachment,
                out,
                err,
                command->id,
                command->part,
                command->directory);
        case CommandKind::sync:
            return execute_sync(*command, operations.sync, operations.accounts, out, err);
        case CommandKind::login:
            if (command->account)
                return account_login(*command, operations, out, err, login_input);
            return execute_login(operations.login_defaults,
                operations.login,
                out,
                err,
                login_input,
                command->advanced_login);
        case CommandKind::logout:
            if (command->account) {
                if (!operations.accounts.logout)
                    return execute_logout({}, out, err);
                return execute_logout(
                    [&] { return operations.accounts.logout(*command->account); }, out, err);
            }
            return execute_logout(operations.logout, out, err);
    }
    return 2;
}

}  // namespace mailai::cli
