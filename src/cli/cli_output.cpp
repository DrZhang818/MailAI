#include "cli_output.h"

#include <array>
#include <cstdint>
#include <ctime>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>

#include "mailai/error_message.h"

namespace mailai::cli {
std::string display_time(std::int64_t seconds, bool compact) {
    if (std::in_range<std::time_t>(seconds)) {
        const auto timestamp = static_cast<std::time_t>(seconds);
        std::tm local{};
        char buffer[64]{};
        if (::localtime_r(&timestamp, &local) &&
            std::strftime(buffer,
                sizeof(buffer),
                compact ? "%Y-%m-%d %H:%M" : "%Y-%m-%d %H:%M:%S %z",
                &local) != 0)
            return buffer;
    }
    return "UTC秒 " + std::to_string(seconds);
}

namespace {

void print_source(std::ostream& out, DataSource source) {
    out << "数据来源：" << (source == DataSource::demo ? "示例" : "缓存") << '\n';
}

std::string display_state(ParseState state, bool historical) {
    std::string result = state == ParseState::failed ? "解析失败" : "已解析";
    if (historical)
        result += " / 历史邮件";
    return result;
}

void print_field(std::ostream& out, std::string_view name, std::string_view value) {
    out << name << ": ";
    print_text(out, value);
    out << '\n';
}

void print_attachments(std::ostream& out, const std::vector<AttachmentInfo>& items) {
    out << "附件: " << items.size() << " 个\n";
    std::size_t part = 0;
    for (const auto& attachment : items) {
        out << "  " << ++part << ". ";
        print_text(out, attachment_filename(attachment, part));
        out << " (";
        print_text(out, attachment.media_type);
        out << ", " << attachment.size_bytes << " 字节)\n";
    }
}

void print_body_table(std::ostream& out, const BodyTable& table, const TerminalOptions& terminal) {
    if (table.rows.empty() || table.rows.front().empty())
        return;
    std::vector<TableColumn> columns;
    for (const auto& title : table.rows.front()) columns.push_back({title, 0, true, true, true});
    if (table.rows.size() == 1) {
        for (auto& column : columns) column.title = {};
        print_table(out, columns, table.rows, terminal);
    } else {
        print_table(out, columns, std::span{table.rows}.subspan(1), terminal);
    }
}

}  // namespace

void print_help(std::ostream& out) {
    out << "Usage:\n"
           "  mail_assistant login [--advanced] [--account <id>]\n"
           "  mail_assistant login --account <id> --env\n"
           "  mail_assistant logout [--account <id>]\n"
           "  mail_assistant account list | account pause <id> | account resume <id>\n"
           "  mail_assistant status [--account <id>] | doctor [--account <id>]\n"
           "  mail_assistant sync [--account <id|all>] [--history <count> | --all | --retry | "
           "--reparse]\n"
           "  mail_assistant [--demo] inbox [--account <id|all>] [--sort id|time] [--limit N] "
           "[--offset N]\n"
           "  mail_assistant [--demo] find [<keyword>] [filters] [--sort id|time] [--limit N] "
           "[--offset N]\n"
           "  mail_assistant [--demo] show <mail-id>\n"
           "  mail_assistant attachment find [--name <text>] [--type <type>] [filters]\n"
           "  mail_assistant attachment list --mail <id>\n"
           "  mail_assistant attachment save --mail <id> --part <number> --dir <directory>\n"
           "  mail_assistant --help\n"
           "安装后可用 mailai 代替 mail_assistant。\n"
           "筛选：--account <id> --from <text> --subject <text> --since <30d|YYYY-MM-DD> --until "
           "<date>\n"
           "      --has-attachment | --no-attachment  --attachment-name <text> --attachment-type "
           "<pdf|image/*>\n"
           "      --min-size <bytes> --max-size <bytes> --min-attachment-size <bytes> "
           "--max-attachment-size <bytes>\n"
           "login 交互配置账号（默认仅询问邮箱和密码，--advanced 可自定义服务器与目录）；logout "
           "清除登录凭据并保留邮件缓存。\n"
           "sync --retry 恢复认证并重试暂停或延期的下载，--reparse 仅重新解析缓存原文。\n"
           "收件箱默认按接收时间从新到旧，搜索默认按 ID 升序。可用 --sort time 或 --sort id "
           "切换，--offset 跳过指定条数。\n"
           "默认读取本地缓存；--demo 仅查看虚构邮件。\n";
}

void print_error(std::ostream& err, const Error& error) {
    print_text(err, error.message);
    err << " [code=" << error_code_name(error.code) << ']';
    if (error.account_id) {
        err << " [account=";
        print_text(err, *error.account_id);
        err << ']';
    }
    if (error.mail_id)
        err << " [mail=" << *error.mail_id << ']';
    if (!error.stage.empty()) {
        err << " [stage=";
        print_text(err, error.stage);
        err << ']';
    }
    err << '\n';
    switch (error.recovery) {
        case RecoveryAction::none:
            break;
        case RecoveryAction::login:
            err << error_message::login::login_hint << '\n';
            break;
        case RecoveryAction::resume_sync:
            err << error_message::sync::auth_paused << '\n';
            break;
        case RecoveryAction::retry_download:
            err << error_message::sync::manual_retry << '\n';
            break;
        case RecoveryAction::reparse:
            err << error_message::sync::local_retry << '\n';
            break;
    }
}

void print_inbox(std::ostream& out,
    DataSource source,
    const std::vector<InboxItem>& items,
    const TerminalOptions& terminal) {
    print_source(out, source);
    if (items.empty()) {
        out << "暂无邮件\n共 0 封\n";
        return;
    }
    constexpr std::array columns{
        TableColumn{"ID", 0, false},
        TableColumn{"账号", 16, true, true},
        TableColumn{"发件人", 36},
        TableColumn{"主题", 0, true, true},
        TableColumn{"接收时间", 0, false},
        TableColumn{"状态", 0, false}
    };
    std::vector<TableRow> rows;
    rows.reserve(items.size());
    for (const auto& item : items) {
        rows.push_back(
            {std::to_string(item.id),
                source == DataSource::cache && item.account_name != item.account_id
                    ? item.account_id + " · " + item.account_name
                    : item.account_name,
                item.sender,
                item.subject,
                display_time(item.received_at_utc, true),
                display_state(item.parse_state, item.historical)});
    }
    out << '\n';
    print_table(out, columns, rows, terminal);
    out << '\n';
    out << "共 " << items.size() << " 封\n";
}

void print_attachment_hits(std::ostream& out, const std::vector<InboxItem>& items) {
    print_source(out, DataSource::cache);
    for (const auto& item : items) {
        const auto& hit = item.attachment.value();
        const auto part = hit.ordinal + 1;
        out << "--mail " << item.id << " --part " << part << "  [";
        print_text(out, item.account_id);
        out << "] ";
        print_text(out, attachment_filename(hit.info, part));
        out << " (";
        print_text(out, hit.info.media_type);
        out << ", " << hit.info.size_bytes << " 字节)  ";
        print_text(out, item.subject);
        out << '\n';
    }
    out << "共 " << items.size() << " 个附件\n";
}

void print_attachment_list(std::ostream& out, const std::vector<AttachmentInfo>& items) {
    print_source(out, DataSource::cache);
    print_attachments(out, items);
}

void print_saved_attachment(std::ostream& out, const std::filesystem::path& path) {
    print_field(out, "已保存", path.string());
}

void print_mail(
    std::ostream& out, DataSource source, const Mail& mail, const TerminalOptions& terminal) {
    print_source(out, source);
    out << "ID: " << mail.id << '\n';
    print_field(out, "账号", mail.account_id);
    print_field(out, "发件人", mail.sender);
    print_field(out, "主题", mail.subject);
    print_field(out, "接收时间", display_time(mail.received_at_utc));
    print_field(out, "状态", display_state(mail.parse_state, mail.historical));
    if (mail.parse_state == ParseState::failed)
        print_field(out, "解析错误", mail.parse_error);
    print_attachments(out, mail.attachments);
    out << "正文:\n";
    if (mail.body_blocks.empty()) {
        print_text(out, mail.body, true);
        out << '\n';
        return;
    }
    for (const auto& block : mail.body_blocks) {
        if (const auto* text = std::get_if<std::string>(&block))
            print_text(out, *text, true);
        else
            print_body_table(out, std::get<BodyTable>(block), terminal);
        out << '\n';
    }
}

void print_sync_summary(std::ostream& out, std::ostream& err, const SyncSummary& summary) {
    print_source(out, DataSource::cache);
    if (summary.reindexed)
        out << "UIDVALIDITY 已变化，重新索引收件箱。\n";
    out << "同步结果：新增 " << summary.discovered << " 封，成功 " << summary.success
        << " 封，失败 " << summary.failed << " 封\n";
    for (const auto& failure : summary.failures) {
        err << "UID " << failure.key.uid << " (UIDVALIDITY " << failure.key.uid_validity << "): ";
        print_error(err, failure.error);
    }
}

}  // namespace mailai::cli
