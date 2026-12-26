#!/usr/bin/env python3
"""Measure and validate pinned Git walks on both Qt frontends."""

import argparse
import json
import math
import os
from pathlib import Path, PurePosixPath
import statistics
import subprocess
import time

from PySide6.QtCore import QCoreApplication, QEventLoop, Qt
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication

from sub0canvas.viewer import BLOCK, KIND, PATH, Viewer, apply_style


def elapsed(start):
    return (time.perf_counter() - start) * 1000


def wait_for(condition):
    started = time.perf_counter()
    while not condition():
        if elapsed(started) > 5000:
            raise RuntimeError("Timed out waiting for the Python desktop view")
        QCoreApplication.processEvents(QEventLoop.ProcessEventsFlag.AllEvents, 1)
        time.sleep(0.00005)


def python_walk(repo, revision):
    app = QApplication([])
    apply_style(app)
    viewer = Viewer("libgit2")
    viewer.show()
    result = {"frontend": "python", "paintBoundary": "Qt widget repaint",
              **{name: [] for name in ("files", "folders", "folderPaint", "filePaint", "blockPaint")}}

    def blocks(parent):
        for row in range(parent.childCount()):
            item = parent.child(row)
            if not item.text(1):
                continue
            started = time.perf_counter()
            viewer.outline.scrollToItem(item)
            if item.childCount():
                item.setExpanded(True)
            else:
                viewer.outline.setCurrentItem(item)
            if viewer.source.textCursor().blockNumber() + 1 != item.data(0, BLOCK).first:
                raise RuntimeError("Block selection did not reach its source range")
            viewer.source.viewport().repaint()
            viewer.outline.viewport().repaint()
            result["blockPaint"].append(elapsed(started))
            blocks(item)
            item.setExpanded(False)

    def folder(parent):
        while parent.childCount():
            last = parent.child(parent.childCount() - 1)
            if last.data(0, KIND) != "page":
                break
            count = parent.childCount()
            viewer.files.setCurrentItem(last)
            QTest.keyClick(viewer.files, Qt.Key.Key_Return)
            wait_for(lambda: parent.childCount() != count or parent.child(parent.childCount() - 1) is not last)
        children = sorted((parent.child(row) for row in range(parent.childCount())),
                          key=lambda item: item.data(0, KIND) != "folder")
        for item in children:
            path = os.fsdecode(bytes(item.data(0, PATH)))
            started = time.perf_counter()
            if item.data(0, KIND) == "folder":
                viewer.files.scrollToItem(item)
                item.setExpanded(True)
                wait_for(lambda: item.childCount() > 0)
                viewer.files.viewport().repaint()
                result["folderPaint"].append(elapsed(started))
                result["folders"].append(path)
                folder(item)
            else:
                viewer.files.setCurrentItem(item)
                wait_for(lambda: viewer.current_file is not None and viewer.current_file.path == path)
                viewer.files.viewport().repaint()
                viewer.source.viewport().repaint()
                viewer.outline.viewport().repaint()
                result["filePaint"].append(elapsed(started))
                result["files"].append(path)
                blocks(viewer.outline.invisibleRootItem())

    try:
        started = time.perf_counter()
        viewer.open_repository(repo, revision)
        wait_for(lambda: viewer.files.topLevelItemCount() > 0)
        viewer.files.viewport().repaint()
        result.update(rootPaint=elapsed(started), revision=viewer.revision, backend=viewer.feedback.text())
        started = time.perf_counter()
        folder(viewer.files.invisibleRootItem())
        result["elapsedMs"] = elapsed(started)
    finally:
        viewer.close()
    return result


def git_truth(repo, revision):
    entries = subprocess.check_output(["git", "-C", str(repo), "ls-tree", "-r", "-z", "--end-of-options", revision]).split(b"\0")
    files = sorted(os.fsdecode(entry.split(b"\t", 1)[1]) for entry in entries
                   if entry.startswith((b"100644 blob ", b"100755 blob ")))
    folders = {str(parent) for name in files for parent in PurePosixPath(name).parents if str(parent) != "."}
    return files, sorted(folders)


def summary(result):
    def percentiles(series):
        if not series:
            return None
        return {"p50": statistics.median(series), "p95": sorted(series)[math.ceil(0.95 * len(series)) - 1]}

    return {"frontend": result["frontend"], "elapsedMs": result["elapsedMs"],
            "rootPaint": result["rootPaint"], "files": len(result["files"]), "folders": len(result["folders"]),
            "blocks": len(result["blockPaint"]), **{key: percentiles(result[key])
                                                  for key in ("folderPaint", "filePaint", "blockPaint")}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("repository", type=Path)
    parser.add_argument("revision")
    parser.add_argument("--native", type=Path, required=True, help="path to sub0canvas_desktop_walk")
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--web", type=Path, help="optional JSON result from wasm/browser.mjs --walk")
    args = parser.parse_args()
    revision = subprocess.check_output(["git", "-C", str(args.repository), "rev-parse", "--verify", "--end-of-options",
                                        args.revision + "^{commit}"], text=True).strip()
    files, folders = git_truth(args.repository, revision)
    native = json.loads(subprocess.check_output([args.native.resolve(), args.repository, revision], text=True))
    results = [native, python_walk(args.repository, revision)]
    if any("libgit2" not in result["backend"] for result in results):
        raise RuntimeError("Both Qt frontends must be built with libgit2 for this comparison")
    if args.web:
        web = json.loads(args.web.read_text(encoding="utf-8"))
        if web["revision"] != revision or web["blockPaintInterval"] != 1:
            raise ValueError("The Web report must use the same revision and paint every block")
        for arm in web["results"]:
            results.append({**arm, "revision": revision, "frontend": "web-" + arm["summary"]["mode"],
                            "paintBoundary": "browser animation frame", "rootPaint": arm["summary"]["rootPaint"]})
    for result in results:
        if result["revision"] != revision or sorted(result["files"]) != files or sorted(result["folders"]) != folders:
            raise ValueError(f"{result['frontend']} did not visit the pinned Git tree")
        if len(result["blockPaint"]) != len(native["blockPaint"]):
            raise ValueError(f"{result['frontend']} did not paint the same number of blocks")
        print(json.dumps(summary(result)))
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps({"revision": revision, "results": results}, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
