"""用虚构的旧版缓存运行真实 CLI，检查离线导出和各种失败的副作用。"""

import os
from pathlib import Path
import resource
import signal
import sqlite3
import subprocess
import sys
import tempfile
import unittest
from urllib.parse import quote

CLI = sys.argv.pop(1)
SCHEMA = Path(__file__).parent / "fixtures" / "store" / "v1.sql"
RAW = b"""From: sender@example.test
Subject: Homework
MIME-Version: 1.0
Content-Type: multipart/mixed; boundary=outer

--outer
Content-Type: text/plain

Private body
--outer
Content-Type: image/png
Content-Disposition: inline; filename=ignored.png

image
--outer
Content-Type: multipart/mixed; boundary=inner

--inner
Content-Type: application/octet-stream
Content-Disposition: attachment; filename*=UTF-8''%E9%99%84%E4%BB%B6.bin
Content-Transfer-Encoding: base64

AP9B
Cg==
--inner
Content-Type: application/octet-stream
Content-Disposition: attachment; filename*=UTF-8''%E9%99%84%E4%BB%B6.bin
Content-Transfer-Encoding: quoted-printable

B=00=FF!
--inner--
--outer
Content-Type: application/octet-stream
Content-Disposition: attachment

xyz
--outer--
""".replace(b"\n", b"\r\n")


def limit_writes():
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (2, 2))


class AttachmentTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="mailai-attachment-")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.dest = self.root / "materials"
        self.dest.mkdir()
        self.env = {"PATH": os.environ.get("PATH", ""), "HOME": str(self.root),
                    "MAILAI_DATA_DIR": str(self.root)}
        self.cache = self.root / "cache.sqlite3"
        self.db = sqlite3.connect(self.cache)
        self.addCleanup(self.db.close)
        with self.db as db:
            db.executescript(SCHEMA.read_text(encoding="utf-8"))
            db.executescript("""
                INSERT INTO accounts VALUES('school','test','a@example.test','imap.example.test',
                    993,'student','TEST_PASSWORD_REF','implicit');
                INSERT INTO sync_state VALUES('school','INBOX',77,101,70,60);
                INSERT INTO attachments VALUES
                    (42,2,'','application/octet-stream',3),
                    (42,1,'附件.bin','application/octet-stream',4),
                    (42,0,'附件.bin','application/octet-stream',4);
            """)
            db.execute("""INSERT INTO messages(id,account_id,folder,uid_validity,uid,sender,subject,
                body,received_at_utc,raw,parse_state)
                VALUES(42,'school','INBOX',77,101,'','Homework','Private body',50,?,'parsed')""",
                       (RAW,))

    def cli(self, *args, code=0, before=None):
        result = subprocess.run([CLI, *map(str, args)], capture_output=True,
                                env=self.env,
                                preexec_fn=before, timeout=5)
        self.assertEqual(result.returncode, code, (args, result.stderr, result.stdout))
        if code:
            self.assertFalse(result.stdout)
            self.assertTrue(result.stderr)
            return result.stderr.decode()
        self.assertFalse(result.stderr)
        return result.stdout.decode()

    def save(self, part, **kwargs):
        return self.cli("attachment", "save", "--dir", self.dest, "--part", part,
                        "--mail", 42, **kwargs)

    def test_list_then_export_from_v1_without_upgrading_or_changing_mail(self):
        before = self.cache.read_bytes()
        listing = self.cli("attachment", "list", "--mail", 42)
        self.assertNotIn("Private body", listing)
        self.assertEqual(listing.count("附件.bin"), 2)
        self.assertIn("application/octet-stream", listing)
        self.assertRegex(listing, r"1.*附件.bin.*4")
        self.assertRegex(listing, r"2.*附件.bin.*4")
        self.assertRegex(listing, r"3.*attachment-3.bin.*3")
        self.assertIn("附件.bin", self.save(2))
        self.assertEqual((self.dest / "附件.bin").read_bytes(), b"B\x00\xff!")
        self.save(3)
        self.assertEqual((self.dest / "attachment-3.bin").read_bytes(), b"xyz")
        self.assertEqual(self.cache.read_bytes(), before)
        self.assertFalse((self.root / "cache.sqlite3.v1.bak").exists())

    def test_export_after_offline_reparse_builds_current_cache(self):
        with self.db as db:
            db.executescript("""
                DELETE FROM attachments;
                UPDATE messages SET parse_state='failed', parse_error='old', subject='(解析失败)',
                    body='';
                INSERT INTO sync_pending VALUES('school','INBOX',77,101,1,'parse_error','mime','old');
            """)
        self.assertIn("parse_error", self.cli("attachment", "list", "--mail", 42, code=1))
        self.assertIn("parse_error", self.save(1, code=1))
        self.assertIn("成功 1 封", self.cli("sync", "--reparse"))
        self.assertEqual(self.db.execute("PRAGMA user_version").fetchone(), (2,))
        self.assertIn("3 个", self.cli("attachment", "list", "--mail", 42))
        self.save(2)
        self.assertEqual((self.dest / "附件.bin").read_bytes(), b"B\x00\xff!")
        self.assertEqual(self.db.execute("SELECT id,raw FROM messages").fetchone(), (42, RAW))

    def test_duplicate_name_does_not_replace_first_part(self):
        self.save(1)
        path = self.dest / "附件.bin"
        self.assertEqual(path.read_bytes(), b"\x00\xffA\n")
        self.assertEqual(path.stat().st_mode & 0o077, 0)
        self.assertIn("exist", self.save(2, code=1).lower())
        self.assertEqual(path.read_bytes(), b"\x00\xffA\n")
        self.assertEqual(list(self.dest.iterdir()), [path])

    def test_concurrent_exports_publish_only_one_complete_file(self):
        processes = [subprocess.Popen([CLI, "attachment", "save", "--mail", "42", "--part",
                                       part, "--dir", str(self.dest)], env=self.env,
                                      stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                     for part in ("1", "2")]
        for process in processes:
            process.communicate(timeout=5)
        codes = [process.returncode for process in processes]
        self.assertEqual(sorted(codes), [0, 1])
        path = self.dest / "附件.bin"
        self.assertEqual(list(self.dest.iterdir()), [path])
        self.assertEqual(path.read_bytes(), [b"\x00\xffA\n", b"B\x00\xff!"][codes.index(0)])

    def test_zero_byte_attachment(self):
        with self.db as db:
            db.execute("UPDATE messages SET raw=?", (RAW.replace(b"xyz", b""),))
            db.execute("UPDATE attachments SET size_bytes=0 WHERE ordinal=2")
        self.save(3)
        self.assertEqual((self.dest / "attachment-3.bin").read_bytes(), b"")

    def test_symlink_is_not_followed(self):
        outside = self.root / "outside"
        link = self.dest / "附件.bin"
        link.symlink_to(outside)
        self.save(1, code=1)
        self.assertTrue(link.is_symlink())
        self.assertFalse(outside.exists())
        self.assertEqual(list(self.dest.iterdir()), [link])

    def test_output_directory_must_exist_and_not_be_a_symlink(self):
        alias = self.root / "alias"
        alias.symlink_to(self.dest, target_is_directory=True)
        for path in (self.root / "missing", alias, str(alias) + "/", str(alias) + "/."):
            with self.subTest(path=path):
                error = self.cli("attachment", "save", "--mail", 42, "--part", 1,
                                 "--dir", path, code=1)
                self.assertIn("directory", error)
                self.assertFalse(list(self.dest.iterdir()))

    def test_rejects_path_components_even_when_the_cache_agrees(self):
        for name in ("../outside", str(self.root / "outside"), r"..\outside", ".", ".."):
            with self.subTest(name=name), self.db as db:
                raw = RAW.replace(b"%E9%99%84%E4%BB%B6.bin", quote(name, safe="").encode(), 1)
                db.execute("UPDATE messages SET raw=?", (raw,))
                db.execute("UPDATE attachments SET name=? WHERE ordinal=0", (name,))
                db.commit()
                self.assertIn("filename", self.save(1, code=1).lower())
                self.assertFalse((self.root / "outside").exists())
                self.assertFalse(list(self.dest.iterdir()))

    def test_inconsistent_cache_never_exports_a_different_part(self):
        for update in ("ordinal=7", "name='changed'", "size_bytes=5", "media_type='text/plain'"):
            with self.subTest(update=update):
                with self.db as db:
                    db.execute("UPDATE attachments SET " + update + " WHERE ordinal=0")
                self.assertIn("match", self.save(1, code=1).lower())
                self.assertFalse(list(self.dest.iterdir()))
                with self.db as db:
                    db.execute("""UPDATE attachments SET ordinal=0,name='附件.bin',size_bytes=4,
                               media_type='application/octet-stream' WHERE ordinal IN (0,7)""")

    def test_corrupt_encoding_or_truncated_mime_cannot_be_silently_recovered(self):
        for part, raw in ((1, RAW.replace(b"AP9B", b"A!P9B")),
                          (1, RAW.replace(b"Cg==", b"Cg=")),
                          (2, RAW.replace(b"=FF!", b"=G0!")),
                          (1, RAW.replace(b"base64", b"unknown")),
                          (1, RAW.split(b"--outer--")[0])):
            with self.subTest(part=part, tail=raw[-100:]), self.db as db:
                db.execute("UPDATE messages SET raw=?", (raw,))
                db.commit()
                self.assertIn("parse_error", self.save(part, code=1))
                self.assertFalse(list(self.dest.iterdir()))

    def test_rejects_extra_or_missing_metadata_even_after_the_selected_part(self):
        with self.db as db:
            db.execute("DELETE FROM attachments WHERE ordinal=2")
        self.assertIn("match", self.save(1, code=1))
        with self.db as db:
            db.execute("INSERT INTO attachments VALUES(42,2,'','application/octet-stream',3)")
            db.execute("INSERT INTO attachments VALUES(42,3,'extra','text/plain',1)")
        self.assertIn("match", self.save(1, code=1))
        self.assertFalse(list(self.dest.iterdir()))

    def test_write_failure_leaves_no_partial_or_temporary_file(self):
        self.assertIn("storage_error", self.save(1, code=1, before=limit_writes))
        self.assertFalse(list(self.dest.iterdir()))

    def test_missing_mail_missing_part_and_no_attachments(self):
        self.assertIn("mail_not_found", self.cli("attachment", "list", "--mail", 99, code=1))
        self.assertIn("part", self.save(4, code=1).lower())
        with self.db as db:
            db.execute("DELETE FROM attachments")
        self.assertIn("0 个", self.cli("attachment", "list", "--mail", 42))
        self.save(1, code=1)
        self.assertFalse(list(self.dest.iterdir()))

    def test_argument_errors(self):
        for args in (("list", "--mail", 0), ("list", "--mail", 42, "--part", 1),
                     ("save", "--mail", 42, "--part", 1),
                     ("save", "--mail", 42, "--mail", 42, "--part", 1, "--dir", self.dest),
                     ("save", "--mail", 42, "--part", 0, "--dir", self.dest),
                     ("save", "--mail", 42, "--part", "1x", "--dir", self.dest)):
            self.cli("attachment", *args, code=2)
        self.cli("--demo", "attachment", "list", "--mail", 42, code=2)
        self.assertFalse(list(self.dest.iterdir()))


if __name__ == "__main__":
    unittest.main()
