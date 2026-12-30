# P0 验收记录 · 日常邮件与附件

2026-12-27，在 macOS 上用 AppleClang 21、SQLite 3.54.1、GMime 3.2.15 和本机虚构 TLS 邮箱验证。[实现计划](plan.md) · [附件导出专项](../p0-attachments/progress.md) · [使用说明](../../../../README.md)

## 复现

先按 README 配置 `build/debug`，在项目根目录运行。全量回归需要允许测试进程绑定本机回环端口。以下命令仅使用虚构邮件，测试在临时 HOME 和独立缓存中执行。

```sh
cmake --build build/debug -j 4
ctest --test-dir build/debug --output-on-failure -j 3
cmake --install build/debug --prefix "$PWD/build/p0-install"
build/p0-install/bin/mailai --demo find --account qq
python3 tests/search_test.py build/p0-install/bin/mailai
python3 tests/attachment_test.py build/p0-install/bin/mailai
ctest --test-dir build/debug -R '^(accounts|install_cli|login_service)$' --output-on-failure
```

## 实测

| 项目 | 样本与结果 |
| --- | --- |
| 附件检索与保存 | [附件测试](../../../../tests/attachment_test.py) 14/14。嵌套的同名附件按编号保存，字节相符。旧库保持不变，重名、路径越界、损坏、短写和并发争写均有覆盖。 |
| 组合搜索 | [查询测试](../../../../tests/search_test.py) 5/5。版本 1 数据库中两个账号同名，5 封邮件含不同类型和大小的附件。中文、英文大小写、字面量 % 和 _、日期边界及排序分页均通过。名称与类型分别落在两个附件时不会误匹配。 |
| 账号隔离 | [双邮箱联调](../../../../tests/accounts_test.py) 通过。两台本机 TLS 服务器使用相同 UID 和 UIDVALIDITY。school 密码错误时 qq 成功收信，退出码 3。school 在重试后恢复。暂停或退出 qq 后，批量同步未再连接 qq。两个账号保留独立本地 ID 和成功时间。指定 qq 重解析只修复该账号。 |
| 登录与凭据 | [登录服务测试](../../../../tests/login_service_test.cpp) 通过。用内存凭据存储验证同一服务器和用户名下的独立保存、取回和退出。交互测试检查 QQ 登录选项、共享目录和凭据脱敏。 |
| 安装与诊断 | [安装测试](../../../../tests/install_test.py) 同时运行安装后的 mailai、mail_assistant 和原构建目录命令。doctor 识别缺失的密码变量和认证暂停，未连接服务器。status 在旧缓存中正确显示 school 的 1 个失败任务和 14000 字节原文。 |
| 全量回归 | 最终 Debug CTest 32/32。早期新增的交互登录测试误将标准错误上的正常密码提示判为失败，已改为检查提示出现且凭据不外泄。 |

## 内存检查

按[附件导出专项](../p0-attachments/progress.md)中的配置生成 `build/p0-sanitizers` 后运行以下命令。ASan 和 UBSan 下的 26 项离线测试全部通过。6 项回环网络测试已计入 Debug 全量回归。

```sh
cmake --build build/p0-sanitizers -j 4
ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
  ctest --test-dir build/p0-sanitizers --output-on-failure -j 2 \
  -E '^(imap_fixture|imap_fetch|imap_connection|imap_retry|accounts|cli_integration)$'
```

## 口径与限制

- 日期按 UTC 零点解析，时间范围含起点、不含终点。显示采用本地时区。状态中的失败数统计有错误记录的待处理邮件，认证暂停另列。缓存占用为各账号原始 MIME 字节总数。
- 现有缓存没有结构化收件人和已读标记，按路线图留待接入对应数据后再增加这些筛选条件。
- 使用临时测试服务器和模拟钥匙串，未访问个人邮箱、实际系统钥匙串或 Linux 主机。未验证真实学校和 QQ 邮箱的客户端授权流程。
