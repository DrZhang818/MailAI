"""两个独立 TLS 测试邮箱，共用本地 ID 空间，分别处理登录、暂停和恢复。"""
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile

from fixtures.imap_server import ImapFixture, TEST_PASSWORD, TEST_USER, SAMPLE_MAIL


def run(*args, code=0, config=None):
    result = subprocess.run([sys.argv[1], *args], env=config or env, capture_output=True, timeout=15)
    output = (result.stdout + result.stderr).decode()
    assert TEST_PASSWORD not in output and "invalid-test-secret" not in output
    assert result.returncode == code, (args, result.returncode, output)
    return output


def register(account, server):
    settings = dict(env, MAILAI_EMAIL=account + "@example.test",
                    MAILAI_IMAP_HOST="127.0.0.1", MAILAI_IMAP_PORT=str(server.port),
                    MAILAI_IMAP_TLS="implicit", MAILAI_IMAP_CA_FILE=str(server.ca_file),
                    MAILAI_IMAP_USER=TEST_USER)
    run("login", "--account", account, "--env", config=settings)


with tempfile.TemporaryDirectory() as home:
    root = Path(home)
    data = root / "data"
    env = dict(HOME=home, PATH=os.environ["PATH"], MAILAI_DATA_DIR=str(data),
               MAILAI_SCHOOL_PASSWORD=TEST_PASSWORD, MAILAI_QQ_PASSWORD=TEST_PASSWORD,
               NO_PROXY="127.0.0.1", no_proxy="127.0.0.1")
    assert "0" in run("status")
    assert "config_error" in run("doctor", code=1)
    assert not data.exists()
    for args in (("account", "pause"), ("account", "resume", "../x"),
                 ("login", "--account", "../x"), ("login", "--env"),
                 ("sync", "--account", "school", "--account", "qq"),
                 ("--demo", "status"), ("--demo", "account", "list")):
        run(*args, code=2)
    assert "unknown_account" in run("account", "pause", "no_such_account", code=1)

    with ImapFixture() as school, ImapFixture(
            raw=SAMPLE_MAIL.replace(b"IMAP fixture", b"Other mail"), search_mode="empty_wildcard") as qq:
        register("school", school)
        register("qq", qq)
        assert qq.server.search_commands == ["SEARCH UID *", "SEARCH 1:1"]
        qq.server.search_mode = "no_exists"
        assert not data.exists()
        for file in (root / ".config/mail-ai-assistant").glob("*.conf"):
            assert file.stat().st_mode & 0o077 == 0
            assert TEST_PASSWORD not in file.read_text()
        listing = run("account", "list")
        assert "school" in listing and "qq" in listing
        assert "0 封" in run("inbox", "--account", "qq")
        assert "0 个" in run("attachment", "find", "--account", "school")
        assert not data.exists()
        assert not school.server.fetch_requests and not qq.server.fetch_requests
        before = len(qq.server.connection_times), len(school.server.connection_times)
        assert "OK" in run("doctor")
        assert "config_error" in run("doctor", "--account", "qq",
                                     config=dict(env, MAILAI_QQ_PASSWORD=""), code=1)
        assert before == (len(qq.server.connection_times), len(school.server.connection_times))
        result = run("sync", config=dict(env, MAILAI_SCHOOL_PASSWORD="invalid-test-secret"), code=3)
        assert "school" in result and "auth_error" in result and "qq" in result
        assert qq.server.fetch_requests == 1 and school.server.fetch_requests == 0
        assert "认证暂停" in run("status", "--account", "school")
        before = len(school.server.connection_times)
        assert "auth_error" in run("doctor", "--account", "school", code=1)
        run("sync", "--account", "school", code=1)
        assert len(school.server.connection_times) == before
        run("sync", "--retry", "--account", "school")
        assert "认证暂停" not in run("status", "--account", "school")
        run("account", "pause", "qq")
        before = len(qq.server.connection_times)
        run("sync", "--account", "all")
        assert len(qq.server.connection_times) == before
        assert "已暂停" in run("status", "--account", "qq")
        run("sync", "--account", "qq", "--retry", code=1)
        assert len(qq.server.connection_times) == before
        assert "Other mail" in run("find", "--account", "qq", "--from", "sender")
        run("account", "resume", "qq")
        run("sync", "--account", "qq")
        assert len(qq.server.connection_times) > before
        assert not school.server.seen and not qq.server.seen
        run("logout", "--account", "qq")
        before = len(qq.server.connection_times)
        run("sync")
        run("sync", "--account", "qq", code=1)
        assert len(qq.server.connection_times) == before
        run("logout", "--account", "school")
        assert "auth_error" in run("sync", code=1)
        register("qq", qq)
        run("sync", "--account", "qq")
        assert "unknown_account" in run("sync", "--account", "missing", code=1)
        assert "unknown_account" in run("status", "--account", "missing", code=1)
        assert "unknown_account" in run("sync", "--reparse", "--account", "missing", code=1)

    with sqlite3.connect(data / "cache.sqlite3") as db:
        assert db.execute("SELECT count(DISTINCT id),count(DISTINCT account_id) FROM messages").fetchone() == (2, 2)
        assert db.execute("SELECT count(last_success_at) FROM sync_state").fetchone() == (2,)
        db.execute("UPDATE messages SET parse_state='failed',parse_error='bad',subject='(解析失败)',body=''")
    run("sync", "--reparse", "--account", "qq")
    with sqlite3.connect(data / "cache.sqlite3") as db:
        assert db.execute("SELECT account_id FROM messages WHERE parse_state='parsed'").fetchall() == [("qq",)]
    assert "2 封" in run("inbox")
    assert "Other mail" in run("inbox", "--account", "qq")
    assert "Other mail" not in run("inbox", "--account", "school")
