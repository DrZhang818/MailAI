-- 保留 0567db2 创建的原始结构，供升级回归使用。
CREATE TABLE accounts (
                id TEXT PRIMARY KEY NOT NULL,
                display_name TEXT NOT NULL,
                address TEXT NOT NULL,
                imap_host TEXT NOT NULL,
                imap_port INTEGER NOT NULL,
                imap_username TEXT NOT NULL,
                credential_env TEXT NOT NULL,
                tls_mode TEXT NOT NULL
            );
CREATE TABLE sync_state (
        account_id TEXT NOT NULL REFERENCES accounts(id) ON DELETE RESTRICT,
        folder TEXT NOT NULL CHECK(length(folder)>0),
        uid_validity INTEGER CHECK(uid_validity BETWEEN 1 AND 4294967295),
        last_discovered_uid INTEGER NOT NULL DEFAULT 0 CHECK(last_discovered_uid BETWEEN 0 AND 4294967295),
        last_attempt_at INTEGER,
        last_success_at INTEGER,
        PRIMARY KEY(account_id,folder),
        CHECK(uid_validity IS NOT NULL OR last_discovered_uid=0)
    );
CREATE TABLE sync_pending (
        account_id TEXT NOT NULL,
        folder TEXT NOT NULL,
        uid_validity INTEGER NOT NULL CHECK(uid_validity BETWEEN 1 AND 4294967295),
        uid INTEGER NOT NULL CHECK(uid BETWEEN 1 AND 4294967295),
        retryable INTEGER NOT NULL DEFAULT 1 CHECK(retryable IN (0,1)),
        last_error_code TEXT,
        last_error_stage TEXT NOT NULL DEFAULT '',
        last_error_message TEXT NOT NULL DEFAULT '',
        PRIMARY KEY(account_id,folder,uid_validity,uid),
        FOREIGN KEY(account_id,folder) REFERENCES sync_state(account_id,folder) ON DELETE RESTRICT,
        CHECK(last_error_code IS NOT NULL OR (last_error_stage='' AND last_error_message=''))
    );
CREATE TABLE messages (
        id INTEGER PRIMARY KEY AUTOINCREMENT,
        account_id TEXT NOT NULL REFERENCES accounts(id) ON DELETE RESTRICT,
        folder TEXT NOT NULL CHECK(length(folder)>0),
        uid_validity INTEGER NOT NULL CHECK(uid_validity BETWEEN 1 AND 4294967295),
        uid INTEGER NOT NULL CHECK(uid BETWEEN 1 AND 4294967295),
        sender TEXT NOT NULL,
        subject TEXT NOT NULL,
        body TEXT NOT NULL,
        received_at_utc INTEGER NOT NULL,
        raw BLOB NOT NULL,
        parse_state TEXT NOT NULL CHECK(parse_state IN ('parsed','failed')),
        parse_error TEXT NOT NULL DEFAULT '',
        historical INTEGER NOT NULL DEFAULT 0 CHECK(historical IN (0,1)),
        message_id TEXT NOT NULL DEFAULT '',
        in_reply_to TEXT NOT NULL DEFAULT '',
        references_header TEXT NOT NULL DEFAULT '',
        UNIQUE(account_id,folder,uid_validity,uid),
        CHECK((parse_state='parsed' AND parse_error='') OR
              (parse_state='failed' AND length(parse_error)>0 AND subject='(解析失败)' AND body=''))
    );
CREATE TABLE attachments (
        mail_id INTEGER NOT NULL REFERENCES messages(id) ON DELETE CASCADE,
        ordinal INTEGER NOT NULL CHECK(ordinal>=0),
        name TEXT NOT NULL,
        media_type TEXT NOT NULL,
        size_bytes INTEGER NOT NULL CHECK(size_bytes>=0),
        PRIMARY KEY(mail_id,ordinal)
    );
CREATE INDEX messages_inbox_order ON messages(received_at_utc DESC,id ASC);
CREATE INDEX messages_account_order ON messages(account_id,received_at_utc DESC,id ASC);
PRAGMA user_version=1;
