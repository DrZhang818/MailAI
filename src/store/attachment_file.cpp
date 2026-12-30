#include "attachment_file.h"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <random>

#include "mailai/error_message.h"
#include "util/secure_fs.h"

namespace mailai {
namespace {

namespace errors = error_message::attachment;

std::unexpected<Error> failure(const char* message, ErrorCode code = ErrorCode::storage_error) {
    return std::unexpected(Error{code, message, {}, {}, "attachment.write"});
}

bool safe_filename(std::string_view name) {
    return !name.empty() && name != "." && name != ".." &&
           name.find_first_of("/\\:") == name.npos &&
           std::ranges::none_of(name, [](unsigned char c) { return c < 32 || c == 127; });
}

}  // namespace

Status write_attachment_file(
    const std::filesystem::path& directory, const std::string& name, std::string_view bytes) {
    if (!safe_filename(name))
        return failure(errors::unsafe_name, ErrorCode::invalid_argument);

    auto dir = secure_fs::open_directory(directory, secure_fs::FollowLink::no);
    if (!dir)
        return failure(errors::directory_failed);
    const int fd = dir->get();
    std::random_device random;
    const auto temp = ".mailai.tmp." + std::to_string(random()) + "." + std::to_string(random());
    auto file = secure_fs::open_at(fd, temp, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (!file)
        return failure(errors::write_failed);

    // 所有目录操作都基于同一描述符。linkat 仅在目标不存在时原子发布完整文件。
    const char* error = nullptr;
    if (!secure_fs::write_all(file->get(), bytes) || ::fsync(file->get()) != 0 ||
        file->close() != 0) {
        error = errors::write_failed;
    } else if (::linkat(fd, temp.c_str(), fd, name.c_str(), 0) != 0) {
        error = errno == EEXIST ? errors::exists : errors::write_failed;
    }
    if (::unlinkat(fd, temp.c_str(), 0) != 0)
        return failure(errors::cleanup_failed);
    if (error)
        return failure(error);
    return {};
}

}  // namespace mailai
