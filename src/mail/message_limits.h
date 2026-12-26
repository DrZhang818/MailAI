#pragma once

#include <cstddef>

namespace mailai {

// 下载和本地 MIME 解析接受相同大小的原文。
inline constexpr std::size_t max_raw_bytes = 20 * 1024 * 1024;

}  // namespace mailai
