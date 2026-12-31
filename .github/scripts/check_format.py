"""Check changed C/C++ lines in a clean PR checkout and emit a git patch."""
import argparse
from difflib import SequenceMatcher
import os
from pathlib import Path
import re
import subprocess
import tempfile

HUNK = re.compile(rb"^@@ -[0-9,]+ \+(\d+)(?:,(\d+))? @@", re.M)
SOURCE = re.compile(r"toonz/sources/.*\.(?:c|cc|cpp|cxx|h|hh|hpp|hxx)$", re.S)


def git(*args):
    return subprocess.check_output(["git", "--literal-pathspecs", *args])


def ranges(diff):
    for match in HUNK.finditer(diff):
        start, count = int(match[1]), int(match[2] or 1)
        if count:
            yield range(start, start + count)


def check_lines(original, formatted, changed):
    # Only compare indentation when the statement survived formatting on
    # its own line. Wrapped arguments and aligned comments are advisory.
    lines = original.split(b"\n")
    after = formatted.split(b"\n")
    # Match statement text independently of leading/trailing whitespace.
    def statement(line):
        return b"".join(line.split())

    matcher = SequenceMatcher(None, list(map(statement, lines)),
                              list(map(statement, after)))
    expected = {i + k + 1: after[j + k] for i, j, size in matcher.get_matching_blocks()
                for k in range(size) if i + k + 1 in changed}
    previous = b""
    for number, line in enumerate(lines, 1):
        line = line.removesuffix(b"\r")
        code = line.lstrip(b" \t")
        indent = line[:len(line) - len(code)]
        if number in changed:
            if line.endswith((b" ", b"\t")):
                yield number, "Trailing whitespace"
            if b" " in indent and b"\t" in indent:
                yield number, "Mixed tabs and spaces in indentation"
            boundary = (not previous or previous.endswith((b"{", b";", b"}", b":"))
                        or code.startswith(b"}") or previous.startswith(b"#"))
            if (boundary and number in expected and code
                    and not code.startswith((b"//", b"/*", b"*", b"#"))):
                target = expected[number]
                if indent != target[:len(target) - len(target.lstrip(b" \t"))]:
                    yield number, "Incorrect block indentation"
        if not code:
            continue
        if not code.startswith((b"//", b"/*")):
            previous = code.split(b"//", 1)[0].strip()


def annotate(level, path, line, message):
    escaped = (path.replace("%", "%25").replace("\r", "%0D")
               .replace("\n", "%0A").replace(",", "%2C").replace(":", "%3A"))
    print(f"::{level} file={escaped},line={line}::{message}")


def make_patch(path, original, formatted):
    with tempfile.TemporaryDirectory() as tmp:
        for prefix, data in (("a", original), ("b", formatted)):
            target = Path(tmp, prefix, path)
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
        result = subprocess.run(
            ["git", "diff", "--no-index", "--no-prefix", "--no-color",
             "--", "a/" + path, "b/" + path], cwd=tmp, stdout=subprocess.PIPE)
        if result.returncode != 1:
            raise RuntimeError(f"Could not generate patch for {path!r}")
        return result.stdout


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base")
    parser.add_argument("head")
    parser.add_argument("patch", type=Path)
    args = parser.parse_args()
    base = git("merge-base", args.base, args.head).strip().decode()
    paths = git("diff", "--name-only", "--diff-filter=ACMR", "-z", base, args.head)
    errors = 0
    patch = bytearray()
    for path in map(os.fsdecode, paths.split(b"\0")):
        if not SOURCE.fullmatch(path) or Path(path).is_symlink():
            continue
        diff = git("diff", "--no-color", "-U0", base, args.head, "--", path)
        spans = list(ranges(diff))
        if not spans:
            continue
        flags = [f"--lines={s.start}:{s.stop - 1}" for s in spans]
        print(f"Checking {path!r} {' '.join(flags)}", flush=True)
        original = Path(path).read_bytes()
        formatted = subprocess.check_output(
            [os.getenv("CLANG_FORMAT", "clang-format-14"), "--style=file",
             *flags, path])
        changed = {i for span in spans for i in span}
        for number, message in check_lines(original, formatted, changed):
            annotate("error", path, number, message)
            errors += 1
        if original != formatted:
            annotate("warning", path, spans[0].start,
                     "Formatting differs. Review the clang-format patch artifact.")
            patch.extend(make_patch(path, original, formatted))
    if patch:
        args.patch.write_bytes(patch)
    print(f"{errors} blocking whitespace issue(s)")
    return int(bool(errors))


if __name__ == "__main__":
    raise SystemExit(main())
