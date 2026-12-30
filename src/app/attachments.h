#pragma once

#include "mailai/operations.h"

namespace mailai::attachment_detail {

using ReadAttachments = std::function<Result<AttachmentSnapshot>(MailId, AttachmentRead)>;
using WriteAttachment =
    std::function<Status(const std::filesystem::path&, const std::string&, std::string_view)>;

SaveAttachment make_save_attachment(ReadAttachments read, WriteAttachment write);

}  // namespace mailai::attachment_detail
