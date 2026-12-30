#include "login_service.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "config/mailbox_settings.h"
#include "mailai/account_store.h"
#include "mailai/data_dir_lock.h"
#include "mailai/error_message.h"
#include "mailai/login_profile.h"
#include "store/cache.h"

namespace mailai::login_detail {
namespace {

namespace errors = error_message::login;

std::unexpected<Error> login_error(
    ErrorCode code, std::string_view message, RecoveryAction recovery = RecoveryAction::none) {
    return std::unexpected(Error{code, std::string{message}, {}, {}, "login", recovery});
}

bool set_value(const Environment& env, const char* name) {
    const auto it = env.find(name);
    return it != env.end() && !it->second.empty();
}

bool has_profile_location(const Environment& env) {
    if (const auto it = env.find("XDG_CONFIG_HOME");
        it != env.end() && std::filesystem::path{it->second}.is_absolute())
        return true;
    return set_value(env, "HOME");
}

void copy_setting(Environment& target, const Environment& source, const char* name) {
    if (const auto it = source.find(name); it != source.end() && !it->second.empty())
        target[name] = it->second;
}

// 钥匙串分键同时绑定配置位置和服务器身份，避免将保存的密码用于不同服务器。
std::string credential_key(
    const std::filesystem::path& directory, const RuntimeConfig& config, std::string_view slot) {
    std::string key;
    const auto append = [&](std::string_view part) {
        key += std::to_string(part.size());
        key += ':';
        key += part;
    };
    append(directory.lexically_normal().string());
    append(config.account.address);
    append(config.imap.host);
    append(config.imap.username);
    append(std::to_string(config.imap.port));
    append(tls_mode_name(config.imap.tls_mode));
    // 旧账号沿用原钥匙串键，新增账号即使使用同一服务器身份也相互独立。
    if (!slot.empty())
        append(slot);
    return key;
}

Environment profile_from(const RuntimeConfig& config) {
    Environment profile{
        {"MAILAI_EMAIL", config.account.address},
        {"MAILAI_IMAP_HOST", config.imap.host},
        {"MAILAI_IMAP_USER", config.imap.username},
        {"MAILAI_ACCOUNT_ID", config.account.id},
        {"MAILAI_ACCOUNT_NAME", config.account.display_name},
        {"MAILAI_IMAP_TLS", std::string{tls_mode_name(config.imap.tls_mode)}},
        {"MAILAI_IMAP_PORT", std::to_string(config.imap.port)},
        {"MAILAI_DATA_DIR", config.data_dir.string()}
    };
    if (config.imap.ca_file)
        profile.emplace("MAILAI_IMAP_CA_FILE", config.imap.ca_file->string());
    return profile;
}

bool valid_profile_values(const Environment& profile) {
    for (const auto& [name, value] : profile)
        if (value.empty() || !settings::valid_profile_value(value))
            return false;
    return true;
}

Result<std::filesystem::path> canonical_profile_directory(const Environment& env) {
    auto directory = resolve_login_profile_dir(env);
    if (!directory)
        return std::unexpected(directory.error());
    std::error_code error;
    auto canonical = std::filesystem::canonical(*directory, error);
    if (error)
        return login_error(ErrorCode::config_error, errors::canonical_profile_failed);
    return canonical;
}

Status validate_cache_destination(const RuntimeConfig& config) {
    std::error_code error;
    const auto directory = std::filesystem::status(config.data_dir, error);
    if (error == std::errc::no_such_file_or_directory)
        return {};
    if (error || !std::filesystem::is_directory(directory))
        return login_error(ErrorCode::config_error, errors::invalid_cache_directory);
    auto reader = cache::open_reader(config.data_dir);
    if (!reader)
        return std::unexpected(reader.error());
    if (!*reader)
        return {};
    AccountStore accounts{**reader};
    return accounts.check_account_identity(config.account, config.imap);
}

Result<std::optional<Environment>> remembered_profile(const Environment& env) {
    if (!has_profile_location(env))
        return std::optional<Environment>{};
    return load_login_profile(env);
}

Result<std::string> previous_key(const std::filesystem::path& directory,
    const std::optional<Environment>& profile,
    std::string_view slot) {
    if (!profile || profile->contains("MAILAI_LOGIN_MODE"))
        return std::string{};
    auto parsed = parse_sync_config(*profile);
    if (!parsed)
        return std::unexpected(parsed.error());
    return credential_key(directory, *parsed, slot);
}

std::unexpected<Error> unknown(const AccountId& id) {
    return std::unexpected(Error{
        ErrorCode::unknown_account, error_message::common::unknown_account, id, {}, "account"
    });
}

std::string password_variable(const AccountId& id) {
    std::string name = "MAILAI_";
    for (char c : id) name += c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : c;
    return name + "_PASSWORD";
}

struct Selection {
    std::string slot;
    std::optional<Environment> profile;
};

Result<Selection> select_profile(const Environment& env, const AccountSelection& id) {
    auto first = remembered_profile(env);
    if (!first)
        return std::unexpected(first.error());
    if (!id || !*first || profile_id(**first) == *id)
        return Selection{{}, std::move(*first)};
    auto extra = load_login_profile(env, *id);
    if (!extra)
        return std::unexpected(extra.error());
    if (*extra && (**extra).at("MAILAI_DATA_DIR") != (**first).at("MAILAI_DATA_DIR"))
        return login_error(ErrorCode::config_error, error_message::accounts::shared_directory);
    return Selection{*id, std::move(*extra)};
}

}  // namespace

bool explicit_mailbox(const Environment& env) {
    for (const auto* name : settings::identity_settings)
        if (env.contains(name))
            return true;
    return false;
}

AccountId profile_id(const Environment& profile) {
    return set_value(profile, "MAILAI_ACCOUNT_ID") ? profile.at("MAILAI_ACCOUNT_ID") : "school";
}

bool signed_out(const Environment& profile) {
    return profile.contains("MAILAI_LOGIN_MODE") && profile.at("MAILAI_LOGIN_MODE") == "signed_out";
}

Result<std::vector<AccountId>> saved_ids(const Environment& env) {
    auto first = remembered_profile(env);
    if (!first)
        return std::unexpected(first.error());
    if (!*first)
        return std::vector<AccountId>{};
    auto ids = additional_profile_ids(env);
    if (!ids)
        return std::unexpected(ids.error());
    const auto primary = profile_id(**first);
    if (std::ranges::find(*ids, primary) != ids->end())
        return login_error(ErrorCode::config_error, error_message::profile::malformed);
    ids->insert(ids->begin(), primary);
    return ids;
}

Result<Environment> saved_profile(const Environment& env, const AccountId& id) {
    auto selection = select_profile(env, id);
    if (!selection)
        return std::unexpected(selection.error());
    if (!selection->profile)
        return unknown(id);
    return std::move(*selection->profile);
}

Result<Environment> login_defaults(const Environment& env, const AccountSelection& id) {
    auto selected = select_profile(env, id);
    if (!selected)
        return std::unexpected(selected.error());
    auto primary = remembered_profile(env);
    if (!primary)
        return std::unexpected(primary.error());
    auto& saved = selected->profile;
    Environment defaults = saved.value_or(Environment{});
    if (*primary)
        copy_setting(defaults, **primary, "MAILAI_DATA_DIR");
    // 显式身份发生变化时，不把旧服务器或旧用户名作为新邮箱的默认值。
    bool changed = false;
    for (const auto* name : settings::identity_settings) {
        if (set_value(env, name) && set_value(defaults, name) && env.at(name) != defaults.at(name))
            changed = true;
    }
    if (changed) {
        for (const auto* name : settings::profile_fields)
            if (std::string_view{name} != "MAILAI_DATA_DIR")
                defaults.erase(name);
    }
    for (const auto* name : settings::profile_fields) copy_setting(defaults, env, name);
    for (const auto* name : {"HOME", "XDG_DATA_HOME", "XDG_CONFIG_HOME"})
        copy_setting(defaults, env, name);

    if (id) {
        defaults["MAILAI_ACCOUNT_ID"] = *id;
        if (!set_value(defaults, "MAILAI_ACCOUNT_NAME"))
            defaults["MAILAI_ACCOUNT_NAME"] = *id;
    }
    auto data_dir = resolve_data_dir(defaults);
    if (!data_dir)
        return std::unexpected(data_dir.error());
    defaults["MAILAI_DATA_DIR"] = data_dir->string();
    return defaults;
}

Result<std::filesystem::path> resolve_cache_directory(const Environment& env) {
    if (set_value(env, "MAILAI_DATA_DIR") || explicit_mailbox(env))
        return resolve_data_dir(env);
    auto saved = remembered_profile(env);
    if (!saved)
        return std::unexpected(saved.error());
    if (*saved)
        return resolve_data_dir(**saved);
    return resolve_data_dir(env);
}

Result<RuntimeConfig> resolve_sync_settings(
    const Environment& env, const CredentialStore& credentials, const AccountSelection& id) {
    // 显式配置不与持久化凭据混用。
    if (explicit_mailbox(env)) {
        auto config = parse_sync_config(env);
        if (config && id && *id != config->account.id)
            return unknown(*id);
        return config;
    }
    auto saved = remembered_profile(env);
    if (!saved)
        return std::unexpected(saved.error());
    if (!*saved) {
        if (id)
            return unknown(*id);
        return login_error(ErrorCode::config_error, errors::login_required, RecoveryAction::login);
    }
    auto directory = canonical_profile_directory(env);
    if (!directory)
        return std::unexpected(directory.error());
    auto lock = DataDirLock::acquire(*directory);
    if (!lock)
        return std::unexpected(lock.error());
    auto selected = select_profile(env, id);
    if (!selected)
        return std::unexpected(selected.error());
    if (!selected->profile)
        return unknown(id.value_or(""));
    const auto& profile = *selected->profile;
    if (signed_out(profile))
        return login_error(
            ErrorCode::auth_error, error_message::accounts::signed_out, RecoveryAction::login);
    if (profile.contains("MAILAI_PAUSED"))
        return login_error(ErrorCode::config_error, error_message::accounts::paused);
    auto config = parse_sync_config(profile);
    if (!config)
        return std::unexpected(config.error());
    if (set_value(env, "MAILAI_DATA_DIR"))
        config->data_dir = std::filesystem::path{env.at("MAILAI_DATA_DIR")};
    if (profile.contains("MAILAI_LOGIN_MODE")) {
        config->imap.credential_env = password_variable(config->account.id);
        return config;
    }
    if (!credentials.read)
        return login_error(ErrorCode::config_error, errors::invalid_service);
    auto password = credentials.read(credential_key(*directory, *config, selected->slot));
    if (!password)
        return std::unexpected(password.error());
    if (!*password || (**password).empty() || (**password).find('\0') != std::string::npos)
        return login_error(ErrorCode::auth_error,
            error_message::keychain::missing_password,
            RecoveryAction::login);
    config->credential_provider = [password = std::move(**password)] { return password; };
    return config;
}

Status remember_login(const Environment& env,
    const Environment& input,
    std::string_view password,
    const CredentialStore& credentials,
    const VerifyLogin& verify,
    bool environment_login) {
    if ((!environment_login && (!credentials.read || !credentials.write || !credentials.erase)) ||
        !verify)
        return login_error(ErrorCode::config_error, errors::invalid_service);
    if (!environment_login && (password.empty() || password.find('\0') != std::string_view::npos))
        return login_error(ErrorCode::invalid_argument, errors::invalid_login);

    Environment input_settings;
    for (const auto* name : settings::profile_fields) copy_setting(input_settings, input, name);
    for (const auto* name : {"HOME", "XDG_DATA_HOME"}) copy_setting(input_settings, env, name);
    auto config = parse_sync_config(input_settings);
    if (!config)
        return std::unexpected(config.error());
    if (!settings::valid_email(config->account.address) || !settings::valid_host(config->imap.host))
        return login_error(ErrorCode::invalid_argument, errors::invalid_login);

    std::error_code error;
    config->data_dir = std::filesystem::absolute(config->data_dir, error).lexically_normal();
    if (error)
        return login_error(ErrorCode::config_error, errors::absolute_data_dir_failed);
    if (config->imap.ca_file) {
        *config->imap.ca_file =
            std::filesystem::absolute(*config->imap.ca_file, error).lexically_normal();
        if (error)
            return login_error(ErrorCode::config_error, errors::absolute_ca_failed);
    }
    if (auto compatible = validate_cache_destination(*config); !compatible)
        return compatible;
    auto profile = profile_from(*config);
    if (environment_login) {
        if (!valid_account_id(config->account.id))
            return login_error(ErrorCode::invalid_argument, error_message::accounts::invalid_id);
        config->imap.credential_env = password_variable(config->account.id);
        profile["MAILAI_LOGIN_MODE"] = "environment";
    }
    if (!valid_profile_values(profile))
        return login_error(ErrorCode::invalid_argument, errors::invalid_login);
    auto directory = resolve_login_profile_dir(env);
    if (!directory)
        return std::unexpected(directory.error());

    // 登录仅验证认证与收件箱访问，不下载或修改邮件。
    if (!environment_login)
        config->credential_provider = [password] { return std::string{password}; };
    if (auto verified = verify(*config); !verified)
        return std::unexpected(verified.error());

    if (auto ready = ensure_login_profile_dir(env); !ready)
        return ready;
    directory = canonical_profile_directory(env);
    if (!directory)
        return std::unexpected(directory.error());
    auto lock = DataDirLock::acquire(*directory);
    if (!lock)
        return std::unexpected(lock.error());
    auto first = load_login_profile(env);
    if (!first)
        return std::unexpected(first.error());
    auto selected = select_profile(env, config->account.id);
    if (!selected)
        return std::unexpected(selected.error());
    const auto& slot = selected->slot;
    const auto& old = selected->profile;
    if (*first && (**first).at("MAILAI_DATA_DIR") != config->data_dir.string()) {
        auto others = additional_profile_ids(env);
        if (!others)
            return std::unexpected(others.error());
        if (!slot.empty() || !others->empty())
            return login_error(ErrorCode::config_error, error_message::accounts::shared_directory);
    }
    if (old && !signed_out(*old) && old->contains("MAILAI_LOGIN_MODE") != environment_login)
        return login_error(ErrorCode::config_error, error_message::accounts::mode_conflict);
    if (old && old->contains("MAILAI_PAUSED"))
        profile["MAILAI_PAUSED"] = "1";
    if (environment_login)
        return save_login_profile(env, profile, slot);
    auto old_key = previous_key(*directory, old, slot);
    if (!old_key)
        return std::unexpected(old_key.error());
    const auto new_key = credential_key(*directory, *config, slot);
    std::optional<std::string> old_password;
    if (!old_key->empty()) {
        auto loaded = credentials.read(*old_key);
        if (!loaded)
            return std::unexpected(loaded.error());
        old_password = std::move(*loaded);
    }
    if (auto stored = credentials.write(new_key, password); !stored)
        return stored;
    const bool changed_key = *old_key != new_key;
    if (changed_key && old_password) {
        if (auto removed = credentials.erase(*old_key); !removed) {
            if (auto rolled_back = credentials.erase(new_key); !rolled_back)
                return login_error(ErrorCode::storage_error, errors::rollback_failed);
            return removed;
        }
    }
    if (auto saved = save_login_profile(env, profile, slot); !saved) {
        // 配置原子替换失败时恢复原凭据，并清除尚未提交的新身份。
        bool restored = true;
        if (changed_key || !old_password)
            restored = credentials.erase(new_key).has_value();
        if (old_password)
            restored = credentials.write(*old_key, *old_password).has_value() && restored;
        if (!restored)
            return login_error(ErrorCode::storage_error, errors::rollback_failed);
        return saved;
    }
    return {};
}

Status forget_login(
    const Environment& env, const CredentialStore& credentials, const AccountSelection& id) {
    auto saved = remembered_profile(env);
    if (!saved)
        return std::unexpected(saved.error());
    if (!*saved) {
        if (id)
            return unknown(*id);
        return {};
    }
    auto directory = canonical_profile_directory(env);
    if (!directory)
        return std::unexpected(directory.error());
    auto lock = DataDirLock::acquire(*directory);
    if (!lock)
        return std::unexpected(lock.error());
    auto selected = select_profile(env, id);
    if (!selected)
        return std::unexpected(selected.error());
    if (!selected->profile)
        return unknown(id.value_or(""));
    auto& profile = *selected->profile;
    if (signed_out(profile))
        return {};
    if (!profile.contains("MAILAI_LOGIN_MODE")) {
        if (!credentials.erase)
            return login_error(ErrorCode::config_error, errors::invalid_service);
        auto key = previous_key(*directory, selected->profile, selected->slot);
        if (!key)
            return std::unexpected(key.error());
        if (auto erased = credentials.erase(*key); !erased)
            return erased;
    }
    profile["MAILAI_LOGIN_MODE"] = "signed_out";
    return save_login_profile(env, profile, selected->slot);
}

Status set_paused(const Environment& env, const AccountId& id, bool paused) {
    auto saved = saved_profile(env, id);
    if (!saved)
        return std::unexpected(saved.error());
    auto directory = canonical_profile_directory(env);
    if (!directory)
        return std::unexpected(directory.error());
    auto lock = DataDirLock::acquire(*directory);
    if (!lock)
        return std::unexpected(lock.error());
    auto selected = select_profile(env, id);
    if (!selected)
        return std::unexpected(selected.error());
    if (!selected->profile)
        return unknown(id);
    auto& profile = *selected->profile;
    if (paused)
        profile["MAILAI_PAUSED"] = "1";
    else
        profile.erase("MAILAI_PAUSED");
    return save_login_profile(env, profile, selected->slot);
}

}  // namespace mailai::login_detail
