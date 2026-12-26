#include "mailai/services.h"

#include <optional>
#include <utility>

#include "login_service.h"
#include "mailai/credential_store.h"
#include "mailai/error_message.h"
#include "mailai/imap.h"
#include "mailai/mime.h"
#include "mailai/sync.h"
#include "store/cache.h"

namespace mailai {
namespace {

// 示例数据与真实缓存分开，查询示例不接触数据库。
const std::vector<Account>& demo_accounts() {
    static const std::vector<Account> accounts{
        {"school", "学校邮箱", "student@school.example"}, {"qq", "QQ邮箱", "student@qq.example"}
    };
    return accounts;
}

const std::vector<Mail>& demo_mails() {
    static const std::vector<Mail> mails{
        {44, "school", "library@school.example", "图书馆通知", "请按时归还图书", 100},
        {43, "qq", "recruiter@example.com", "实习通知", "请确认面试时间", 200},
        {42, "school", "course@school.example", "课程通知", "请查看课程安排", 200}
    };
    return mails;
}

Result<std::optional<SqliteStore>> open_read_cache(const Environment& env) {
    auto directory = login_detail::resolve_cache_directory(env);
    if (!directory)
        return std::unexpected(directory.error());

    return cache::open_reader(*directory);
}

Result<std::vector<InboxItem>> list_cache(const Environment& env, const InboxQuery& query) {
    auto cache = open_read_cache(env);
    if (!cache)
        return std::unexpected(cache.error());
    if (!*cache)
        return list_inbox({}, {}, query);
    return (*cache)->list(query);
}

Result<Mail> find_cache(const Environment& env, MailId id) {
    auto cache = open_read_cache(env);
    if (!cache)
        return std::unexpected(cache.error());
    if (!*cache) {
        return std::unexpected(Error{
            ErrorCode::mail_not_found,
            error_message::common::mail_not_found,
            std::nullopt,
            id,
            "storage.find"
        });
    }
    auto mail = (*cache)->find(id);
    if (!mail || mail->parse_state != ParseState::parsed)
        return mail;
    auto raw = (*cache)->read_raw(id);
    if (!raw)
        return std::unexpected(raw.error());
    // 从原文恢复表格，不修改已缓存的正文，也不需要重新连接服务器。
    if (auto blocks = parse_body_blocks(*raw); blocks)
        mail->body_blocks = std::move(*blocks);
    return mail;
}

Result<SyncSummary> sync_cache(
    const Environment& env, const CredentialStore& credentials, SyncOptions options) {
    if (!options.valid())
        return std::unexpected(Error{
            ErrorCode::invalid_argument, error_message::common::invalid_sync_options, {}, {}
        });
    std::optional<RuntimeConfig> config;
    std::filesystem::path directory;
    if (options.mode == SyncMode::reparse) {
        auto resolved = login_detail::resolve_cache_directory(env);
        if (!resolved)
            return std::unexpected(resolved.error());
        directory = *resolved;
    } else {
        auto settings = login_detail::resolve_sync_settings(env, credentials);
        if (!settings)
            return std::unexpected(settings.error());
        config = std::move(*settings);
        directory = config->data_dir;
    }
    auto writer = cache::open_writer(
        directory, config ? cache::Creation::allow : cache::Creation::existing_only);
    if (!writer)
        return std::unexpected(writer.error());
    if (!*writer)
        return SyncSummary{};
    auto& store = (*writer)->store;
    if (!config)
        return reparse_inbox(store);
    return sync_inbox(store, *config, options.history_limit, options.mode == SyncMode::retry);
}

}  // namespace

MailServices make_runtime_services(Environment env) {
    const auto credentials = make_keychain_store();
    return {
        [env](DataSource source, const InboxQuery& query) -> Result<std::vector<InboxItem>> {
            if (auto valid = validate_inbox_query(query); !valid)
                return std::unexpected(valid.error());
            if (source != DataSource::demo && source != DataSource::cache)
                return std::unexpected(Error{
                    ErrorCode::invalid_argument,
                    error_message::common::invalid_source,
                    query.account_id,
                    {}
                });
            if (source == DataSource::demo)
                return list_inbox(demo_accounts(), demo_mails(), query);
            return list_cache(env, query);
        },
        [env](DataSource source, MailId id) -> Result<Mail> {
            if (auto valid = validate_mail_id(id); !valid)
                return std::unexpected(valid.error());
            if (source != DataSource::demo && source != DataSource::cache)
                return std::unexpected(Error{
                    ErrorCode::invalid_argument, error_message::common::invalid_source, {}, id
                });
            if (source == DataSource::demo)
                return find_mail(demo_mails(), id);
            return find_cache(env, id);
        },
        [env, credentials](SyncOptions options) { return sync_cache(env, credentials, options); },
        [env] { return login_detail::login_defaults(env); },
        [env, credentials](const Environment& input, std::string_view password) {
            return login_detail::remember_login(
                env, input, password, credentials, read_mailbox_snapshot);
        },
        [env = std::move(env), credentials] { return login_detail::forget_login(env, credentials); }
    };
}

}  // namespace mailai
