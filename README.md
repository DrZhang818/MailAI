# MailAI

MailAI is a C++23 command-line mail assistant in development. It supports
multi-account IMAP synchronization, MIME parsing, SQLite storage, offline
search and attachment export. A separate demo mode provides fictional emails for exploration.

## Current status

The CLI can:

- Sign in interactively on macOS and remember mailbox settings and the cache
  location across terminal sessions. Save the password in macOS Keychain.
- Synchronize several INBOXes into a shared cache, pause individual accounts,
  inspect sync status and diagnose local settings.
- List cached messages or filter them by account without connecting to IMAP.
- Display messages by ascending stable local ID and search cached sender,
  subject, and body text.
- Show a message by its stable local ID, including attachments and parsing status.
- List and save individual attachments from the local cache while offline.
- Browse the original fictional messages using `--demo`.
- Report invalid arguments, unknown accounts, and missing messages.

The sample accounts, `school` and `qq`, do not connect to real mailboxes. The
CLI labels output with its data source, displays mail content in its original
language, and reports errors in English.

The core library provides environment-based configuration parsing and a SQLite
store for accounts, messages, attachments, and synchronization state. The store
can register pending messages, save fetched messages and parsing results, record
failures and synchronization outcomes, and handle UIDVALIDITY changes. These
functions are coordinated by the `sync_inbox` service, which reads the INBOX
snapshot, schedules the newest 20 messages on the first synchronization or
after a UIDVALIDITY change, and processes new and pending messages.
Successful messages stay cached. Pending jobs and their retry deadlines
survive a restart. The IMAP client uses read-only fetching.
Explicit history backfill can schedule a limited number of older uncached
messages or all remaining messages in the current INBOX.
A move-only data-directory write lock protects synchronization, with bounded
waits and automatic release. The [Phase 2 record](docs/superpowers/plans/phase-02-mail-sync/progress.md)
documents real-mailbox acceptance, including stable IDs, offline reads, and
unread status. AI analysis and replies are planned for later phases.

## Build from source

You need:

- A C++23 compiler and standard library with `std::expected` support.
- CMake 3.20 or later, Ninja, and pkg-config.
- SQLite 3.37 or later, libcurl 8.17.0 or later, GMime 3.2 or later, and
  libxml2 2.9 or later.

With Git installed, clone the repository first:

```sh
git clone https://github.com/DrZhang818/MailAI.git
cd MailAI
```

### macOS

The commands below use Homebrew and the Apple command-line developer tools.

Install CMake if it is not already available, then install the remaining tools
and libraries:

```sh
brew install ninja pkgconf sqlite curl gmime libxml2 libffi python openssl
```

Configure and build:

```sh
cmake -S . -B build/debug -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_OSX_DEPLOYMENT_TARGET="$(sw_vers -productVersion)" \
  "-DCMAKE_PREFIX_PATH=$(brew --prefix libffi);$(brew --prefix sqlite);$(brew --prefix curl);$(brew --prefix libxml2);$(brew --prefix)"
cmake --build build/debug
```

This configuration selects Homebrew libraries and sets the deployment target to
the current macOS version; compatibility with older versions is not guaranteed.

The VS Code workspace disables automatic formatting on save, paste, and typing.
Manual C++ formatting uses `clang-format 23+` and the root `.clang-format`;
it may change hand-formatted code.

### Linux (Ubuntu 26.04)

Use [Ubuntu 26.04's libcurl development package](https://packages.ubuntu.com/resolute/libcurl4-openssl-dev)
for the commands below. Ubuntu 24.04's stock 8.5.x package falls below the
required 8.17.0. If you already have a newer libcurl in a separate prefix,
put its `lib/pkgconfig` directory first in `PKG_CONFIG_PATH` and pass
`-DCMAKE_PREFIX_PATH=/path/to/that/prefix` to CMake in a clean build directory.

Install the compiler, build tools, and development libraries. Enable the
Ubuntu `universe` repository if `libgmime-3.0-dev` is not available.

```sh
sudo apt update
sudo apt install -y build-essential cmake ninja-build pkg-config \
  libsqlite3-dev libcurl4-openssl-dev libgmime-3.0-dev libxml2-dev python3 openssl
```

Configure and build from the repository root:

```sh
cmake -S . -B build/debug -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build/debug
```

Check the libcurl version and library path printed by CMake before building.
Other distributions need equivalent packages that meet the minimum versions.
See [dependency notes](docs/dependencies.md) for
previously tested versions and platform details.

## Try the CLI

```sh
./build/debug/mail_assistant --help
./build/debug/mail_assistant inbox
./build/debug/mail_assistant inbox --account school
./build/debug/mail_assistant inbox --sort time --limit 20
./build/debug/mail_assistant inbox --sort id --limit 20 --offset 20
./build/debug/mail_assistant find "实习" --limit 50
./build/debug/mail_assistant --demo inbox
./build/debug/mail_assistant --demo show 43
./build/debug/mail_assistant --demo find "面试"
```

By default, `inbox`, `find`, and `show` read the local cache without requiring a password
or a network connection. An absent cache is an empty inbox, not sample data.
Use an ID displayed by `inbox` with `show`. Demo mode cannot run `sync`.

`inbox` defaults to newest receipt time first, with ascending local IDs for ties.
Use `--sort id` to list by ascending ID. Searches default to ID order and
accept `--sort time` for newest first. Both list commands apply filters before sorting
and paging. `--offset` skips rows, starting at zero. Without `--limit`, all
remaining rows are returned. The demo and SQLite use the same ordering.

The inbox is rendered as a column-aligned terminal table, including Chinese
text. Long subjects wrap across lines without being truncated; sender
addresses may be shortened when space is limited. Use `show` for the
complete mail and timestamp. HTML body tables are recovered from the locally
stored original message and rendered as text tables. Images are not drawn or
downloaded from remote URLs; embedded image data remains in the original MIME.
Interactive terminals use colored headers and
dividers; set `NO_COLOR` to disable color. Historical mail is labeled only
when it belongs to a retired UIDVALIDITY range; it remains available locally.

### Install the CLI

After building, install both `mailai` and the original `mail_assistant` in a
prefix you choose. The original build-tree command also remains available.

```sh
cmake --install build/debug --prefix "$PWD/build/p0-install"
export PATH="$PWD/build/p0-install/bin:$PATH"
mailai --help
mailai --demo find --account qq
```

### Search cached mail and attachments

```sh
mailai find "考试" --account school --since 30d --has-attachment
mailai find --from teacher --subject "实验" --attachment-type pdf --sort time --limit 10
mailai inbox --since 2026-12-01 --until 2027-01-01 --no-attachment
mailai find --min-size 1MiB --max-size 5MiB --offset 10 --limit 10
mailai attachment find --name "报告" --type pdf --min-size 100KB
mailai attachment find --account qq --type 'image/*' --since 24h
```

`find` accepts a keyword, filters, or both. All conditions apply before sorting
and pagination. Use `--from` and `--subject` for literal substrings. Dates use
midnight UTC, with an inclusive `--since` and exclusive `--until`. You can
also give Unix seconds or a duration such as `30d` or `24h` before the current
time. Displayed timestamps use local time.

For mail results, `--min-size` and `--max-size` refer to the complete raw
message. `--attachment-name`, `--attachment-type`, `--min-attachment-size`
and `--max-attachment-size` must match the same file. A message appears once
even if several files match. Choose `--has-attachment` or `--no-attachment`
to filter by presence.

`attachment find` lists individual files with their account, subject and
`--mail` and `--part` values for saving. Here `--name` and `--type` select
attachments and size limits apply to decoded file bytes. Types can be exact
MIME types, families like `image/*`, or a subtype or extension like `pdf`.
Size limits include both endpoints. Bare numbers count bytes. Supported
suffixes are B, KB, MB, GB, KiB, MiB and GiB.

### Manage several accounts

```sh
mailai login --account school
mailai login --account qq
mailai account list
mailai sync
mailai sync --account school --history 50
mailai account pause qq
mailai status
mailai account resume qq
mailai sync --account qq
mailai doctor --account school
mailai logout --account qq
```

On macOS, interactive login verifies each mailbox and keeps its credential in
Keychain. If an existing login already uses `school`, add just `qq`. The first
profile keeps `login.conf` and its original Keychain entry. Additional profiles
use `account-<id>.conf` in the same private configuration directory. New IDs
use 1–64 lowercase ASCII letters, digits or underscores. `all` is reserved.
All saved accounts share one cache directory. Local mail IDs are unique across
accounts, and the unified inbox shows the source account.

Without explicit mailbox environment settings, `sync` processes enabled
accounts in sequence. A failure leaves the next account eligible to run.
`--account all` selects all accounts. `--all` retains its history-backfill
meaning. For server authentication failures, fix the credential, then run
`mailai sync --account qq --retry` for the affected ID. A manual pause
survives restarts and retries until `account resume`. Paused and signed-out
accounts retain offline access, including `sync --account qq --reparse`.
Plain `logout` signs out the first profile. Log out the selected account before
changing its credential source.

For scripted use on Linux or macOS, supply the password through an environment
variable named for the account, such as `MAILAI_QQ_PASSWORD` for `qq`. Keep
it available for future syncs and scope the mailbox identity to the login
command. For example, after supplying the credential through your secret
manager, register the nonsecret settings with this command.

```sh
MAILAI_EMAIL=user@example.test MAILAI_IMAP_HOST=imap.example.test \
  MAILAI_IMAP_USER=user@example.test mailai login --account qq --env
```

The saved profile records the credential source. It contains neither the
password nor a user-supplied credential reference. For one-off environment
syncs, the explicit configuration rules below still apply.

### Check local configuration and sync status

`mailai status [--account <id>]` works offline without a password. It reports
the last attempt and last fully successful sync, pending jobs with recorded
errors, message count, and total raw MIME bytes per account. The byte count
excludes SQLite metadata, indexes, journals and backups. Authentication pauses
are shown separately from message failures.

`mailai doctor [--account <id>]` checks cache access and account settings
locally. For active accounts it checks configured CA files, credential
availability and the cached server identity. Keychain access may prompt on
macOS. The command does not connect to IMAP or validate a password remotely.
Use `status` for a credential-free inspection.

### Save a cached attachment

Use the local ID from `inbox` or `find`. For example, to save the first attachment
of message 42 into a directory you control, run the following commands.

```sh
./build/debug/mail_assistant attachment list --mail 42
mkdir -p ./materials
./build/debug/mail_assistant attachment save --mail 42 --part 1 --dir ./materials
```

Both `show` and `attachment list` number attachments from 1. Unnamed files
use `attachment-<number>.bin`. Choose a separate directory to keep two files
with the same name. The output directory must already exist, support hard
links and have a real directory as its last component. Path-like filenames,
existing files and destination symlinks are rejected.

These commands use the read-only cache, including version 1. Saving checks
the attachment sequence, names, media types and decoded sizes against the
original MIME message before writing. It requires no login, network access or
AI service. The CLI never opens the saved file.

### Interactive login on macOS

```sh
./build/debug/mail_assistant login
./build/debug/mail_assistant sync
./build/debug/mail_assistant inbox
```

Enter the mailbox address and the credential requested for your provider (such as
a client-specific password or IMAP authorization code). Common providers
(including BJTU, QQ, 163, 126, yeah.net, Gmail, Outlook, and iCloud)
automatically use their standard IMAP host, implicit TLS on port 993, the
mailbox address as username, and the default cache directory; unknown domains
prompt for the IMAP host. Run `./build/debug/mail_assistant login --advanced` to
customize the IMAP host, username, TLS mode, port, or cache directory (for an
existing cache, choose its existing data directory).
The password prompt does not echo the input. Login verifies IMAP access over
TLS before saving settings; it does not download mail or change read status.

New mail cache directories are created with owner-only permissions (0700).
Before writing, `sync` protects `cache.sqlite3` and any existing SQLite
journal, WAL and shared-memory files with mode 0600. An existing directory is
not automatically chmodded: it must be owned by the current user and not be
writable by other users. Existing caches receive file-permission protection
the next time `sync` runs; read-only commands do not change permissions.

The profile is saved in `$XDG_CONFIG_HOME/mail-ai-assistant/login.conf` when
the XDG path is absolute, otherwise in
`$HOME/.config/mail-ai-assistant/login.conf`. Only nonsecret settings are
saved there (directory mode 0700, file mode 0600). The password is stored
in macOS Keychain using the Security framework, not in this file, the
database, or the shell command line. macOS may ask for permission to use
the saved credential. Restarting the terminal does not require another login.

```sh
./build/debug/mail_assistant logout
```

Logout removes the saved Keychain credential but retains nonsecret mailbox
settings and all cached mail. Read-only commands continue to work offline.
Run `login` again to resume synchronization. Linux interactive login is
not implemented yet.

### Explicit environment configuration

Environment-based configuration remains available for scripts and tests.
If any of the three mailbox identity variables below is explicitly set,
`sync` requires the complete environment configuration instead of combining
it with remembered credentials. Use a fresh terminal without those variables
to use the remembered login. An explicit `MAILAI_DATA_DIR` overrides the
remembered cache path. Logout does not remove credentials supplied separately
by environment variables.

To configure synchronization manually, set the following environment variables:

| Variable | Meaning |
| --- | --- |
| `MAILAI_EMAIL`, `MAILAI_IMAP_HOST`, `MAILAI_IMAP_USER` | Required mailbox address, IMAP host, and username |
| `MAILAI_ACCOUNT_ID`, `MAILAI_ACCOUNT_NAME` | Optional local account ID and display name; default to `school` and `学校邮箱` |
| `MAILAI_IMAP_TLS`, `MAILAI_IMAP_PORT` | Optional TLS mode (`implicit` or `starttls`) and port; default to implicit TLS on 993, or 143 for STARTTLS |
| `MAILAI_PASSWORD_ENV` | Name of the environment variable containing the password; default `MAILAI_IMAP_PASSWORD` |
| `MAILAI_IMAP_CA_FILE` | Optional CA certificate file for a server using a custom CA; certificate and hostname verification remain enabled |
| `MAILAI_DATA_DIR` | Optional data directory override |

Keep the password in the referenced environment variable, not in the
configuration, shell history, or repository. The data directory is selected
from `MAILAI_DATA_DIR`, an absolute `XDG_DATA_HOME` with the
`mail-ai-assistant` suffix, or `$HOME/.local/share/mail-ai-assistant`.
The database is named `cache.sqlite3`.

After configuring your own mailbox, use:

```sh
./build/debug/mail_assistant sync
./build/debug/mail_assistant sync --history 50
./build/debug/mail_assistant sync --all
./build/debug/mail_assistant inbox
./build/debug/mail_assistant find "课程"
```

Ordinary `sync` selects the newest 20 messages after first login or an
INBOX identity change. Subsequent calls search above the saved UID and
process due jobs even if the search returns no new messages.
`--history N` adds at most N uncached older messages and `--all` adds all
remaining mail. Existing messages and pending jobs do not count against
the backfill quota.

The first search asks for the highest UID and checks the server's UIDVALIDITY.
On servers that report the highest UID, an unchanged mailbox needs no second search.
If the wildcard UID query returns zero or multiple UIDs for a nonempty mailbox
(as observed with QQ), MailAI checks the final sequence number. For a partial
window it expands a date search from the past week and compares INTERNALDATE
values in batches of up to 100. It downloads missing recent messages first
even when their UIDs fall below the saved cursor. Existing local IDs stay
unchanged. Use `mailai inbox --account qq --limit 20` for just the latest 20.

New mail is requested by UID range. Initial sync and backfill use message
sequence numbers only to select a window, then persist the returned UIDs.
A limited backfill expands the window by the number of local records and
pending jobs to skip duplicates. This can still cover the entire mailbox
if most messages are already cached.

| Condition | Recovery |
| --- | --- |
| Temporary network or service failure | After two in-request retries, a failed download becomes eligible after 60 seconds. The delay doubles up to one hour. A later sync processes due jobs. |
| Message over 20 MiB | Ordinary sync skips it. `sync --retry` retries paused downloads and bypasses delays once. The size limit still applies. |
| Missing saved password | Run `login` to save a password. A local lookup failure does not pause the account. |
| Server rejects authentication | Once the cache records the pause, correct the credentials and use `sync --retry` to resume. |
| MIME parsing failure | `sync --reparse` uses locally saved originals in the current INBOX without credentials or IMAP. It preserves local IDs and does not advance online sync timestamps. |
| Message deleted remotely | No further download, even on manual retry. |

`find` matches literal substrings of the cached sender, subject, and body.
ASCII letters are case-insensitive. Search terms without ASCII letters
avoid lowercasing the text. Matching still scans candidate rows, so a
large body search can take longer than a list query.

`inbox --account all` is equivalent to `inbox`. An absent cache produces an empty
list. Saved accounts with no synced messages also return an empty list.
An ID absent from both the selected cache and its saved profiles returns
`unknown_account`. The `show` argument is the
message ID, not a row number. It must be a positive decimal integer in the
unsigned 64-bit range. Successful output goes to stdout; errors go to stderr.

| Exit code | Meaning |
| --- | --- |
| 0 | Success, including help or an empty result |
| 1 | Query or execution failure |
| 2 | Invalid command-line arguments |
| 3 | Partial synchronization success across messages or accounts |

## Verify a live mailbox

For the first real connection, build the opt-in probe and run it with your
configured mailbox:

```sh
cmake --build build/debug --target imap_live_probe
MAILAI_LIVE_TESTS=1 ./build/debug/imap_live_probe
```

The probe checks TLS, authentication, the INBOX snapshot, and at most the five
newest messages. It prints only counts and diagnostics, does not open the
SQLite cache, and does not change the server's read flags. It is excluded from
the default build and CTest; running it without the explicit opt-in does not
connect to the mailbox. Use a client-specific password provided by your mail
service, enter it locally without echoing it, and never put it in a command's
arguments or a tracked file.

After a successful probe, choose a private data directory outside the
repository and run `sync`, `inbox`, and `show <id>`. Repeat `sync` and verify
the original local IDs and record count remain stable when no new mail has
arrived. Remove the password from the environment, disconnect the network, and
repeat the cache queries. Check read flags in the webmail client before and
after downloading. Record only counts and pass/fail outcomes, not personal
email addresses, subjects, bodies, attachment names or credentials.

## Run the tests

```sh
ctest --test-dir build/debug --output-on-failure
```

CTest covers the in-memory inbox and CLI, configuration parsing, SQLite
lifecycle and queries, synchronization bookkeeping, message writes, and a CLI
smoke test. The `accounts` test runs two synthetic TLS mailboxes and checks
authentication failure isolation, pauses, logout and scoped reprocessing.
The `search`, `attachment` and `install_cli` tests cover offline searches,
safe exports and both installed command names.

The `sqlite_context` test also covers SQL parameter binding, statement reuse,
and error handling. The `data_dir_lock` test covers process contention,
timeouts, ownership transfer, release, and data preservation. The `mime` test
checks synthetic messages and parsing limits. The `imap_fixture` test uses
Python 3.8+ and the `openssl` command to generate temporary certificates and
start a loopback-only TLS IMAP server with synthetic messages; it never connects
to a real mailbox. The `imap_connection` test uses the C++ libcurl handle to
check both TLS modes, authentication and certificate validation. The
`imap_snapshot` test checks the parsed UIDVALIDITY and UID list. The
`imap_internal_date` and `imap_fetch` tests verify reception timestamps, exact
message bytes, read-only fetching, remote identity checks, transfer errors and
the 20 MiB download limit. The `imap_fetch_protocol` test exercises literal
reassembly, attribute ordering, incomplete responses, and UIDVALIDITY updates
after the literal without a network connection. The `imap_retry` test checks
connection reuse across FETCH requests and continued use of the selected
UIDVALIDITY after unsolicited `EXISTS` updates. It also checks that new
connections must report the expected UIDVALIDITY, including when libcurl
reopens an idle connection and when the application retries a transient
failure. Application retries use delays of one and two seconds. The `sync`
test combines a controlled mail source with real SQLite
storage and MIME parsing to check incremental discovery, failure recovery,
interruption and restart, UIDVALIDITY changes, and storage failures.
The `cli_integration` test runs the actual executable against a loopback TLS
fixture and temporary cache, checking synchronization, offline browsing,
partial success, duplicate-free recovery, write-lock contention, and CLI
validation without connecting to a real mailbox. On macOS it also drives
the login command in a pseudo-terminal to verify that the password is
not echoed and invalid authentication does not save credentials.
The `login_profile`, `login_service`, and `credential_store` tests verify
private profile persistence, credential rollback, retained cache selection,
account isolation and Keychain API behavior with simulated system calls.
The `migration` test uses a frozen v1 schema, committed WAL records, and
fault injection to check backup and rollback. The `offline_reparse` test
runs the CLI without credentials. The `discovery` test checks search ranges
and mailbox identity changes. The CLI fixture also counts the UIDs returned
by a synthetic 100,000-message inbox and checks that paused jobs stay paused.

The [CI workflow](.github/workflows/ci.yml) builds Debug, Release and
ASan+UBSan on macOS and Linux for pushes and pull requests. It also checks
formatting with clang-format 23 or later. Tests use local fixtures. The live
probe is only exercised against the synthetic loopback server.

## Source layout

The executable entry point is `src/main.cpp`, while implementation files are
grouped by responsibility:

- `src/cli/`: command-line arguments, login prompts, and terminal output.
- `src/app/` exposes application operations and coordinates synchronization.
  [Sync policies](src/sync_policy.h) define retry eligibility, backoff and
  recovery hints shared by the sync service and storage layer.
- `src/config/`: runtime configuration, remembered login profiles, and Keychain access.
- `src/mail/` contains IMAP transport and protocol parsing, MIME parsing, and
  HTML text and table extraction in `html_extract.{h,cpp}`.
- `src/store/` handles SQLite persistence. [Cache access](src/store/cache.cpp)
  checks file permissions and holds the directory lock until the writer closes.
- `src/util/` contains shared file descriptor and directory operations.

Public core-library headers remain in `include/mailai/`. Internal headers
stay beside their implementations.

## Storage notes

`SqliteDatabase` owns the connection and handles configuration, schema checks,
backups and migrations. Runtime operations construct the stores they need against
that same database. `AccountStore` handles identity and status, `MailReadStore`
reads cached mail and attachments, and `SyncStore` manages scheduling, pending
jobs and sync writes. The stores borrow the database for the duration of the
operation. A writer acquires the directory lock before opening the database and
releases it after the connection closes.

Storage operations use the internal `SqlContext` for parameter binding, query execution,
and error context. Its `query_one` and `query_all` operations use named decoders
to turn SQL rows into owned C++ values. `SqlRow` checks column types, NULLs,
integer ranges, and booleans before copying those values. Business mappings
live in [`sqlite_rows.cpp`](src/store/sqlite_rows.cpp).

The SQL interface is declared in `sqlite_utils.h`, template definitions live
in `sqlite_utils.hpp`, and ordinary functions are implemented in
`sqlite_utils.cpp`. Single statements require a value for each parameter slot.
Pass `nullptr` to bind SQL NULL. `execute_many` takes common parameters and per-row
parameters, prepares once, and reuses the statement for the batch. Each row
supplies all remaining parameters. The caller owns the surrounding transaction.
The statement handle and its preparation, binding, and stepping helpers are
private. The private `_prepare` operation prepares SQL and binds the initial
parameters together. Schema initialization uses the shared SQL context.

The public store methods coordinate transactions and business steps. Message
completion saves the message, replaces its attachments, and updates its pending
job within one transaction. Discovery similarly groups mailbox-range changes,
the discovery cursor, and new jobs. Shared sync-state reads use the calling
operation's error context.

Read-only queries accept validated v1 and v2 caches,
including the account-table layout from `d0c9410`. A write command upgrades
v1 to v2, adding retry counters, deadlines and authentication pause state.
Before upgrading, SQLite's online backup API snapshots committed data,
including WAL entries, into a private file beside the cache. Keep enough
free space for a copy of the database. A verified `cache.sqlite3.v1.bak`
is retained on failure and retries use a fresh numbered name. Backups contain
private mail and need the same protection as the active cache.

Failed schema changes roll back. Unknown versions and unexpected schema
objects are rejected. New empty databases start at v2. See the
[SQLite lifecycle design](docs/superpowers/specs/mail-ai-assistant-sqlite-lifecycle-design.md)
for upgrade rules and the legacy layout.

## Project documentation

- [Maintenance architecture map](docs/architecture.md), covering current modules,
  data flows, invariants, and change entry points
- [Roadmap](docs/superpowers/plans/roadmap.md), [P0 acceptance](docs/superpowers/plans/p0-daily-mail/progress.md)
  and [offline attachment export](docs/superpowers/plans/p0-attachments/progress.md)
- [Project design](docs/superpowers/specs/mail-ai-assistant-design.md)
- [Synchronization reliability plan](docs/superpowers/plans/phase-02-reliability/plan.md)
  and [progress](docs/superpowers/plans/phase-02-reliability/progress.md)
- [Foundation plan](docs/superpowers/plans/phase-01-foundation/plan.md) and
  [progress](docs/superpowers/plans/phase-01-foundation/progress.md)
- [Mail synchronization plan](docs/superpowers/plans/phase-02-mail-sync/plan.md)
  and [progress](docs/superpowers/plans/phase-02-mail-sync/progress.md)
