#include "attachment_encoding.h"

#include <string>
#include <string_view>

namespace mailai::mime_detail {
namespace {

bool valid_base64(std::string_view data) {
    std::size_t digits = 0, padding = 0;
    for (const unsigned char c : data) {
        if (c == '\r' || c == '\n' || c == ' ' || c == '\t')
            continue;
        if (c == '=') {
            if (++padding > 2)
                return false;
        } else {
            if (padding || !(g_ascii_isalnum(c) || c == '+' || c == '/'))
                return false;
            ++digits;
        }
    }
    return (digits + padding) % 4 == 0;
}

bool valid_quoted_printable(std::string_view data) {
    while (true) {
        const auto pos = data.find('=');
        if (pos == data.npos)
            return true;
        data.remove_prefix(pos + 1);
        if (data.starts_with("\n")) {
            data.remove_prefix(1);
        } else if (data.starts_with("\r\n") ||
                   (data.size() >= 2 && g_ascii_isxdigit(data[0]) && g_ascii_isxdigit(data[1]))) {
            data.remove_prefix(2);
        } else {
            return false;
        }
    }
}

}  // namespace

bool valid_attachment_encoding(GMimePart* part) {
    auto* content = g_mime_part_get_content(part);
    if (!content)
        return false;
    const auto encoding = g_mime_data_wrapper_get_encoding(content);
    switch (encoding) {
        case GMIME_CONTENT_ENCODING_DEFAULT:
            return !g_mime_object_get_header(GMIME_OBJECT(part), "Content-Transfer-Encoding");
        case GMIME_CONTENT_ENCODING_7BIT:
        case GMIME_CONTENT_ENCODING_8BIT:
        case GMIME_CONTENT_ENCODING_BINARY:
            return true;
        case GMIME_CONTENT_ENCODING_BASE64:
        case GMIME_CONTENT_ENCODING_QUOTEDPRINTABLE:
            break;
        default:
            return false;
    }

    // 只读取选中部件的编码区间，复位后仍交给原来的 GMime 解码流程。
    auto* stream = g_mime_data_wrapper_get_stream(content);
    if (!stream || g_mime_stream_reset(stream) < 0)
        return false;
    const auto length = g_mime_stream_length(stream);
    if (length < 0)
        return false;
    std::string data(static_cast<std::size_t>(length), '\0');
    std::size_t offset = 0;
    while (offset < data.size()) {
        const auto count = g_mime_stream_read(stream, data.data() + offset, data.size() - offset);
        if (count <= 0)
            return false;
        offset += count;
    }
    if (g_mime_stream_reset(stream) < 0)
        return false;
    return encoding == GMIME_CONTENT_ENCODING_BASE64 ? valid_base64(data)
                                                     : valid_quoted_printable(data);
}

}  // namespace mailai::mime_detail
