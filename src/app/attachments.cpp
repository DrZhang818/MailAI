#include "attachments.h"

#include <utility>

#include "mailai/error_message.h"
#include "mailai/mime.h"

namespace mailai {

std::string attachment_filename(const AttachmentInfo& info, std::size_t part) {
    return info.name.empty() ? "attachment-" + std::to_string(part) + ".bin" : info.name;
}

namespace attachment_detail {

SaveAttachment make_save_attachment(ReadAttachments read, WriteAttachment write) {
    return [read = std::move(read), write = std::move(write)](MailId id,
               std::size_t part,
               const std::filesystem::path& directory) -> Result<std::filesystem::path> {
        const auto missing = std::unexpected(Error{
            ErrorCode::invalid_argument,
            error_message::attachment::missing_part,
            {},
            id,
            "attachment.save"
        });
        if (part == 0)
            return missing;
        auto snapshot = read(id, AttachmentRead::with_raw);
        if (!snapshot)
            return std::unexpected(snapshot.error());
        if (part > snapshot->items.size())
            return missing;

        const auto ordinal = part - 1;
        auto bytes = extract_attachment(snapshot->raw, snapshot->items, ordinal);
        if (!bytes) {
            bytes.error().mail_id = id;
            return std::unexpected(bytes.error());
        }
        const auto name = attachment_filename(snapshot->items[ordinal], part);
        auto saved = write(directory, name, *bytes);
        if (!saved) {
            saved.error().mail_id = id;
            return std::unexpected(saved.error());
        }
        return directory / name;
    };
}

}  // namespace attachment_detail
}  // namespace mailai
