#pragma once

#include <functional>
#include <iosfwd>
#include <string>

#include "mailai/operations.h"

namespace mailai::cli {

struct LoginInput {
    std::function<bool(std::string&)> read_line;
    std::function<bool(std::string&)> read_password;
};

LoginInput terminal_login_input();

int execute_login(const LoginDefaults& login_defaults,
    const Login& login,
    std::ostream& out,
    std::ostream& err,
    const LoginInput& input,
    bool advanced = false);
int execute_logout(const Logout& logout, std::ostream& out, std::ostream& err);

}  // namespace mailai::cli
