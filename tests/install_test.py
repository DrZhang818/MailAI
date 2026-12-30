"""在临时前缀验收新旧命令，不更改系统目录。"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

with tempfile.TemporaryDirectory() as prefix:
    subprocess.run([sys.argv[1], "--install", sys.argv[2], "--prefix", prefix], check=True)
    env = {"HOME": prefix, "PATH": os.environ["PATH"]}
    for binary in [Path(prefix) / "bin/mailai", Path(prefix) / "bin/mail_assistant", Path(sys.argv[3])]:
        result = subprocess.run([binary, "--demo", "find", "--account", "qq"],
                                env=env, check=True, capture_output=True)
        assert "实习通知" in result.stdout.decode()
