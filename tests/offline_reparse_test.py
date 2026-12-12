"""用旧缓存和真实命令验证无凭据、无网络重解析。"""

import os
import pathlib
import sqlite3
import subprocess
import sys
import tempfile


def run(executable, directory, *args):
    env = {"PATH": os.environ.get("PATH", ""), "HOME": str(directory),
           "MAILAI_DATA_DIR": str(directory)}
    result = subprocess.run([executable, *args], env=env, check=True,
                            capture_output=True, timeout=10)
    return result.stdout.decode("utf-8")


with tempfile.TemporaryDirectory(prefix="mailai-offline-") as tmp:
    directory = pathlib.Path(tmp)
    cache = directory / "cache.sqlite3"
    raw = (b"From: sender@example.test\r\nSubject: Local recovery\r\n"
           b"Content-Type: text/plain; charset=UTF-8\r\n\r\ntext\r\n")
    executable = sys.argv[1]
    assert "成功 0 封" in run(executable, directory, "sync", "--reparse")
    assert not cache.exists()
    with sqlite3.connect(cache) as db:
        script = pathlib.Path(__file__).parent / "fixtures" / "store" / "v1.sql"
        db.executescript(script.read_text(encoding="utf-8"))
        db.executescript("""
            INSERT INTO accounts VALUES('school','test','a@example.test','imap.example.test',
                993,'student','TEST_PASSWORD_REF','implicit');
            INSERT INTO sync_state VALUES('school','INBOX',77,101,70,60);
            INSERT INTO sync_pending VALUES('school','INBOX',77,101,1,'parse_error','mime','old');
        """)
        db.execute("""INSERT INTO messages(id,account_id,folder,uid_validity,uid,sender,subject,
            body,received_at_utc,raw,parse_state,parse_error)
            VALUES(42,'school','INBOX',77,101,'','(解析失败)','',50,?,'failed','old')""", (raw,))
    assert "解析失败" in run(executable, directory, "inbox", "--sort", "id", "--limit", "1")
    assert not (directory / "cache.sqlite3.v1.bak").exists()
    assert "成功 1 封" in run(executable, directory, "sync", "--reparse")
    assert "成功 0 封" in run(executable, directory, "sync", "--reparse")
    assert "Local recovery" in run(executable, directory, "find", "TEXT", "--limit", "1")
    with sqlite3.connect(cache) as db:
        assert db.execute("SELECT id,raw,received_at_utc FROM messages").fetchone() == (42,raw,50)
        assert db.execute("SELECT count(*) FROM sync_pending").fetchone() == (0,)
        assert db.execute("SELECT last_attempt_at,last_success_at FROM sync_state").fetchone() == (70,60)
