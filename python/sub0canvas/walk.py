"""Walk a pinned repository and summarize its outlines without loading Qt."""

import argparse
from pathlib import Path

from . import BrowseSession, FileStatus


def walk(session):
    """Yield file results in depth-first tree order."""
    def visit(folder):
        cursor = 0
        while cursor is not None:
            page = session.tree(folder, cursor)
            for entry in page.entries:
                path = f"{folder}/{entry.name}" if folder else entry.name
                if entry.folder:
                    yield from visit(path)
                else:
                    yield session.file(path)
            cursor = page.next

    yield from visit("")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("repository", type=Path)
    parser.add_argument("revision", nargs="?", default="HEAD")
    parser.add_argument("--backend", choices=("auto", "cli", "libgit2"), default="auto")
    args = parser.parse_args()
    with BrowseSession(args.repository, args.revision, args.backend) as session:
        counts = {"files": 0, "text_files": 0, "blocks": 0, "bytes": 0}
        for file in walk(session):
            counts["files"] += 1
            counts["text_files"] += file.status == FileStatus.TEXT
            counts["blocks"] += len(file.blocks)
            counts["bytes"] += file.bytes
        print(f"{session.revision} ({session.backend})")
        print(", ".join(f"{value:,} {name.replace('_', ' ')}" for name, value in counts.items()))


if __name__ == "__main__":
    main()
