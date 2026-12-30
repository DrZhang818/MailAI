# P0 第一步 · 附件导出验收记录

2026-12-27，macOS，AppleClang 21，GMime 3.2.15，SQLite 3.54.1。对应[实现计划](plan.md)和[路线图](../roadmap.md)。

## 复现

按 [README](../../../../README.md) 安装依赖。在仓库根目录运行以下命令。附件专项可在禁止网络的沙箱中运行，全量回归中的虚构 IMAP 服务需要本机回环端口。

```sh
prefix="$(brew --prefix libffi);$(brew --prefix sqlite);$(brew --prefix curl);$(brew --prefix libxml2);$(brew --prefix)"
cmake -S . -B build/p0 -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_OSX_DEPLOYMENT_TARGET="$(sw_vers -productVersion)" "-DCMAKE_PREFIX_PATH=$prefix"
cmake --build build/p0 -j 5
python3 tests/attachment_test.py build/p0/mail_assistant -v
ctest --test-dir build/p0 --output-on-failure -j 3

cmake -S . -B build/p0-sanitizers -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_OSX_DEPLOYMENT_TARGET="$(sw_vers -productVersion)" "-DCMAKE_PREFIX_PATH=$prefix" \
  "-DCMAKE_CXX_FLAGS=-fsanitize=address,undefined -fno-omit-frame-pointer"
cmake --build build/p0-sanitizers --target mail_assistant mime_test -j 5
ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
  ctest --test-dir build/p0-sanitizers -R '^(attachment|mime)$' --output-on-failure
```

## 样本与结果

[附件集成测试](../../../../tests/attachment_test.py) 在临时目录中使用版本 1 的数据库结构，向 CLI 只传递 PATH、临时 HOME 和 MAILAI_DATA_DIR。虚构邮件 #42 包含一张内嵌图片、两层 multipart、两个名为 `附件.bin` 的四字节附件和一个无名附件。

| 验收项 | 实测结果 |
| --- | --- |
| 离线查看与导出 | 列表跳过内嵌图片。第 1、2 项分别导出 `00 FF 41 0A` 和 `42 00 FF 21`。第 3 项保存为 `attachment-3.bin`，内容为 `xyz`。另测空附件成功。 |
| 缓存兼容 | 读版本 1 后数据库文件逐字节不变，没有迁移备份。另一个样本先执行离线重解析，由应用生成版本 2 的附件记录，再导出第 2 项，原文和本地 ID 保持不变。 |
| 拒绝错误定位 | 序号缺口、名称、类型、大小、记录数量不符均失败。截断的 MIME、损坏的 Base64、Quoted-Printable 和未知编码均未落盘。 |
| 输出文件保护 | 拒绝路径型文件名、末级符号链接目录、目标文件符号链接和重名。双进程同时保存只有一个成功。限制文件大小为 2 字节模拟短写，失败后目录为空。 |
| 回归 | 附件专项 14/14，全量 Debug CTest 29/29，ASan 和 UBSan 下 MIME 与附件 2/2。README 使用的 `build/debug` 也已重新构建并通过附件专项。 |

## 限制

仅使用虚构邮件，尚未在 Linux 或真实邮箱样本上验证。输出目录须已存在并支持硬链接。缓存未记录内容摘要，若原文发生仍可合法解码且保持名称、类型和大小不变的替换，仅靠现有元数据无法识别。后续的附件检索已纳入 [P0 总体验收](../p0-daily-mail/progress.md)。
