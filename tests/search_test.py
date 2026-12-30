"""真实 CLI 读取旧缓存，组合搜索与离线诊断不得修改原库。"""
from pathlib import Path
import os
import sqlite3
import subprocess
import sys
import tempfile
import time
import unittest

CLI = sys.argv.pop(1)


class Search(unittest.TestCase):
    def setUp(self):
        home = tempfile.TemporaryDirectory()
        self.addCleanup(home.cleanup)
        self.root = Path(home.name)
        self.env = dict(HOME=home.name, MAILAI_DATA_DIR=home.name, PATH=os.environ["PATH"])
        self.cache = self.root / "cache.sqlite3"
        with sqlite3.connect(self.cache) as db:
            db.executescript((Path(__file__).parent / "fixtures/store/v1.sql").read_text())
            for key in ("school", "qq"):
                db.execute("INSERT INTO accounts VALUES(?, '同名', 'x@test', 'host',993,'u','REF','implicit')", (key,))
            db.executescript("""
                INSERT INTO sync_state VALUES('school','INBOX',77,101,70,60);
                INSERT INTO sync_pending VALUES('school','INBOX',77,101,1,'parse_error','mime','old');
                INSERT INTO attachments VALUES
                    (1,0,'考试.pdf','application/pdf',100),
                    (2,0,'考试%_.txt','text/plain',100),
                    (2,1,'image.png','image/png',200),
                    (3,0,'复习.PDF','application/pdf',500),
                    (3,1,'复习%_.pdf','application/pdf',900),
                    (4,0,'复习.pdf','application/pdf',500);
            """)
            for idx, account, sender, subject, date in [
                    (1, "qq", "aa", "考试甲", 1704067200),
                    (2, "school", "Teacher", "考试乙", 1704067200),
                    (3, "school", "Teacher", "考试丙", 1704153600),
                    (4, "school", "Teacher", "考试丁", 1704240000),
                    (5, "school", "Other", "考试戊", int(time.time()))]:
                db.execute("""INSERT INTO messages(id,account_id,sender,subject,body,received_at_utc,
                    folder,uid_validity,uid,raw,parse_state)
                    VALUES(?,?,?,?,'通知',?,'INBOX',77,?,zeroblob(?),'parsed')""",
                           (idx, account, sender, subject, date, idx, idx * 1000))
        original = self.cache.read_bytes()
        self.addCleanup(lambda: self.assertEqual(original, self.cache.read_bytes()))

    def cli(self, *args, code=0):
        r = subprocess.run([CLI, *args], capture_output=True, env=self.env, timeout=6)
        self.assertEqual(r.returncode, code, (args, r.stderr, r.stdout))
        return (r.stdout if code == 0 else r.stderr).decode()

    def test_filter_before_order_and_limit(self):
        result = self.cli("find", "通知", "--account", "school", "--from", "TEACH",
                          "--subject", "考试", "--since", "2024-01-01", "--until", "2024-01-03",
                          "--has-attachment", "--attachment-type", "pdf", "--min-size", "2KB",
                          "--max-size", "3000", "--sort", "time", "--limit", "1")
        self.assertIn("考试丙", result)
        self.assertIn("1 封", result)
        self.assertIn("考试丁", self.cli("find", "--attachment-type", "application/pdf",
                                    "--offset", "1", "--limit", "1", "--account", "school"))
        self.assertIn("考试戊", self.cli("find", "考试", "--since", "30d", "--no-attachment"))
        self.assertIn("考试乙", self.cli("inbox", "--max-size", "2000", "--from", "teacher"))
        self.assertIn("0 封", self.cli("find", "--subject", "通知"))
        self.assertIn("0 封", self.cli("find", "--from", "考试"))
        self.assertIn("1 封", self.cli("find", "--since", "1704153600", "--until", "1704240000"))
        self.assertIn("1 封", self.cli("find", "--min-size", "3000", "--max-size", "3000"))
        self.assertIn("0 封", self.cli("find", "--attachment-name", "txt", "--attachment-type", "png"))
        self.assertIn("0 封", self.cli("find", "--attachment-name", "txt", "--min-attachment-size", "101"))
        self.assertIn("1 封", self.cli("find", "--attachment-name", "%_", "--attachment-type", "PDF"))
        self.assertIn("课程通知", self.cli("--demo", "find", "--from", "course", "--no-attachment"))
        self.assertIn("0 封", self.cli("--demo", "find", "--has-attachment"))

    def test_find_attachment_preserves_part_and_filters_before_paging(self):
        result = self.cli("attachment", "find", "--name", "复习", "--type", "application/pdf",
                          "--account", "school", "--limit", "1", "--offset", "1")
        self.assertIn("复习%_.pdf", result)
        self.assertIn("--mail 3 --part 2", result)
        self.assertNotIn("复习.PDF", result)
        self.assertIn("image.png", self.cli("attachment", "find", "--type", "image/*"))
        self.assertIn("1 个", self.cli("attachment", "find", "--min-size", "501", "--max-size", "900"))
        self.assertIn("0 个", self.cli("attachment", "find", "--name", "' OR 1 --"))

    def test_invalid_filters(self):
        for args in (("--min-size", "5", "--max-size", "1"), ("--since", "2025-02-29"),
                     ("--since", "10", "--until", "10"), ("--since", "999999999999999999d"),
                     ("--max-size", "-2"), ("--min-size", "100000000000000PB"),
                     ("--no-attachment", "--has-attachment"), ("--no-attachment", "--attachment-type", "pdf"),
                     ("--from", "x", "--from", "y"), ("--subject", "--bad"), ("--subject", "")):
            self.cli("find", "x", *args, code=2)

    def test_demo_sizes_are_nonzero(self):
        self.assertIn("3 封", self.cli("--demo", "find", "--min-size", "1"))

    def test_legacy_status(self):
        result = self.cli("status", "--account", "school")
        self.assertIn("school", result)
        self.assertNotIn("qq", result)
        self.assertIn("失败 1", result)
        self.assertIn("14000", result)
        self.assertIn("1970", result)
        self.assertIn("qq", self.cli("account", "list"))
        self.assertIn("school", self.cli("inbox"))
        self.assertIn("qq", self.cli("inbox"))


if __name__ == "__main__":
    unittest.main()
