import importlib.util
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

if importlib.util.find_spec("PySide6") is None:
    sys.exit(77)

from PySide6.QtCore import Qt
from PySide6.QtGui import QTextDocumentFragment
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication, QDockWidget, QLabel

from sub0canvas.viewer import BLOCK, Viewer, apply_style
from test_browse import fixture, git


def wait_for(condition):
    for _ in range(500):
        if condition():
            return
        QTest.qWait(10)
    raise AssertionError("Timed out waiting for viewer state")


def child(parent, name):
    return next((parent.child(i) for i in range(parent.childCount()) if parent.child(i).text(0) == name), None)


def main():
    app = QApplication([])
    apply_style(app)
    with TemporaryDirectory() as directory:
        repo = Path(directory)
        expected = fixture(repo)
        window = Viewer()
        try:
            window.enable_block_details()

            def broken():
                raise RuntimeError("test extension")

            window.context.register_command("Fail for test", broken)
            window.extensions_menu().actions()[-1].trigger()
            assert "test extension" in window.feedback.text()
            window.show()
            window.open_repository(repo, "missing")
            wait_for(lambda: "unavailable" in window.source.placeholderText())
            window.ref.setText("HEAD")
            QTest.keyClick(window.ref, Qt.Key.Key_Return)
            root = window.files.invisibleRootItem()
            wait_for(lambda: child(root, "src") is not None)
            assert window.revision == expected
            (repo / "src" / "math.cpp").write_text("int f() { return 2; }\n", encoding="utf-8")
            git(repo, "commit", "--quiet", "-am", "second")
            src = child(root, "src")
            assert src.childCount() == 0
            window.files.setCurrentItem(src)
            QTest.keyClick(window.files, Qt.Key.Key_Right)
            wait_for(lambda: child(src, "math.cpp") is not None)
            window.files.setCurrentItem(child(src, "notes.md"))
            window.files.setCurrentItem(child(src, "math.cpp"))
            wait_for(lambda: "return 1" in window.source.toPlainText())
            assert window.source.toPlainText().startswith("// café\n")
            block = window.outline.topLevelItem(0)
            window.outline.setCurrentItem(block)
            assert window.source.textCursor().blockNumber() == 0
            assert window.source.extraSelections()
            # A tooltip holds repository text as text: never as markup for Qt to draw and load from.
            tip = block.toolTip(0)
            assert tip.startswith("<p") and QTextDocumentFragment.fromHtml(tip).toPlainText() == block.data(0, BLOCK).signature
            QTest.keyClick(window.outline, Qt.Key.Key_Right)
            assert block.isExpanded()
            dock = window.findChild(QDockWidget)
            assert dock is not None and "Lines 1–2" in dock.findChild(QLabel).text()
            replies = []
            window.context.read_file("src/notes.md", replies.append)
            wait_for(lambda: bool(replies))
            assert replies[0].blocks[0].name == "Heading"
            window.files.setCurrentItem(child(src, "binary.bin"))
            wait_for(lambda: "Binary file" in window.source.placeholderText())
            wide = child(root, "wide")
            wide.setExpanded(True)
            wait_for(lambda: child(wide, "Load more…") is not None)
            page = child(wide, "Load more…")
            window.files.scrollToItem(page)
            QTest.mouseClick(window.files.viewport(), Qt.MouseButton.LeftButton,
                             pos=window.files.visualItemRect(page).center())
            wait_for(lambda: child(wide, "256") is not None)
            assert child(wide, "Load more…") is None
            window.open_repository(repo)
            window.open_repository(repo, "missing")
            window.open_repository(repo)
            wait_for(lambda: bool(window.revision and window.revision != expected))
        finally:
            window.close()


if __name__ == "__main__":
    main()
