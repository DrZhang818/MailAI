#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mailai/model.h"

namespace mailai {

struct ParsedMail {
    std::string sender;
    std::string subject;
    std::string body;
    std::string message_id;
    std::string in_reply_to;
    std::string references;
    std::vector<AttachmentInfo> attachments;
};

// ordinal 从 0 开始。核对缓存中的完整序列，只返回指定附件的解码字节。
Result<std::string> extract_attachment(
    std::string_view raw, std::span<const AttachmentInfo> cached, std::size_t ordinal);

Result<ParsedMail> parse_message(std::string_view raw);
Result<std::vector<BodyBlock>> parse_body_blocks(std::string_view raw);

}  // namespace mailai
