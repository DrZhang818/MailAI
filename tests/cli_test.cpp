#include "cli/cli.h"

#include <algorithm>
#include <exception>
#include <expected>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mailai/operations.h"
#include "test_support.h"

namespace {

using namespace mailai;

const std::vector<Account> accounts{
    {"school", "学校邮箱", "student@school.example"}, {"qq", "QQ邮箱", "student@qq.example"}
};

const std::vector<Mail> mails{
    {44, "school", "library@school.example", "图书馆通知", "请按时归还图书", 100},
    {43, "qq", "recruiter@example.com", "实习通知", "请确认面试时间", 200},
    {42, "school", "course@school.example", "课程通知", "请查看课程安排", 200}
};

struct CliResult {
    int code;
    std::string out;
    std::string err;
};

CliResult invoke_with(const std::vector<std::string>& args,
    const MailOperations& operations,
    cli::TerminalOptions terminal = {},
    const cli::LoginInput& input = {}) {
    std::ostringstream out;
    std::ostringstream err;
    const int code = cli::run_cli(args, operations, out, err, terminal, input);
    return {code, out.str(), err.str()};
}

CliResult invoke(
    const std::vector<std::string>& args, const std::vector<Mail>& input_mails = mails) {
    const MailOperations operations{
        [&](DataSource source, const InboxQuery& query) {
            expect(source == DataSource::demo, "sample query must use demo mode");
            return list_inbox(accounts, input_mails, query);
        },
        [&](DataSource source, MailId id) {
            expect(source == DataSource::demo, "sample detail must use demo mode");
            return find_mail(input_mails, id);
        },
        [](SyncOptions) -> Result<SyncSummary> {
            throw std::runtime_error("unexpected synchronization");
        }
    };
    auto explicit_demo = args;
    if (!args.empty())
        explicit_demo.insert(explicit_demo.begin(), "--demo");
    return invoke_with(explicit_demo, operations);
}

bool contains(const std::string& text, std::string_view fragment) {
    return text.find(fragment) != std::string::npos;
}

void expect_success(const CliResult& result) {
    expect(result.code == 0, "success exit code");
    expect(result.err.empty(), "success leaves stderr empty");
}

void expect_failure(const CliResult& result, int code) {
    expect(result.code == code, "failure exit code");
    expect(result.out.empty(), "failure leaves stdout empty");
    expect(!result.err.empty(), "failure explains the reason on stderr");
}

void test_help() {
    const std::vector<std::vector<std::string>> cases{
        {}, {"--help"}, {"inbox", "--help"}, {"show", "--help"}
    };

    for (const auto& args : cases) {
        const auto result = invoke(args);
        expect_success(result);
        expect(contains(result.out, "Usage:"), "help usage");
        expect(contains(result.out, "inbox"), "help inbox command");
        expect(contains(result.out, "show"), "help show command");
        expect(contains(result.out, "mail_assistant login"), "help login command");
        expect(contains(result.out, "mail_assistant logout"), "help logout command");
    }
}

void test_inbox_all() {
    const std::vector<std::vector<std::string>> cases{{"inbox"}, {"inbox", "--account", "all"}};

    for (const auto& args : cases) {
        const auto result = invoke(args);
        expect_success(result);
        for (const auto* fragment :
            {"数据来源：示例",
                "42",
                "43",
                "44",
                "学校邮箱",
                "QQ邮箱",
                "课程通知",
                "实习通知",
                "图书馆通知",
                "3 封",
                "course@school.example",
                "recruiter@example.com",
                "library@school.example"}) {
            const std::string message = "inbox content missing: " + std::string(fragment);
            expect(contains(result.out, fragment), message.c_str());
        }
        expect(result.out.find("42") < result.out.find("43") &&
                   result.out.find("43") < result.out.find("44"),
            "display preserves inbox order");
        expect(contains(result.out, "ID   账号       发件人") &&
                   contains(result.out, "42   学校邮箱   course@school.example") &&
                   contains(result.out, "43   QQ邮箱     recruiter@example.com"),
            "columns align by display width rather than UTF-8 bytes");
        expect(contains(result.out, "──") && !contains(result.out, "\t") &&
                   !contains(result.out, "\x1b") && !contains(result.out, " / 当前"),
            "plain inbox has row dividers, no tab or color escapes, and concise status");
    }
}

void test_account_filter() {
    const auto result = invoke({"inbox", "--account", "school"});
    expect_success(result);
    expect(contains(result.out, "课程通知"), "school course mail");
    expect(contains(result.out, "图书馆通知"), "school library mail");
    expect(!contains(result.out, "实习通知"), "filter excludes qq mail");
    expect(contains(result.out, "学校邮箱"), "filtered account name");
    expect(contains(result.out, "2 封"), "filtered mail count");
}

void test_id_order_and_full_subject() {
    const std::string subject = std::string(123, 'Q') + "完整主题";
    const std::vector<Mail> unordered{
        {10, "school", "sender@example.test", subject, "", 300},
        {2, "school", "sender@example.test", "较早邮件", "", 100}
    };
    const auto result = invoke({"inbox"}, unordered);
    expect_success(result);
    const auto newest = invoke({"inbox", "--sort", "time", "--limit", "1"}, unordered);
    expect_success(newest);
    expect(
        contains(newest.out, "完整主题") && !contains(newest.out, "较早邮件"), "time before limit");
    const auto next =
        invoke({"find", "SENDER", "--offset", "1", "--limit", "1", "--sort", "id"}, unordered);
    expect_success(next);
    expect(contains(next.out, "完整主题") && !contains(next.out, "较早邮件"),
        "filter, sort, then page");
    expect(result.out.find("\n10 ") < result.out.find("\n2 "), "inbox defaults to newest first");
    const auto filtered = invoke({"inbox", "--account", "school", "--limit", "1"}, unordered);
    expect_success(filtered);
    expect(contains(filtered.out, "完整主题") && !contains(filtered.out, "较早邮件"),
        "account inbox orders by date before pagination");
    const auto by_id = invoke({"inbox", "--sort", "id"}, unordered);
    expect_success(by_id);
    expect(by_id.out.find("\n2 ") < by_id.out.find("\n10 "),
        "explicit IDs ascend independently of time");
    expect(std::count(result.out.begin(), result.out.end(), 'Q') == 123 &&
               contains(result.out, "完整主题"),
        "long subject must wrap without dropping any characters");
}

void test_find_command() {
    const auto result = invoke({"find", "面试"});
    expect_success(result);
    expect(contains(result.out, "实习通知") && contains(result.out, "1 封") &&
               !contains(result.out, "课程通知"),
        "find searches the cached body, not just the subject");
    const auto sender = invoke({"find", "RECRUITER"});
    expect_success(sender);
    expect(contains(sender.out, "实习通知") && contains(sender.out, "1 封"),
        "ASCII sender matching ignores letter case");
    expect_failure(invoke({"find", ""}), 2);
    expect_failure(invoke({"find"}), 2);
}

void test_empty_inbox() {
    const auto result = invoke({"inbox"}, {});
    expect_success(result);
    expect(contains(result.out, "0 封"), "empty inbox count");
    expect(contains(result.out, "数据来源：示例"), "empty inbox sample label");
    expect(contains(result.out, "暂无邮件"), "empty inbox does not show an empty grid");
}

void test_show_by_stable_id() {
    const auto result = invoke({"show", "43"});
    expect_success(result);
    for (const auto* fragment :
        {"数据来源：示例", "43", "qq", "实习通知", "请确认面试时间", "recruiter@example.com"}) {
        expect(contains(result.out, fragment), "mail detail content");
    }
    expect(contains(result.out, "状态: 已解析\n") && !contains(result.out, "当前"),
        "normal details need only the parse state");
}

void test_runtime_errors() {
    struct Case {
        std::vector<std::string> args;
        const char* context;
    };
    const std::vector<Case> cases{
        {{"inbox", "--account", "missing"}, "missing"},
        {{"show", "999"}, "999"},
        {{"show", "18446744073709551615"}, "18446744073709551615"}
    };

    for (const auto& test : cases) {
        const auto result = invoke(test.args);
        expect_failure(result, 1);
        expect(contains(result.err, test.context), "runtime error context");
    }
}

void test_bad_arguments() {
    const std::vector<std::vector<std::string>> cases{
        {"inbox", "--account"},
        {"inbox", "--account", "school", "--account", "qq"},
        {"show"},
        {"show", "42", "43"},
        {"unknown"},
        {"inbox", "--unexpected"},
        {"inbox", "--account", "missing", "--unexpected"},
        {"show", "999", "extra"},
        {"show", ""},
        {"show", "0"},
        {"show", "-1"},
        {"show", "+42"},
        {"show", "42x"},
        {"show", "18446744073709551616"},
        {"show", "999999999999999999999999"}
    };

    for (const auto& args : cases) {
        const auto result = invoke(args);
        expect_failure(result, 2);
    }
}

void test_account_option_requires_value() {
    const std::vector<std::vector<std::string>> cases{
        {"inbox", "--account", ""},
        {"inbox", "--account", "--account"},
        {"inbox", "--account", "--unexpected"},
        {"inbox", "--account", "--help"}
    };

    for (const auto& args : cases) {
        const auto result = invoke(args);
        expect(result.code == 2, "--account requires a nonempty value, not another option");
        expect(result.out.empty(), "missing account value leaves stdout empty");
        expect(!result.err.empty(), "missing account value has a diagnostic");
    }
}

void test_validation_precedes_service_calls() {
    const MailOperations unused{
        [](DataSource, const InboxQuery&) -> Result<std::vector<InboxItem>> {
            throw std::runtime_error("unexpected list");
        },
        [](DataSource, MailId) -> Result<Mail> { throw std::runtime_error("unexpected find"); },
        [](SyncOptions) -> Result<SyncSummary> { throw std::runtime_error("unexpected sync"); }
    };
    for (const auto& args : std::vector<std::vector<std::string>>{
             {}, {"--help"}, {"sync", "--help"}, {"--demo", "--help"}
         }) {
        const auto result = invoke_with(args, unused);
        expect_success(result);
        expect(contains(result.out, "sync") && contains(result.out, "--demo"), "updated help");
    }
    for (const auto& args : std::vector<std::vector<std::string>>{
             {"--demo"},
             {"--demo", "sync"},
             {"sync", "extra"},
             {"sync", "--retry", "--all"},
             {"sync", "--reparse", "--history", "2"},
             {"inbox", "--sort", "date"},
             {"inbox", "--sort", "id", "--sort", "time"},
             {"find", "text", "--limit", "0"},
             {"find", "text", "--limit", "2x"},
             {"inbox", "--offset", "-1"},
             {"inbox", "--offset", "0", "--offset", "2"},
             {"inbox", "--limit", "9223372036854775808"},
             {"sync", "--history", "0"},
             {"sync", "--history", "-3"},
             {"sync", "--history", "3x"},
             {"sync", "--history"},
             {"sync", "--all", "--history", "3"},
             {"--demo", "sync", "--all"},
             {"inbox", "--demo"},
             {"--demo", "--demo", "inbox"},
             {"show", "18446744073709551616"}
         }) {
        expect_failure(invoke_with(args, unused), 2);
    }
}

void test_cache_and_terminal_display() {
    const auto controls = std::string("A\x1b[31m\tB\nC\rD\x7f") + "\xc2\x9b" + "\xe2\x80\xae";
    Mail mail{42, "school", controls, "主题", "第一行\r\n第二行\n第三行\r尾\x1b[0m", 0};
    mail.parse_state = ParseState::failed;
    mail.parse_error = "bad\nparse";
    mail.historical = true;
    mail.attachments.push_back({controls, "application/octet-stream", 9});
    const MailOperations operations{
        [&](DataSource source, const InboxQuery& query) -> Result<std::vector<InboxItem>> {
            expect(
                source == DataSource::cache && query.account_id == "school", "cache list routing");
            return std::vector<InboxItem>{
                {42, "school", "学校邮箱", mail.sender, mail.subject, 0, ParseState::failed, true}
            };
        },
        [&](DataSource source, MailId id) -> Result<Mail> {
            expect(source == DataSource::cache && id == 42, "cache detail routing");
            return mail;
        },
        [](SyncOptions) -> Result<SyncSummary> { throw std::runtime_error("unexpected sync"); }
    };
    const auto list = invoke_with({"inbox", "--account", "school"}, operations);
    const auto detail = invoke_with({"show", "42"}, operations);
    for (const auto* result : {&list, &detail}) {
        expect_success(*result);
        expect(contains(result->out, "数据来源：缓存") && contains(result->out, "解析失败") &&
                   contains(result->out, "历史邮件"),
            "cache output shows source and states");
        expect(!contains(result->out, "\x1b") && !contains(result->out, "\x7f") &&
                   !contains(result->out, "\xc2\x9b") && !contains(result->out, "\xe2\x80\xae") &&
                   !contains(result->out, "B\nC") && !contains(result->out, "\r"),
            "untrusted metadata must not emit terminal control characters");
        expect(contains(result->out, "主题"), "valid UTF-8 stays readable");
    }
    expect(contains(detail.out, "第一行\n第二行\n第三行") &&
               contains(detail.out, "application/octet-stream") && contains(detail.out, "9") &&
               contains(detail.out, "bad") && contains(detail.out, "parse"),
        "detail preserves body line breaks, attachments and parsing diagnostics");
}

void test_narrow_and_styled_table() {
    const auto max_id = std::numeric_limits<MailId>::max();
    Mail mail{max_id, "school", std::string(180, 'x'), std::string(180, 'y'), "正文", 100};
    mail.historical = true;
    const MailOperations operations{
        [&](DataSource, const InboxQuery&) -> Result<std::vector<InboxItem>> {
            return std::vector<InboxItem>{
                {max_id,
                    "school",
                    "学校邮箱",
                    mail.sender,
                    mail.subject,
                    mail.received_at_utc,
                    mail.parse_state,
                    mail.historical}
            };
        },
        [&](DataSource, MailId) -> Result<Mail> { return mail; },
        [](SyncOptions) -> Result<SyncSummary> { throw std::runtime_error("unexpected sync"); }
    };
    const auto narrow = invoke_with({"inbox"}, operations, {84, false});
    expect_success(narrow);
    expect(contains(narrow.out, "18446744073709551615") && contains(narrow.out, "历史邮件") &&
               contains(narrow.out, "…") && !contains(narrow.out, mail.sender) &&
               !contains(narrow.out, mail.subject),
        "narrow tables shorten long metadata without losing the full local ID and status");
    expect(std::count(narrow.out.begin(), narrow.out.end(), 'y') == 180,
        "narrow terminals wrap all subject characters");
    // 此夹具仅含 ASCII、汉字和单列宽的表格分隔符。
    std::istringstream lines(narrow.out);
    for (std::string line; std::getline(lines, line);) {
        std::size_t width{};
        for (std::string_view rest{line}; !rest.empty();) {
            if (static_cast<unsigned char>(rest.front()) < 0x80) {
                ++width;
                rest.remove_prefix(1);
            } else {
                expect(rest.size() >= 3, "table preserves complete UTF-8 characters");
                width += rest.starts_with("─") || rest.starts_with("…") ? 1 : 2;
                rest.remove_prefix(3);
            }
        }
        expect(width <= 84, "narrow table fits within the available display columns");
    }
    const auto very_narrow = invoke_with({"inbox"}, operations, {40, false});
    expect_success(very_narrow);
    expect(contains(very_narrow.out, "ID: 18446744073709551615") &&
               contains(very_narrow.out, "状态: 已解析 / 历史邮件"),
        "terminals too narrow for a table fall back to a readable record layout");
    expect(std::count(very_narrow.out.begin(), very_narrow.out.end(), 'y') == 180,
        "stacked layout preserves the whole subject");
    const auto tiny = invoke_with({"inbox"}, operations, {20, false});
    expect_success(tiny);
    expect(contains(tiny.out, "ID:\n18446744073709551615\n") &&
               contains(tiny.out, "状态:\n已解析 / 历史邮件\n"),
        "fixed values keep all characters on their own line when labels cannot fit");
    const auto detail = invoke_with({"show", "18446744073709551615"}, operations, {84, false});
    expect_success(detail);
    expect(contains(detail.out, mail.sender) && contains(detail.out, mail.subject),
        "detail retains full content regardless of terminal width");
    const auto styled = invoke_with({"inbox"}, operations, {120, true});
    expect_success(styled);
    expect(contains(styled.out, "\x1b[1;33m") && contains(styled.out, "\x1b[0m"),
        "interactive output styles table headers");
}

void test_sync_exit_codes() {
    MailOperations operations;
    const Error failure{
        ErrorCode::network_error, "Synthetic failure\x1b", "school", std::nullopt, "imap.fetch"
    };
    const SyncFailure item{{"school", "INBOX", 77, 102}, failure};
    const std::vector<std::pair<SyncSummary, int>> cases{
        {{}, 0},
        {{2, 2, 0, false, {}}, 0},
        {{2, 1, 1, true, {item}}, 3},
        {{1, 0, 1, false, {item}}, 1}
    };
    for (const auto& [summary, code] : cases) {
        operations.sync = [&](SyncOptions options) {
            const auto limit = options.history_limit;
            expect(limit == 0, "ordinary sync must not backfill history");
            return Result<SyncSummary>{summary};
        };
        const auto result = invoke_with({"sync"}, operations);
        expect(result.code == code && contains(result.out, "新增") &&
                   contains(result.out, "成功") && contains(result.out, "失败"),
            "sync reports counts and maps the result to an exit code");
        if (summary.failed) {
            expect(contains(result.err, "102") && contains(result.err, "imap.fetch") &&
                       contains(result.err, "school") && !contains(result.err, "\x1b"),
                "per-mail failure is located and safely displayed");
        } else {
            expect(result.err.empty(), "successful sync has no diagnostic");
        }
        if (summary.reindexed)
            expect(contains(result.out, "重新索引"), "range change is visible");
    }
    operations.sync = [&](SyncOptions) { return Result<SyncSummary>{std::unexpected(failure)}; };
    expect_failure(invoke_with({"sync"}, operations), 1);
}

void test_local_auth_failure_does_not_imply_pause() {
    MailOperations operations;
    operations.sync = [](SyncOptions) -> Result<SyncSummary> {
        return std::unexpected(
            Error{ErrorCode::auth_error, "Local credential unavailable", {}, {}, "login"});
    };
    const auto result = invoke_with({"sync"}, operations);
    expect_failure(result, 1);
    expect(contains(result.err, "auth_error") && !contains(result.err, "sync --retry"),
        "the CLI cannot infer a persisted pause from an authentication error");
}

void test_recovery_actions() {
    MailOperations operations;
    for (const auto& [action, hint] :
        {std::pair{RecoveryAction::login, "mail_assistant login"},
            std::pair{RecoveryAction::resume_sync, "sync --retry"},
            std::pair{RecoveryAction::retry_download, "sync --retry"},
            std::pair{RecoveryAction::reparse, "sync --reparse"}}) {
        const Error error{ErrorCode::auth_error, "Changed diagnostic", {}, {}, {}, action};
        operations.sync = [&](SyncOptions) -> Result<SyncSummary> {
            if (action == RecoveryAction::retry_download || action == RecoveryAction::reparse)
                return SyncSummary{1, 0, 1, false, {{{"school", "INBOX", 77, 1}, error}}};
            return std::unexpected(error);
        };
        const auto result = invoke_with({"sync"}, operations);
        expect(result.code == 1, "round and single-message failures should return 1");
        expect(contains(result.err, hint) && result.err.find(hint) == result.err.rfind(hint),
            "render each structured recovery hint exactly once, independently of diagnostic text");
    }
    for (const auto& args :
        std::vector<std::vector<std::string>>{{"inbox"}, {"show", "1"}, {"sync"}})
        expect_failure(invoke_with(args, {}), 1);
}

void test_sync_history_options() {
    MailOperations operations;
    operations.sync = [](SyncOptions options) {
        const auto limit = options.history_limit;
        return Result<SyncSummary>{SyncSummary{limit == 42 ? 42U : 0U, 0, 0, false, {}}};
    };
    const auto history = invoke_with({"sync", "--history", "42"}, operations);
    expect_success(history);
    expect(contains(history.out, "新增 42 封"), "history requests the specified count");
    operations.sync = [](SyncOptions options) {
        const auto limit = options.history_limit;
        expect(limit == std::numeric_limits<std::size_t>::max(), "all requests unlimited history");
        return Result<SyncSummary>{SyncSummary{}};
    };
    expect_success(invoke_with({"sync", "--all"}, operations));
}

void test_login_and_logout_arguments() {
    MailOperations operations;
    operations.login_defaults = []() -> Result<Environment> {
        throw std::runtime_error("unexpected login defaults");
    };
    operations.login = [](const Environment&, std::string_view) -> Status {
        throw std::runtime_error("unexpected login");
    };
    operations.logout = []() -> Status { throw std::runtime_error("unexpected logout"); };
    for (const auto& command : {"login", "logout"}) {
        const auto help = invoke_with({command, "--help"}, operations);
        expect_success(help);
        expect(contains(help.out, "mail_assistant login [--advanced]") &&
                   contains(help.out, "mail_assistant logout"),
            "login and logout are documented");
        expect_failure(invoke_with({"--demo", command}, operations), 2);
        expect_failure(invoke_with({command, "extra"}, operations), 2);
    }
    expect_failure(invoke_with({"logout", "--advanced"}, operations), 2);
    expect_failure(invoke_with({"login", "--advanced", "extra"}, operations), 2);
    const auto invalid = invoke_with({"login", "--password", "sample-secret"}, operations);
    expect_failure(invalid, 2);
    expect(!contains(invalid.err, "sample-secret"), "bad arguments never echo password values");
}

void test_login_defaults_and_no_secret_output() {
    Environment captured;
    const std::string secret = " sample-password ";
    int calls{};
    MailOperations operations;
    operations.login_defaults = [] {
        return Result<Environment>{
            {{"HOME", "/test/home"}, {"MAILAI_PASSWORD_ENV", "LEGACY_PASSWORD_REFERENCE"}}
        };
    };
    operations.login = [&](const Environment& env, std::string_view password) -> Status {
        ++calls;
        captured = env;
        expect(password == secret, "password reaches service unchanged");
        return {};
    };
    std::istringstream lines("student@bjtu.edu.cn\n");
    const cli::LoginInput input{
        [&](std::string& line) { return static_cast<bool>(std::getline(lines, line)); },
        [&](std::string& password) {
            password = secret;
            return true;
        }
    };
    auto result = invoke_with({"login"}, operations, {}, input);
    expect(result.code == 0 && !result.out.empty() && calls == 1, "login succeeds once");
    expect(captured.at("MAILAI_EMAIL") == "student@bjtu.edu.cn" &&
               captured.at("MAILAI_IMAP_HOST") == "mail.bjtu.edu.cn" &&
               captured.at("MAILAI_IMAP_USER") == "student@bjtu.edu.cn" &&
               captured.at("MAILAI_IMAP_TLS") == "implicit" &&
               captured.at("MAILAI_IMAP_PORT") == "993" &&
               captured.at("MAILAI_DATA_DIR") == "/test/home/.local/share/mail-ai-assistant" &&
               !captured.contains("MAILAI_PASSWORD_ENV"),
        "fresh login uses known provider and secure transport defaults");
    expect(contains(result.err, "连接配置：mail.bjtu.edu.cn:993 (TLS)") &&
               contains(result.err, "客户端专用密码: ") && !contains(result.err, "输入隐藏") &&
               !contains(result.err, "TLS 模式") && !contains(result.err, "IMAP 端口") &&
               !contains(result.err, "邮件数据目录"),
        "default login uses provider-specific prompt and skips redundant prompts");
    for (const auto& [key, value] : captured)
        expect(!contains(value, secret), "configuration never contains the password");
    expect(!contains(result.out, secret) && !contains(result.err, secret),
        "login output never contains password");

    lines = std::istringstream("user@qq.com\n");
    result = invoke_with({"login"}, operations, {}, input);
    expect(result.code == 0 && captured.at("MAILAI_IMAP_HOST") == "imap.qq.com" &&
               captured.at("MAILAI_IMAP_TLS") == "implicit" &&
               captured.at("MAILAI_IMAP_PORT") == "993" &&
               contains(result.err, "IMAP 授权码（非登录密码）: "),
        "preset providers resolve host, port, and credential prompt automatically");

    lines = std::istringstream("user@example.test\nmail.example.test\n");
    result = invoke_with({"login"}, operations, {}, input);
    expect(result.code == 0 && captured.at("MAILAI_IMAP_HOST") == "mail.example.test" &&
               captured.at("MAILAI_IMAP_USER") == "user@example.test" &&
               captured.at("MAILAI_IMAP_TLS") == "implicit" &&
               captured.at("MAILAI_IMAP_PORT") == "993" &&
               contains(result.err, "IMAP 客户端密码或授权码: "),
        "unknown domain only asks for IMAP host in default login");

    operations.login_defaults = [] {
        return Result<Environment>{
            {{"HOME", "/test/home"},
                {"MAILAI_EMAIL", "user@example.test"},
                {"MAILAI_IMAP_HOST", "mail.example.test"},
                {"MAILAI_IMAP_USER", "other-user"},
                {"MAILAI_IMAP_TLS", "implicit"},
                {"MAILAI_IMAP_PORT", "999"}}
        };
    };
    lines = std::istringstream("user@example.test\n\n\nstarttls\n\n~/chosen\n");
    result = invoke_with({"login", "--advanced"}, operations, {}, input);
    expect(result.code == 0 && captured.at("MAILAI_IMAP_HOST") == "mail.example.test" &&
               captured.at("MAILAI_IMAP_USER") == "other-user" &&
               captured.at("MAILAI_IMAP_TLS") == "starttls" &&
               captured.at("MAILAI_IMAP_PORT") == "143" &&
               captured.at("MAILAI_DATA_DIR") == "/test/home/chosen" &&
               !contains(result.err, "邮箱地址 [user@example.test]"),
        "advanced login accepts remembered settings without echoing saved email");
}

void test_named_login_configures_selected_mailbox() {
    MailOperations operations;
    operations.accounts.defaults = [](const AccountId& id) -> Result<Environment> {
        expect(id == "qq", "load only the selected account defaults");
        return Environment{
            {"HOME", "/test/home"},
            {"MAILAI_EMAIL", "old@qq.com"},
            {"MAILAI_DATA_DIR", "/test/shared"}
        };
    };
    Environment saved;
    operations.login = [&](const Environment& settings, std::string_view) -> Status {
        saved = settings;
        return {};
    };
    const cli::LoginInput input{
        [](std::string& line) {
            line = "new@qq.com";
            return true;
        },
        [](std::string& password) {
            password = "fixture";
            return true;
        }
    };
    const auto result = invoke_with({"login", "--account", "qq"}, operations, {}, input);
    expect(result.code == 0 && contains(result.err, "授权码") && !contains(result.err, "fixture"),
        "interactive named login prompts on stderr without exposing the password");
    expect(saved.at("MAILAI_ACCOUNT_ID") == "qq" && saved.at("MAILAI_IMAP_HOST") == "imap.qq.com" &&
               saved.at("MAILAI_DATA_DIR") == "/test/shared",
        "a new email address cannot drop an explicitly selected account or its cache");
}

void test_login_cancellation_and_failure() {
    int calls{};
    int password_reads{};
    const std::string secret = "test-login-password";
    MailOperations operations;
    operations.login_defaults = [] { return Result<Environment>{{{"HOME", "/test/home"}}}; };
    operations.login = [&](const Environment&, std::string_view) -> Status {
        ++calls;
        return std::unexpected(
            Error{ErrorCode::auth_error, "Invalid password: " + secret, {}, {}, "imap.connect"});
    };
    std::istringstream lines("user@example.test\nmail.example.test\n");
    cli::LoginInput input{
        [&](std::string& line) { return static_cast<bool>(std::getline(lines, line)); },
        [&](std::string&) {
            ++password_reads;
            return false;
        }
    };
    expect_failure(invoke_with({"login"}, operations), 1);
    expect_failure(invoke_with({"login"}, operations, {}, input), 1);
    expect(calls == 0 && password_reads == 1, "cancelled password does not call login service");

    lines = std::istringstream("");
    expect_failure(invoke_with({"login"}, operations, {}, input), 1);
    expect(calls == 0 && password_reads == 1, "cancelled input never asks for password");

    lines = std::istringstream("user@example.test\n\n");
    expect_failure(invoke_with({"login"}, operations, {}, input), 1);
    expect(calls == 0 && password_reads == 1,
        "unknown provider cannot silently supply a guessed host");

    lines = std::istringstream("user@example.test\nimap://mail.example.test\n");
    const auto invalid_host = invoke_with({"login"}, operations, {}, input);
    expect_failure(invalid_host, 1);
    expect(calls == 0 && password_reads == 1,
        "a server URL is rejected before prompting for a password");

    lines = std::istringstream("user@example.test\nmail.example.test\n\n\n65536\n\n");
    expect_failure(invoke_with({"login", "--advanced"}, operations, {}, input), 1);
    expect(calls == 0 && password_reads == 1, "invalid port rejected before password prompt");

    lines = std::istringstream("user@example.test\nmail.example.test\n");
    input.read_password = [&](std::string& password) {
        password = secret;
        return true;
    };
    const auto result = invoke_with({"login"}, operations, {}, input);
    expect_failure(result, 1);
    expect(calls == 1 && contains(result.err, "auth_error") && !contains(result.err, secret),
        "login failure preserves error classification but never exposes password");
}

void test_logout() {
    MailOperations operations;
    int calls{};
    operations.logout = [&]() -> Status {
        ++calls;
        return {};
    };
    const auto result = invoke_with({"logout"}, operations);
    expect_success(result);
    expect(calls == 1 && contains(result.out, "缓存"), "logout reports cached mail is retained");
    operations.logout = []() -> Status {
        return std::unexpected(Error{ErrorCode::storage_error, "Logout failed", {}, {}});
    };
    expect_failure(invoke_with({"logout"}, operations), 1);
}

}  // namespace

int main() {
    try {
        test_help();
        test_inbox_all();
        test_id_order_and_full_subject();
        test_find_command();
        test_account_filter();
        test_empty_inbox();
        test_show_by_stable_id();
        test_runtime_errors();
        test_bad_arguments();
        test_account_option_requires_value();
        test_validation_precedes_service_calls();
        test_cache_and_terminal_display();
        test_narrow_and_styled_table();
        test_sync_exit_codes();
        test_local_auth_failure_does_not_imply_pause();
        test_recovery_actions();
        test_sync_history_options();
        test_login_and_logout_arguments();
        test_login_defaults_and_no_secret_output();
        test_named_login_configures_selected_mailbox();
        test_login_cancellation_and_failure();
        test_logout();

        std::cout << "CLI tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "test failed: " << error.what() << '\n';
        return 1;
    }
}
