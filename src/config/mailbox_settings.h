#pragma once

#include <algorithm>
#include <array>
#include <string_view>

namespace mailai::settings {

// 显式邮箱身份与可持久化字段。凭据和凭据引用都不能写入登录文件。
inline constexpr std::array identity_settings{
    "MAILAI_EMAIL", "MAILAI_IMAP_HOST", "MAILAI_IMAP_USER"
};

inline constexpr std::array profile_fields{
    "MAILAI_EMAIL",
    "MAILAI_IMAP_HOST",
    "MAILAI_IMAP_USER",
    "MAILAI_ACCOUNT_ID",
    "MAILAI_ACCOUNT_NAME",
    "MAILAI_IMAP_TLS",
    "MAILAI_IMAP_PORT",
    "MAILAI_IMAP_CA_FILE",
    "MAILAI_DATA_DIR"
};

inline bool has_whitespace_or_control(std::string_view value) {
    return std::ranges::any_of(value, [](unsigned char c) { return c <= 0x20 || c == 0x7f; });
}

inline bool valid_email(std::string_view email) {
    const auto at = email.find('@');
    return at != std::string_view::npos && at > 0 && at + 1 < email.size() &&
           email.find('@', at + 1) == std::string_view::npos && !has_whitespace_or_control(email);
}

inline bool valid_host(std::string_view host) {
    return !host.empty() && !has_whitespace_or_control(host) &&
           host.find_first_of("/\\@?#") == std::string_view::npos;
}

inline bool valid_profile_value(std::string_view value) {
    constexpr std::string_view invalid_bytes{"\r\n\0", 3};
    return value.find_first_of(invalid_bytes) == std::string_view::npos;
}

}  // namespace mailai::settings
