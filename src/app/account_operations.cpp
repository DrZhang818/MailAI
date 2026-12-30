#include "account_operations.h"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <utility>

#include "config/mailbox_settings.h"
#include "mailai/account_store.h"
#include "mailai/error_message.h"
#include "mailai/mail_read_store.h"
#include "mailai/sync.h"
#include "mailai/sync_store.h"
#include "store/cache.h"

namespace mailai::account_detail {
namespace {

namespace errors = error_message::accounts;

std::unexpected<Error> unknown(const AccountId& id) {
    return std::unexpected(Error{
        ErrorCode::unknown_account, error_message::common::unknown_account, id, {}, "account"
    });
}

std::unexpected<Error> config_error(std::string message, AccountSelection id = {}) {
    return std::unexpected(Error{ErrorCode::config_error, std::move(message), id, {}, "doctor"});
}

}  // namespace

Result<SyncSummary> sync_one(const Environment& env,
    const CredentialStore& credentials,
    SyncOptions options,
    const AccountSelection& account) {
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
        auto settings = login_detail::resolve_sync_settings(env, credentials, account);
        if (!settings)
            return std::unexpected(settings.error());
        config = std::move(*settings);
        directory = config->data_dir;
    }
    auto writer = cache::open_writer(
        directory, config ? cache::Creation::allow : cache::Creation::existing_only);
    if (!writer)
        return std::unexpected(writer.error());
    if (!*writer) {
        if (account)
            return unknown(*account);
        return SyncSummary{};
    }
    auto& database = (*writer)->database;
    SyncStore sync{database};
    if (!config) {
        MailReadStore mails{database};
        return reparse_inbox(mails, sync, account);
    }
    AccountStore accounts{database};
    return sync_inbox(
        accounts, sync, *config, options.history_limit, options.mode == SyncMode::retry);
}

namespace {

Result<std::vector<AccountSync>> sync_accounts(const Environment& env,
    const CredentialStore& credentials,
    const AccountSelection& account,
    SyncOptions options) {
    // 离线重解析在同一库内一次完成，显式环境始终只选择它描述的账号。
    if (options.mode == SyncMode::reparse || login_detail::explicit_mailbox(env) || account) {
        auto result = sync_one(env, credentials, options, account);
        if (!result) {
            if (account)
                result.error().account_id = *account;
            return std::unexpected(result.error());
        }
        return std::vector<AccountSync>{{account.value_or(""), std::move(result)}};
    }
    auto ids = login_detail::saved_ids(env);
    if (!ids)
        return std::unexpected(ids.error());
    if (ids->empty())
        return std::unexpected(Error{
            ErrorCode::config_error,
            error_message::login::login_required,
            {},
            {},
            "login",
            RecoveryAction::login
        });

    std::vector<AccountSync> results;
    bool all_signed_out = true;
    for (const auto& id : *ids) {
        auto profile = login_detail::saved_profile(env, id);
        if (!profile || !login_detail::signed_out(*profile))
            all_signed_out = false;
        if (!profile) {
            results.push_back({id, std::unexpected(profile.error())});
        } else if (profile->contains("MAILAI_PAUSED") || login_detail::signed_out(*profile)) {
            results.push_back({id, SyncSummary{}, true});
        } else {
            results.push_back({id, sync_one(env, credentials, options, id)});
        }
        auto& result = results.back();
        if (!result.outcome)
            result.outcome.error().account_id = id;
    }
    if (all_signed_out)
        return std::unexpected(Error{
            ErrorCode::auth_error, errors::signed_out, {}, {}, "login", RecoveryAction::login
        });
    return results;
}

Status diagnose(const Environment& env,
    const CredentialStore& credentials,
    const AccountId& id,
    AccountStore* accounts) {
    auto config = login_detail::resolve_sync_settings(env, credentials, id);
    if (!config)
        return std::unexpected(config.error());
    if (!settings::valid_email(config->account.address) || !settings::valid_host(config->imap.host))
        return config_error(error_message::login::invalid_login, id);
    if (config->imap.ca_file) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(*config->imap.ca_file, ec) ||
            ::access(config->imap.ca_file->c_str(), R_OK) != 0)
            return config_error(errors::invalid_ca, id);
    }
    if (!config->credential_provider) {
        const auto* password = std::getenv(config->imap.credential_env.c_str());
        if (!password || !*password)
            return config_error(errors::missing_password + config->imap.credential_env, id);
    }
    if (accounts)
        return accounts->check_account_identity(config->account, config->imap);
    return {};
}

Result<AccountStatuses> inspect(const Environment& env,
    const CredentialStore& credentials,
    const AccountSelection& selected,
    bool doctor) {
    auto directory = login_detail::resolve_cache_directory(env);
    if (!directory)
        return std::unexpected(directory.error());
    if (doctor) {
        struct stat info{};
        if (::stat(directory->c_str(), &info) == 0) {
            if (!S_ISDIR(info.st_mode) || info.st_uid != ::geteuid() || (info.st_mode & 0022) ||
                ::access(directory->c_str(), W_OK | X_OK) != 0)
                return config_error(errors::bad_cache);
        } else if (errno != ENOENT)
            return config_error(errors::bad_cache);
    }
    auto reader = cache::open_reader(*directory);
    if (!reader)
        return std::unexpected(reader.error());
    AccountStatuses result;
    std::optional<AccountStore> accounts;
    if (*reader) {
        accounts.emplace(**reader);
        auto rows = accounts->account_statuses();
        if (!rows)
            return std::unexpected(rows.error());
        result = std::move(*rows);
    }
    if (login_detail::explicit_mailbox(env)) {
        result[login_detail::profile_id(env)].configured = true;
    } else {
        auto ids = login_detail::saved_ids(env);
        if (!ids)
            return std::unexpected(ids.error());
        for (const auto& id : *ids) {
            auto& entry = result[id];
            auto profile = login_detail::saved_profile(env, id);
            if (!profile) {
                entry.problem = profile.error();
                continue;
            }
            entry.configured = true;
            entry.paused = profile->contains("MAILAI_PAUSED");
            entry.signed_out = login_detail::signed_out(*profile);
        }
    }
    if (selected) {
        if (!result.contains(*selected))
            return unknown(*selected);
        std::erase_if(result, [&](const auto& row) { return row.first != *selected; });
    }
    if (doctor) {
        if (result.empty())
            return config_error(errors::unavailable);
        for (auto& [id, entry] : result) {
            if (entry.problem)
                continue;
            if (!entry.configured || entry.signed_out) {
                entry.problem =
                    config_error(entry.signed_out ? errors::signed_out : errors::unavailable, id)
                        .error();
                continue;
            }
            if (entry.paused)
                continue;
            auto status = diagnose(env, credentials, id, accounts ? &*accounts : nullptr);
            if (!status)
                entry.problem = status.error();
            else if (entry.auth_paused)
                entry.problem = Error{
                    ErrorCode::auth_error,
                    error_message::sync::auth_required,
                    id,
                    {},
                    "doctor",
                    RecoveryAction::resume_sync
                };
        }
    }
    return result;
}

}  // namespace

AccountOperations make_account_operations(const Environment& env,
    const CredentialStore& credentials,
    const login_detail::VerifyLogin& verify) {
    return {
        .defaults = [env](const AccountId& id) { return login_detail::login_defaults(env, id); },
        .login_env = [env, credentials, verify](const AccountId& id) -> Status {
            auto input = env;
            input["MAILAI_ACCOUNT_ID"] = id;
            if (!input.contains("MAILAI_ACCOUNT_NAME"))
                input["MAILAI_ACCOUNT_NAME"] = id;
            if (!input.contains("MAILAI_DATA_DIR")) {
                auto defaults = login_detail::login_defaults(env, id);
                if (!defaults)
                    return std::unexpected(defaults.error());
                input["MAILAI_DATA_DIR"] = defaults->at("MAILAI_DATA_DIR");
            }
            return login_detail::remember_login(env, input, {}, credentials, verify, true);
        },
        .logout =
            [env, credentials](
                const AccountId& id) { return login_detail::forget_login(env, credentials, id); },
        .pause = [env](const AccountId& id,
                     bool pause) { return login_detail::set_paused(env, id, pause); },
        .sync = [env, credentials](const AccountSelection& id,
                    SyncOptions options) { return sync_accounts(env, credentials, id, options); },
        .inspect = [env, credentials](const AccountSelection& id,
                       bool doctor) { return inspect(env, credentials, id, doctor); }
    };
}

}  // namespace mailai::account_detail
