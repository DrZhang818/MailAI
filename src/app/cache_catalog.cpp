#include "cache_catalog.h"

#include <optional>
#include <utility>

#include "login_service.h"
#include "mailai/error_message.h"
#include "mailai/mail_read_store.h"
#include "mailai/mime.h"
#include "store/cache.h"

namespace mailai::catalog_detail {
namespace {

Result<std::optional<SqliteDatabase>> open_read_cache(const Environment& env) {
    auto directory = login_detail::resolve_cache_directory(env);
    if (!directory)
        return std::unexpected(directory.error());

    return cache::open_reader(*directory);
}

Result<std::vector<InboxItem>> list_cache(const Environment& env, const InboxQuery& query) {
    auto cache = open_read_cache(env);
    if (!cache)
        return std::unexpected(cache.error());
    auto items = *cache ? MailReadStore{**cache}.list(query) : list_inbox({}, {}, query);
    // 已登录但尚未首次同步的账号还没有数据库记录，离线列表仍应为空。
    if (!items && items.error().code == ErrorCode::unknown_account && query.account_id &&
        !login_detail::explicit_mailbox(env)) {
        auto profile = login_detail::saved_profile(env, *query.account_id);
        if (profile) {
            auto selected = login_detail::resolve_cache_directory(env);
            auto saved = resolve_data_dir(*profile);
            if (selected && saved && *selected == *saved)
                return std::vector<InboxItem>{};
        }
    }
    return items;
}

Result<SqliteDatabase> open_mail_cache(const Environment& env, MailId id) {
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
    return std::move(**cache);
}

Result<Mail> find_cache(const Environment& env, MailId id) {
    auto cache = open_mail_cache(env, id);
    if (!cache)
        return std::unexpected(cache.error());
    MailReadStore mails{*cache};
    auto mail = mails.find(id);
    if (!mail || mail->parse_state != ParseState::parsed)
        return mail;
    auto raw = mails.read_raw(id);
    if (!raw)
        return std::unexpected(raw.error());
    // 从原文恢复表格，不修改已缓存的正文，也不需要重新连接服务器。
    if (auto blocks = parse_body_blocks(*raw); blocks)
        mail->body_blocks = std::move(*blocks);
    return mail;
}

}  // namespace

MailCatalog make_cache_catalog(const Environment& env) {
    return {
        .list = [env](const InboxQuery& query) { return list_cache(env, query); },
        .find = [env](MailId id) { return find_cache(env, id); }
    };
}

Result<AttachmentSnapshot> read_cached_attachment(
    const Environment& env, MailId id, AttachmentRead mode) {
    if (auto valid = validate_mail_id(id); !valid)
        return std::unexpected(valid.error());
    auto cache = open_mail_cache(env, id);
    if (!cache)
        return std::unexpected(cache.error());
    return MailReadStore{*cache}.read_attachments(id, mode);
}

}  // namespace mailai::catalog_detail
