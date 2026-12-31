"""Integration tests using the CI formatter and a temporary repository."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

SCRIPT = Path(__file__).with_name("check_format.py").resolve()
STYLE = SCRIPT.parents[2] / "toonz/sources/.clang-format"


class FormattingTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.file = self.root / "toonz/sources/example file.cpp"
        self.file.parent.mkdir(parents=True)
        self.file.with_name(".clang-format").write_bytes(STYLE.read_bytes())
        self.patch = self.root / "fix.patch"
        self.git("init", "-q")
        self.commit("int legacy;   \n")

    def git(self, *args):
        return subprocess.check_output(
            ["git", "-c", "user.name=Test", "-c", "user.email=test@example.org",
             *args], cwd=self.root)

    def commit(self, source):
        self.file.write_text(source)
        self.git("add", ".")
        self.git("commit", "-qm", "fixture")

    def check(self, status, base="HEAD~", **env):
        result = subprocess.run(
            [sys.executable, SCRIPT, base, "HEAD", self.patch], cwd=self.root,
            env={**os.environ, **env}, capture_output=True, text=True)
        self.assertEqual(result.returncode, status, result.stderr + result.stdout)
        self.assertFalse(self.git("diff"))
        return result.stdout

    def test_suggestions(self):
        self.commit("int legacy;   \nint x=1;\nint longer = 2;   // note\n"
                    "void example(int first,\n int second);\n")
        self.assertIn("::warning", self.check(0))
        self.git("apply", "--check", self.patch)

    def test_blockers(self):
        self.commit("void example() {\n     int x = 1;\n \tint y = 2;  \n"
                    "  return;\n}\n")
        log = self.check(1)
        self.assertIn("line=2::Incorrect block indentation", log)
        self.assertIn("line=3::Mixed tabs", log)
        self.assertIn("line=3::Trailing whitespace", log)
        self.git("apply", "--check", self.patch)

    def test_base_only_and_deleted_lines(self):
        start = self.git("rev-parse", "HEAD").decode().strip()
        self.commit("int target;   \n")
        target = self.git("rev-parse", "HEAD").decode().strip()
        self.git("checkout", "-q", "--detach", start)
        self.commit("")
        self.check(0, target, CLANG_FORMAT="must-not-run")
        self.assertFalse(self.patch.exists())

    def test_missing_formatter_fails(self):
        self.commit("int x;\n")
        self.assertIn("Checking", self.check(1, CLANG_FORMAT="missing-formatter"))


if __name__ == "__main__":
    unittest.main()
