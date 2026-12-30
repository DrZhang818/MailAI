#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#include "mailai/model.h"

namespace mailai {

Status write_attachment_file(
    const std::filesystem::path& directory, const std::string& name, std::string_view bytes);

}  // namespace mailai
