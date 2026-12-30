# MailAI 维护架构地图

更新于 2026-12-28 · 描述当前实现

这份文档是维护和修改代码时使用的项目地图，不是产品规格或设计愿景。
产品目标见[路线图](superpowers/plans/roadmap.md)，数据库演进见
[SQLite 生命周期设计](superpowers/specs/mail-ai-assistant-sqlite-lifecycle-design.md)，
整体设计见[邮件助手设计规格](superpowers/specs/mail-ai-assistant-design.md)。

## 如何使用这张地图

修改代码前先回答三个问题：

1. 用户行为属于哪条主流程？
2. 变化主要落在哪一层，哪些状态或不变量不能改变？
3. 哪些测试能证明行为没有被破坏？

不需要记住所有函数。能定位入口、说明流程、预判影响并选择验证方式，就足以安全地修改项目。

## 当前实现边界

MailAI 是一个本地优先的 C++23 命令行邮件助手。当前实现支持：

- 多账号登录、暂停、退出和状态诊断；
- 只读同步各账号的 `INBOX`，包括首次最近 20 封、增量同步、历史补收和失败重试；
- MIME 解析、纯文本和 HTML 正文提取、附件元数据保存；
- 在 SQLite 缓存中离线查询、展示邮件和保存附件。

当前不处理已发送文件夹、自定义文件夹或邮件写操作，也没有后台轮询、AI 分析、草稿和发送。
路线图中的后续能力应作为新的业务模块接入，不直接堆进现有同步或 CLI 模块。

## 模块地图

系统分为表现层、应用编排层、能力适配层和共享基础层。

| 层级 | 模块 | 主要位置 | 职责与边界 |
| --- | --- | --- | --- |
| 表现层 | CLI | `src/main.cpp`、`src/cli/` | 解析参数、路由命令、提示输入、格式化输出和设置退出码。业务动作委托给 `MailOperations`，不直接实现同步或 SQL。 |
| 编排层 | 操作契约与组合根 | `include/mailai/operations.h`、`src/app/composition.cpp` | 定义 `MailOperations` 与 `AccountOperations`，创建凭据读取器和具体操作，并把邮件来源与存储装配到同一组入口。构造操作时不访问文件或网络。 |
| 编排层 | 邮件读取来源 | `src/app/mail_catalog.h`、`demo_catalog.cpp`、`cache_catalog.cpp` | 用统一的 `MailCatalog(list/find)` 契约隔离缓存和演示数据。缓存来源负责只读数据库生命周期、正文恢复和附件读取；演示来源提供固定虚构数据。 |
| 编排层 | 查信与搜索 | `src/app/inbox.cpp`、`src/store/sqlite_search.cpp` | 校验查询、按账号或条件筛选邮件和附件、排序分页。演示数据与 SQLite 缓存使用相同查询契约。 |
| 编排层 | 附件 | `src/app/attachments.cpp`、`src/mail/attachment_encoding.cpp`、`src/store/attachment_file.cpp` | 列出附件，并在核对缓存元数据与原始 MIME 后安全导出单个附件。 |
| 编排层 | 同步 | `src/app/sync.cpp`、`src/sync_policy.h`、`src/app/sync_source.h` | 协调发现、排程、下载、解析、保存、重试、补收和本地重解析。单封失败与整账号失败分开处理。 |
| 编排层 | 账号与登录 | `src/app/account_operations.cpp`、`src/app/login_service.cpp` | 解析账号选择，完成登录验证、配置保存、退出、暂停、多账号同步和状态诊断。 |
| 能力层 | IMAP 接入 | `src/mail/imap*` | 管理连接和重连，读取邮箱快照、UID、`INTERNALDATE` 和原始 MIME。所有访问保持只读。 |
| 能力层 | 邮件内容处理 | `src/mail/mime.cpp`、`html_extract.cpp`、`attachment_encoding.cpp` | 解析邮件、提取正文与表格、读取会话头、识别和提取附件。不访问数据库或用户界面。 |
| 能力层 | 配置与账号身份 | `src/config/`、`include/mailai/config.h`、`include/mailai/login_profile.h` | 解析环境配置、登录档案、IMAP 默认参数和凭据引用。密码值只存在 Keychain 或环境变量中。 |
| 能力层 | 数据库基础设施 `SqliteDatabase` | `src/store/sqlite_database.cpp`、`schema.cpp`、`backup.cpp`、`sqlite_utils.*` | 独占 SQLite 连接，处理打开模式、连接配置、WAL、结构校验、初始化、备份与迁移。 |
| 能力层 | 账号存储 `AccountStore` | `src/store/account_store.cpp`、`sqlite_status.cpp` | 保存账号、核对服务器身份，读取 `status` 和 `doctor` 所需的缓存统计。 |
| 能力层 | 离线读取 `MailReadStore` | `src/store/mail_read_store.cpp`、`sqlite_search.cpp`、`sqlite_rows.cpp` | 查询列表和单封邮件，读取附件、原文和解析失败的邮件 ID。 |
| 能力层 | 同步存储 `SyncStore` | `src/store/sync_store.cpp`、`sqlite_write.cpp` | 读取同步状态与待办，排程、提交单封邮件、记录失败及整轮结果。 |
| 能力层 | 缓存与文件保护 | `src/store/cache.cpp`、`src/store/data_dir_lock.cpp`、`src/util/secure_fs.cpp` | 检查数据目录和文件权限，以写锁保护整轮写入，拒绝越界或覆盖已有文件的导出。 |
| 基础层 | 共享契约与安全工具 | `include/mailai/model.h`、`inbox.h`、`sync_types.h`、`error_message.h`、`src/util/` | 定义数据模型、操作契约、`Result<T>`、错误分类和同步策略，避免各层各自定义一套语义。 |

## 依赖方向

```text
mail_assistant
└── CLI
    ↓  只调用业务入口和共享数据类型
mailai_core
├── 应用编排
│   ├── MailOperations / AccountOperations
│   ├── 组合根 → 装配 MailCatalog（缓存或演示）、账号、登录和附件操作
│   ├── 查信、搜索和附件读取 → MailReadStore
│   ├── sync_inbox → AccountStore + SyncStore
│   ├── reparse_inbox → MailReadStore + SyncStore
│   └── 登录身份检查和状态诊断 → AccountStore
├── 能力适配（并列）
│   ├── 配置与账号身份
│   ├── IMAP 与邮件内容处理
│   ├── AccountStore、MailReadStore、SyncStore → 借用 SqliteDatabase
│   └── 缓存与文件保护
│       ├── open_reader → 返回可选的只读 SqliteDatabase
│       └── open_writer → Writer 持有 DataDirLock 和可写 SqliteDatabase
└── 共享契约、错误和安全工具
```

主要约束：

- CLI 负责交互，不负责协调一次同步或实现查询语义。
- 演示和缓存都实现 `MailCatalog` 的 `list/find` 契约；操作入口只通过统一选择点获取来源，不直接判断具体实现。
- 增加新的邮件读取来源时，新增一个 `MailCatalog` 实现并登记到唯一选择点，不修改演示来源、缓存来源或其他操作。
- 应用层安排业务顺序和重试。在数据库就位后构造所需的 Store，借用结束前保持数据库存活且不移动。
- 每个 Store 方法自行管理所需的短事务。`SqlContext`、事务和 SQLite 句柄只在存储层内部使用。
- IMAP、MIME、配置和存储不依赖 CLI，也不依赖对方的高层流程。
- 跨模块失败统一通过 `Result<T>` 或 `Status` 返回；调用方决定是否重试、停止或展示。
- 公开头文件在 `include/mailai/`，内部实现只在 `src/` 可见。目录分层目前是逻辑边界，编译系统仍只有一个 `mailai_core` 静态库。

## 四条主流程

### 1. 登录并记住账号

```text
CLI 输入邮箱和凭据
  → app/login_service 验证输入和配置
  → IMAP 读取一次邮箱快照以验证登录
  → config/credential_store 保存凭据（交互登录）
  → config/login_profile 保存非敏感账号档案
  → 返回成功，不下载邮件、不改变已读状态
```

- macOS 上的交互登录把密码存入 Keychain；账号档案只保存非敏感设置。
- 登录验证成功后才保存配置，因此错误凭据不会留下半成品档案。
- 后续同步通过 `resolve_sync_settings` 合并档案、凭据和显式环境配置。
- `logout` 删除凭据但保留档案和本地邮件；`pause` 只改变账号是否参与同步。

### 2. 同步邮箱

以 `mailai sync --account qq` 为例：

```text
CLI 解析选项
  → AccountOperations.sync
  → resolve_sync_settings 解析账号与凭据
  → cache::open_writer 获取数据目录锁并打开 SQLite
  → sync_inbox 通过 AccountStore 确认账号，通过 SyncStore 检查认证暂停并读取旧同步状态
  → IMAP 读取当前 UIDVALIDITY 和 UID 快照
  → SyncStore.schedule 在同一事务中登记缺失邮件和新游标
  → IMAP 逐封下载原始 MIME 与 INTERNALDATE
  → MIME 解析正文、会话头和附件
  → SyncStore.complete 或 fail 以短事务保存单封结果
  → 记录本轮结果并释放锁
```

关键顺序不能随意交换：

1. 先取得数据目录锁，再打开可写数据库；锁覆盖整轮同步。
2. 发现结果和新待办先提交，网络下载期间不持有写事务。
3. 下载成功后，解析并提交邮件；解析失败也保存原文和失败原因。
4. 单封失败记录退避信息并继续下一封；账号级故障可以终止该账号本轮。
5. 整轮结束后再记录同步结果，避免失败覆盖已经确认的成功。

首次同步或 `UIDVALIDITY` 改变时默认选择最近 20 封。后续只发现保存游标之后的邮件。
`--history N` 只补充额外数量，`--all` 补充全部剩余邮件，`--retry` 忽略等待时间重试到期下载，
`--reparse` 只使用本地原文重解析且不需要凭据。
重解析时，`MailReadStore` 读取解析失败的邮件和原文，`SyncStore.complete` 提交解析结果。
两个 Store 借用同一个 `cache::Writer` 中的连接，重解析不更新在线同步时间。

### 3. 离线查信、搜索和展示

```text
CLI 构造 InboxQuery
  → MailOperations.list / find 校验输入
  → MailCatalog 选择缓存或演示来源
  → 缓存来源：cache::open_reader → MailReadStore.list / find
  → 演示来源：有界虚构邮件 → list_inbox / find_mail
  → 排序分页或读取单封邮件
  → CLI 格式化输出
```

只读命令不会创建或升级数据库，也不需要凭据和网络。缓存不存在时列表为空，单封查询返回未找到。
展示 HTML 表格时从本地原始 MIME 恢复结构化正文，不修改已保存的纯文本正文。

### 4. 保存附件

```text
CLI 校验 mail ID、从 1 开始的 part 和目标目录
  → cache_catalog 打开只读缓存
  → MailReadStore.read_attachments 在同一个只读快照中读取附件元数据和原始 MIME
  → MIME 模块按真实序号重新识别并提取附件
  → 比较名称、类型、数量和字节数
  → 文件模块安全创建目标文件
  → CLI 输出保存路径
```

保存操作要求目标目录已存在，拒绝路径穿越、符号链接目标和覆盖已有文件。写入失败清理本次临时文件，
不会改变缓存中的邮件。

## 数据与状态

SQLite 当前架构版本为 2，位于数据目录的 `cache.sqlite3`。只读打开接受已支持格式；可写打开会验证结构，
需要时在备份后把版本 1 升级到版本 2。

| 表 | 主键或唯一键 | 作用 |
| --- | --- | --- |
| `accounts` | `id` | 本地账号 ID、显示名、地址和非敏感 IMAP 设置；只保存凭据引用，不保存密码值。 |
| `sync_state` | `(account_id, folder)` | 当前 `uid_validity`、已发现水位、最近尝试和成功时间、认证暂停状态。 |
| `sync_pending` | `(account_id, folder, uid_validity, uid)` | 待下载任务；记录错误、是否可重试、尝试次数和下次重试时间。 |
| `messages` | 本地 `id`；远端键唯一 | 保存原始 MIME、发件人、主题、正文、时间、解析状态和会话头。 |
| `attachments` | `(mail_id, ordinal)` | 保存解码后大小、名称和媒体类型，不单独复制附件字节。 |

主要状态流转：

```text
发现新 UID → sync_pending → 下载并解析 → messages(parsed)
                         └→ 下载失败 → sync_pending(等待重试或无重试)
                         └→ 解析失败 → messages(failed) + 可离线 reparse

账号认证失败 → sync_state.auth_paused=1 → 修复后 sync --retry
UIDVALIDITY 改变 → 旧 messages 标记 historical → 新范围建立新待办
```

必须保持的不变量：

- 本地邮件 ID 一旦分配就保持稳定；服务器键由账号、文件夹、`UIDVALIDITY` 和 UID 共同确定。
- 成功邮件、附件列表和对应待办状态在同一事务中提交。
- 较大的发现游标不能掩盖较小的失败待办。
- 已读状态只由用户控制，收信始终只读。
- 只读操作不要求凭据、网络或数据库升级；已有邮件在退出登录后仍可查看。
- 密码和令牌不能写入 SQLite、日志、账号档案或命令行参数。

## 修改时从哪里开始

| 需求类型 | 首先查看 | 同时检查 | 主要验证 |
| --- | --- | --- | --- |
| 新命令、参数或输出 | `src/cli/`、`include/mailai/operations.h` | 是否需要扩展操作契约或结果类型；不要让 CLI 直接访问 SQLite | `cli`、`cli_smoke`、`cli_integration` |
| 新查询条件或排序 | `include/mailai/inbox.h`、`src/cli/cli_search.cpp` | `src/app/inbox.cpp`、`sqlite_search.cpp`、演示数据行为 | `inbox`、`store_list`、`search`、`operations` |
| 新增邮件读取来源 | `src/app/mail_catalog.h`、`demo_catalog.cpp` 或 `cache_catalog.cpp` | 新来源实现同一个 `MailCatalog`，并更新唯一选择点和 `DataSource` | `operations`、`search`、相关来源测试 |
| 同步发现、下载或重试 | `src/app/sync.cpp`、`sync_policy.h` | `imap*`、`sync_store.cpp`、`sqlite_write.cpp`；保持短事务和失败隔离 | `sync`、`discovery`、`store_sync`、`imap_*` |
| 登录、退出、暂停或多账号 | `src/app/login_service.cpp`、`account_operations.cpp` | `src/config/`、`src/cli/cli_login.cpp`、`cli_accounts.cpp` | `login_profile`、`login_service`、`accounts`、平台凭据测试 |
| 附件识别或导出 | `src/app/attachments.cpp`、`src/mail/attachment_encoding.cpp` | MIME 解析顺序、缓存元数据核对和目标文件安全 | `mime`、`attachment`、`store_find` |
| 表结构、迁移或备份 | `src/store/schema.cpp`、`backup.cpp` | 先更新生命周期设计，再考虑读取旧版本的兼容路径 | `migration`、`sqlite_context`、`store`、`store_write` |
| 缓存权限或并发 | `src/store/cache.cpp`、`data_dir_lock.cpp`、`src/util/secure_fs.cpp` | 锁必须先于数据库取得；只读访问不能改变权限 | `data_dir_lock`、`store`、`attachment` |

判断新功能归属时，先找它属于哪个**用户动作**。例如“列出今天的待办”应由新的分析/待办应用模块
协调存储和 AI，而不是让 CLI 直接查询模型结果，也不是让同步模块顺便生成最终业务状态。

## 建议的阅读顺序

第一次梳理项目时按下面顺序，每次只走通一条链路：

1. 从 `src/main.cpp`、`src/cli/cli.cpp` 和 `include/mailai/operations.h` 看命令如何进入业务层。
2. 沿着 [同步邮箱](#2-同步邮箱) 阅读 `account_operations.cpp`、`cache.cpp`、`sync.cpp`、`imap.cpp`、
   `mime.cpp` 和 `sqlite_write.cpp`。
3. 阅读 `schema.cpp`、`sync_store.cpp` 和同步相关测试，理解状态为什么这样保存。
4. 再沿着离线查询和附件保存两条链路阅读 `composition.cpp`、`mail_catalog.h`、`cache_catalog.cpp`、
   `demo_catalog.cpp`、`inbox.cpp`、`attachments.cpp` 和存储入口。
5. 最后查看 `login_service.cpp` 与 `src/config/`，理解配置、凭据和缓存目录怎样汇合。

每走完一条链路，应能不用打开代码回答：入口在哪里、经过哪些层、会改变什么状态、失败后留下什么、
由哪些测试保护。不能立即回答的地方才是下一次需要阅读的代码范围。

## 新增能力时的边界

- 新客户端界面应复用 `MailOperations` 和 `AccountOperations`，不复制同步、搜索或附件逻辑。
- AI 分析、汇报和用户规则应是新的应用模块，调用模型适配器和存储；邮件同步仍可在模型不可用时独立工作。
- 草稿和发送需要独立的发送状态与幂等规则，不能把“生成内容”和“已经发送”混成一次状态变更。
- 新增持久化数据先更新数据库生命周期设计和单向迁移，再实现查询与写入。
- 只有真实变化频繁、需要独立验证或强制依赖方向时，再把逻辑模块拆成独立 CMake target；先保持清晰边界，不急于拆库或拆服务。
