#pragma once

#include <gmime/gmime.h>

namespace mailai::mime_detail {

// GMime 对损坏的传输编码会尽量恢复。导出时要求选中的部件能完整解码。
bool valid_attachment_encoding(GMimePart* part);

}  // namespace mailai::mime_detail
