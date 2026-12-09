import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest

from sub0canvas import BrowseError, BrowseSession, FileStatus
from sub0canvas.walk import walk


def git(repo, *args):
    return subprocess.check_output(
        ["git", "-C", str(repo), "-c", "user.name=Test", "-c", "user.email=test@example.test", "-c", "core.autocrlf=false", *args],
        text=True,
    ).strip()


def fixture(repo):
    git(repo, "init", "--quiet")
    (repo / "src").mkdir()
    (repo / "src" / "math.cpp").write_bytes(b"// caf\xc3\xa9\r\nint f() { return 1; }\r\n")
    (repo / "src" / "binary.bin").write_bytes(b"a\x00b")
    (repo / "src" / "large.txt").write_bytes(b"x" * (256 * 1024 + 1))
    (repo / "src" / "notes.md").write_text("# Heading\n\nTest note.\n", encoding="utf-8")
    (repo / "wide").mkdir()
    for index in range(128, 257):
        (repo / "wide" / str(index)).touch()
    git(repo, "add", ".")
    git(repo, "commit", "--quiet", "-m", "first")
    return git(repo, "rev-parse", "HEAD")


class BrowseContract(unittest.TestCase):
    def test_session_and_owned_results(self):
        self.assertNotIn("PySide6", sys.modules)
        with TemporaryDirectory() as directory:
            repo = Path(directory)
            revision = fixture(repo)
            with BrowseSession(repo, backend="auto") as session:
                self.assertEqual(session.revision, revision)
                (repo / "src" / "math.cpp").write_text("int f() { return 2; }\n", encoding="utf-8")
                git(repo, "commit", "--quiet", "-am", "second")
                self.assertEqual([entry.name for entry in session.tree().entries], ["src", "wide"])
                self.assertIsNone(session.tree("", 2).next)
                page = session.tree("wide")
                self.assertEqual((len(page.entries), page.next), (128, 128))
                last = session.tree("wide", page.next)
                self.assertEqual(([entry.name for entry in last.entries], last.next), (["256"], None))
                with self.assertRaises(IndexError):
                    session.tree("wide", 130)
                with self.assertRaises(ValueError):
                    session.file("../math.cpp")
                with self.assertRaises(BrowseError):
                    session.tree("missing")
                self.assertEqual(session.file("missing").status, FileStatus.UNAVAILABLE)
                self.assertEqual(session.file("src/binary.bin").status, FileStatus.BINARY)
                large = session.file("src/large.txt")
                self.assertEqual((large.status, large.bytes, large.blocks), (FileStatus.OVERSIZED, 256 * 1024 + 1, []))
                file = session.file(Path("src/math.cpp"))
                self.assertEqual(file.status, FileStatus.TEXT)
                self.assertEqual(file.text, "// café\r\nint f() { return 1; }\r\n")
                self.assertEqual([(block.first, block.last) for block in file.blocks], [(1, 2)])
                self.assertEqual(file.blocks[0].reference, f"`src/math.cpp#f` (lines 1-2, rev {revision[:12]})")
                self.assertEqual(len(list(walk(session))), 133)
                if session.backend == "libgit2":
                    self.assertEqual(session.stats().git_commands, 0)
            with self.assertRaises(BrowseError):
                session.tree()
            self.assertIn("return 1", file.text)
            self.assertEqual(file.blocks[0].first, 1)
            with self.assertRaises(BrowseError):
                BrowseSession(repo, "missing")
            with BrowseSession(repo) as cli:
                self.assertEqual(cli.backend, "cli")
                self.assertIn("return 2", cli.file("src/math.cpp").text)

    @unittest.skipIf(os.name == "nt", "requires Git paths with arbitrary bytes")
    def test_non_utf8_git_path(self):
        with TemporaryDirectory() as directory:
            repo = Path(directory)
            fixture(repo)
            name = os.fsdecode(b"raw-\xff.txt")
            (repo / name).write_text("kept", encoding="utf-8")
            source = os.fsdecode(b"raw-\xff.cpp")
            (repo / source).write_text("int f() { return 1; }\n", encoding="utf-8")
            git(repo, "add", ".")
            git(repo, "commit", "--quiet", "-m", "raw path")
            with BrowseSession(repo, backend="auto") as session:
                self.assertIn(name, [entry.name for entry in session.tree().entries])
                self.assertEqual(session.file(name).text, "kept")
                # A block reference names its file by the same bytes.
                self.assertIn(source + "#f", session.file(source).blocks[0].reference)


if __name__ == "__main__":
    unittest.main()
