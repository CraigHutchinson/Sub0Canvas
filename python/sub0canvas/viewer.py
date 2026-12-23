"""PySide6 viewer for a pinned local Git revision."""

import argparse
import os
from concurrent.futures import ThreadPoolExecutor
from html import escape
from pathlib import Path

from PySide6.QtCore import QByteArray, QObject, QRect, Qt, Signal
from PySide6.QtGui import QColor, QFontDatabase, QKeySequence, QPainter, QPalette, QShortcut, QTextCursor, QTextFormat
from PySide6.QtWidgets import (
    QApplication, QDockWidget, QFileDialog, QFrame, QHBoxLayout, QHeaderView, QLabel, QMenu,
    QLineEdit, QMainWindow, QPlainTextEdit, QPushButton, QSplitter, QStyle,
    QSizePolicy, QTreeWidget, QTreeWidgetItem, QVBoxLayout, QWidget, QTextEdit,
)

from . import BrowseSession, FileStatus


PATH = Qt.ItemDataRole.UserRole
KIND, CURSOR, BLOCK = PATH + 1, PATH + 2, PATH + 3


def plain_tip(text):
    # Qt takes a tooltip that looks like markup for markup, which would draw a heading or a signature and load what it names.
    return "<p style='white-space:pre-wrap'>" + escape(text, quote=False) + "</p>"


def display(text):
    # Qt accepts Unicode text. Keep the original filesystem key in the item role.
    return text.encode("utf-8", errors="replace").decode("utf-8")


def apply_style(app):
    app.setStyle("Fusion")
    palette = QPalette()
    colors = {
        "Window": "#1b1d20", "WindowText": "#e3e5e7", "Base": "#222529",
        "AlternateBase": "#2a2d32", "Text": "#e3e5e7", "Button": "#282b2f",
        "ButtonText": "#e3e5e7", "Highlight": "#4b3c32", "HighlightedText": "#fff0e1",
        "PlaceholderText": "#90969e",
    }
    for role, color in colors.items():
        palette.setColor(getattr(QPalette.ColorRole, role), QColor(color))
    app.setPalette(palette)
    font = app.font()
    font.setPointSize(10)
    app.setFont(font)
    app.setStyleSheet(Path(__file__).with_name("desktop.qss").read_text(encoding="utf-8"))


class _Gutter(QWidget):
    def paintEvent(self, event):
        self.parentWidget().draw_numbers(self)


class SourceView(QPlainTextEdit):
    def __init__(self):
        super().__init__()
        self.setObjectName("source")
        self.setAccessibleName("Source code")
        self.setReadOnly(True)
        self.setLineWrapMode(QPlainTextEdit.LineWrapMode.NoWrap)
        self.setFrameShape(QFrame.Shape.NoFrame)
        font = QFontDatabase.systemFont(QFontDatabase.SystemFont.FixedFont)
        font.setPointSizeF(10.5)
        self.setFont(font)
        self.gutter = _Gutter(self)
        self.gutter.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents)
        self.blockCountChanged.connect(self._size_gutter)
        self.updateRequest.connect(self._update_gutter)
        self._size_gutter()

    def _size_gutter(self):
        width = 25 + self.fontMetrics().horizontalAdvance("0") * len(str(self.blockCount()))
        self.setViewportMargins(width, 0, 0, 0)
        rect = self.contentsRect()
        self.gutter.setGeometry(QRect(rect.left(), rect.top(), width, rect.height()))

    def _update_gutter(self, rect, dy):
        if dy:
            self.gutter.scroll(0, dy)
        else:
            self.gutter.update(0, rect.y(), self.gutter.width(), rect.height())

    def resizeEvent(self, event):
        super().resizeEvent(event)
        if hasattr(self, "gutter"):
            self._size_gutter()

    def draw_numbers(self, gutter):
        painter = QPainter(gutter)
        painter.fillRect(gutter.rect(), QColor("#202327"))
        painter.setPen(QColor("#303439"))
        painter.drawLine(gutter.width() - 1, 0, gutter.width() - 1, gutter.height())
        painter.setPen(QColor("#90969e"))
        if self.document().isEmpty():
            return
        line = self.firstVisibleBlock()
        while line.isValid():
            top = round(self.blockBoundingGeometry(line).translated(self.contentOffset()).top())
            if top >= gutter.height():
                break
            if line.isVisible():
                painter.drawText(0, top, gutter.width() - 12, self.fontMetrics().height(),
                                 Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter, str(line.blockNumber() + 1))
            line = line.next()

    def select_block(self, block):
        start = self.document().findBlockByNumber(block.first - 1)
        end = self.document().findBlockByNumber(block.last - 1)
        if not (start.isValid() and end.isValid()):
            return
        cursor = QTextCursor(start)
        self.setTextCursor(cursor)
        self.centerCursor()
        next_line = end.next()
        position = next_line.position() if next_line.isValid() else end.position() + end.length() - 1
        cursor.setPosition(position, QTextCursor.MoveMode.KeepAnchor)
        highlight = QTextEdit.ExtraSelection()
        highlight.cursor = cursor
        highlight.format.setBackground(QColor("#3e352d"))
        highlight.format.setProperty(QTextFormat.Property.FullWidthSelection, True)
        self.setExtraSelections([highlight])


def _pane(title, content):
    panel = QFrame()
    panel.setObjectName("pane")
    layout = QVBoxLayout(panel)
    layout.setContentsMargins(0, 0, 0, 0)
    layout.setSpacing(0)
    header = QWidget()
    header.setObjectName("paneHeader")
    row = QHBoxLayout(header)
    row.setContentsMargins(13, 0, 13, 0)
    row.setSpacing(12)
    name = QLabel(title)
    name.setProperty("caption", True)
    detail = QLabel()
    detail.setObjectName("detail")
    detail.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Preferred)
    detail.setTextFormat(Qt.TextFormat.PlainText)
    detail.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
    row.addWidget(name)
    row.addWidget(detail, 1)
    layout.addWidget(header)
    layout.addWidget(content, 1)
    return panel, detail


def _tree(name):
    tree = QTreeWidget()
    tree.setObjectName(name)
    tree.setAccessibleName(name)
    tree.setFrameShape(QFrame.Shape.NoFrame)
    tree.setUniformRowHeights(True)
    tree.setIndentation(17)
    tree.setHeaderHidden(True)
    tree.setHorizontalScrollMode(QTreeWidget.ScrollMode.ScrollPerPixel)
    return tree


class ViewerContext:
    """Read-only session and selection access for the bundled extension."""

    def __init__(self, viewer):
        self._viewer = viewer
        self._selection_callbacks = []

    @property
    def revision(self):
        return self._viewer.revision

    @property
    def file(self):
        return self._viewer.current_file

    @property
    def block(self):
        return self._viewer.current_block

    def on_selection_changed(self, callback):
        self._selection_callbacks.append(callback)

    def register_command(self, label, callback):
        menu = self._viewer.extensions_menu()
        action = menu.addAction(label)
        action.triggered.connect(lambda: self._viewer.run_extension(callback))

    def register_panel(self, title, factory):
        panel = QDockWidget(title, self._viewer)
        panel.setWidget(factory())
        self._viewer.addDockWidget(Qt.DockWidgetArea.RightDockWidgetArea, panel)
        self._viewer.extensions_menu().addAction(panel.toggleViewAction())

    def read_file(self, path, callback):
        self._viewer.submit(lambda: self._viewer.session.file(path),
                            lambda result: self._viewer.run_extension(lambda: callback(result)))

    def read_tree(self, path, cursor, callback):
        self._viewer.submit(lambda: self._viewer.session.tree(path, cursor),
                            lambda result: self._viewer.run_extension(lambda: callback(result)))

    def _selection_changed(self):
        for callback in tuple(self._selection_callbacks):
            self._viewer.run_extension(callback)


class _Replies(QObject):
    ready = Signal(object)


class Viewer(QMainWindow):
    def __init__(self, backend="auto"):
        super().__init__()
        self.setWindowTitle("Sub0Canvas")
        self.setMinimumSize(770, 480)
        self.resize(1280, 800)
        self._executor = ThreadPoolExecutor(max_workers=1, thread_name_prefix="canvas-browse")
        self._replies = _Replies(self)
        self._replies.ready.connect(self._finish, Qt.ConnectionType.QueuedConnection)
        self._version = 0
        self._file_version = 0
        self._closing = False
        self._pending_folders = set()
        self._pending_file = None
        self._extensions = None
        self.session = None
        self.revision = ""
        self.current_file = None
        self.current_block = None
        self.context = ViewerContext(self)
        self._backend = backend

        surface = QWidget()
        surface.setObjectName("surface")
        layout = QVBoxLayout(surface)
        layout.setContentsMargins(16, 14, 16, 10)
        layout.setSpacing(10)
        toolbar = QHBoxLayout()
        toolbar.setSpacing(8)
        brand = QLabel("Sub0Canvas")
        brand.setObjectName("brand")
        toolbar.addWidget(brand)
        toolbar.addSpacing(10)
        repository_label = QLabel("&Repository")
        self.repository = QLineEdit()
        self.repository.setObjectName("repository")
        self.repository.setPlaceholderText("Local repository path")
        repository_label.setBuddy(self.repository)
        toolbar.addWidget(repository_label)
        toolbar.addWidget(self.repository, 1)
        browse = QPushButton("Browse…")
        browse.setToolTip("Choose a repository folder (Ctrl+O)")
        toolbar.addWidget(browse)
        toolbar.addSpacing(8)
        revision_label = QLabel("Re&vision")
        self.ref = QLineEdit("HEAD")
        self.ref.setObjectName("revision")
        self.ref.setFixedWidth(112)
        revision_label.setBuddy(self.ref)
        toolbar.addWidget(revision_label)
        toolbar.addWidget(self.ref)
        open_button = QPushButton("Open")
        open_button.setObjectName("openButton")
        toolbar.addWidget(open_button)
        layout.addLayout(toolbar)

        self.files = _tree("Files")
        self.files.setMinimumWidth(150)
        self.files.header().setSectionResizeMode(QHeaderView.ResizeMode.ResizeToContents)
        self.source = SourceView()
        self.source.setMinimumWidth(270)
        self.outline = _tree("Blocks")
        self.outline.setMinimumWidth(150)
        self.outline.setColumnCount(2)
        self.outline.header().setStretchLastSection(False)
        self.outline.header().setSectionResizeMode(0, QHeaderView.ResizeMode.Stretch)
        self.outline.header().setSectionResizeMode(1, QHeaderView.ResizeMode.ResizeToContents)
        panels = QSplitter(Qt.Orientation.Horizontal)
        panels.setChildrenCollapsible(False)
        panels.setHandleWidth(8)
        files_pane, detail = _pane("FILES", self.files)
        detail.hide()
        source_pane, self.file_path = _pane("SOURCE", self.source)
        self.file_path.setObjectName("filePath")
        outline_pane, self.outline_count = _pane("BLOCKS", self.outline)
        self.outline_count.setAlignment(Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter)
        for index, pane in enumerate((files_pane, source_pane, outline_pane)):
            panels.addWidget(pane)
            panels.setStretchFactor(index, 1)
        panels.setSizes([235, 700, 265])
        layout.addWidget(panels, 1)
        status = QHBoxLayout()
        self.commit = QLabel()
        self.commit.setObjectName("commit")
        self.commit.setFont(QFontDatabase.systemFont(QFontDatabase.SystemFont.FixedFont))
        self.commit.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
        self.feedback = QLabel()
        self.feedback.setObjectName("feedback")
        self.feedback.setTextFormat(Qt.TextFormat.PlainText)
        status.addWidget(self.commit)
        status.addStretch()
        status.addWidget(self.feedback)
        layout.addLayout(status)
        self.setCentralWidget(surface)

        browse.clicked.connect(self.choose_repository)
        shortcut = QShortcut(QKeySequence.StandardKey.Open, self)
        shortcut.activated.connect(self.choose_repository)
        open_button.clicked.connect(self._reopen)
        self.repository.returnPressed.connect(self._reopen)
        self.ref.returnPressed.connect(self._reopen)
        self.files.itemExpanded.connect(self._expand_folder)
        self.files.itemClicked.connect(self._load_more)
        self.files.itemActivated.connect(self._load_more)
        self.files.currentItemChanged.connect(self._select_file)
        self.outline.itemExpanded.connect(self._select_block)
        self.outline.currentItemChanged.connect(self._select_block)
        # A block is pointed at from its row or from any line of its source: both menus copy the same reference.
        self.outline.setContextMenuPolicy(Qt.ContextMenuPolicy.CustomContextMenu)
        self.outline.customContextMenuRequested.connect(self._outline_menu)
        self.source.setContextMenuPolicy(Qt.ContextMenuPolicy.CustomContextMenu)
        self.source.customContextMenuRequested.connect(self._source_menu)
        self._clear_file("Open a repository, then select a file.")

    def extensions_menu(self):
        if self._extensions is None:
            self._extensions = self.menuBar().addMenu("Extensions")
        return self._extensions

    def run_extension(self, callback):
        try:
            return callback()
        except Exception as error:
            self.feedback.setText(f"Extension failed: {error}")

    def enable_block_details(self):
        from .selection_panel import register
        self.run_extension(lambda: register(self.context))

    def submit(self, operation, receive, failed=None):
        version = self._version

        def run():
            if version != self._version or self._closing:
                return
            try:
                result = operation()
            except Exception as error:
                self._replies.ready.emit((version, failed, None, str(error)))
            else:
                self._replies.ready.emit((version, receive, result, None))

        return self._executor.submit(run)

    def _finish(self, reply):
        version, callback, result, error = reply
        if version != self._version or self._closing:
            return
        if error is None:
            callback(result)
        elif callback is not None:
            callback(error)
        else:
            self.feedback.setText(error)

    def closeEvent(self, event):
        self._closing = True
        self._version += 1
        self._executor.shutdown(wait=True, cancel_futures=True)
        if self.session:
            self.session.close()
        super().closeEvent(event)

    def choose_repository(self):
        path = QFileDialog.getExistingDirectory(self, "Open local Git repository", self.repository.text())
        if path:
            self.open_repository(path, self.ref.text())

    def _reopen(self):
        self.open_repository(self.repository.text(), self.ref.text())

    def open_repository(self, path, revision="HEAD"):
        if not str(path).strip():
            self.repository.setFocus()
            self.feedback.setText("Enter a local Git repository path.")
            return
        path = Path(path).absolute()
        revision = revision.strip() or "HEAD"
        self.repository.setText(str(path))
        self.ref.setText(revision)
        self._version += 1
        self._pending_folders.clear()
        self.files.clear()
        self.commit.clear()
        self.commit.setToolTip("")
        self.revision = ""
        self._clear_file("Opening repository…")
        self.feedback.clear()

        def open_session():
            if self.session:
                self.session.close()
                self.session = None
            self.session = BrowseSession(path, revision, self._backend)
            return self.session.revision, self.session.backend

        def ready(result):
            self.revision, backend = result
            self.commit.setText(self.revision[:12])
            self.commit.setToolTip(self.revision)
            self._clear_file("Select a file to view its source.")
            self.feedback.setText("Read-only · " + ("libgit2" if backend == "libgit2" else "Git CLI"))
            self._load_page(None, 0)

        def failed(error):
            self._clear_file("Repository or revision unavailable.")
            self.feedback.setText(error)

        self.submit(open_session, ready, failed)

    def _expand_folder(self, item):
        if item.data(0, KIND) == "folder" and item.childCount() == 0:
            self._load_page(item, 0)

    def _load_more(self, item):
        if item.data(0, KIND) == "page":
            self._load_page(item.parent(), item.data(0, CURSOR))

    def _load_page(self, folder, cursor):
        path = "" if folder is None else os.fsdecode(bytes(folder.data(0, PATH)))
        if path in self._pending_folders:
            return
        self._pending_folders.add(path)

        def loaded(page):
            self._pending_folders.discard(path)
            root = folder if folder is not None else self.files.invisibleRootItem()
            if cursor:
                root.takeChild(root.childCount() - 1)
            for entry in page.entries:
                item = QTreeWidgetItem(root, [display(entry.name)])
                item.setData(0, PATH, QByteArray(os.fsencode(f"{path}/{entry.name}" if path else entry.name)))
                item.setData(0, KIND, "folder" if entry.folder else "file")
                icon = QStyle.StandardPixmap.SP_DirIcon if entry.folder else QStyle.StandardPixmap.SP_FileIcon
                item.setIcon(0, self.style().standardIcon(icon))
                if entry.folder:
                    item.setChildIndicatorPolicy(QTreeWidgetItem.ChildIndicatorPolicy.ShowIndicator)
            if page.next is not None:
                more = QTreeWidgetItem(root, ["Load more…"])
                more.setData(0, KIND, "page")
                more.setData(0, CURSOR, page.next)
                more.setForeground(0, QColor("#d0a77f"))
            elif folder is not None:
                folder.setChildIndicatorPolicy(QTreeWidgetItem.ChildIndicatorPolicy.DontShowIndicatorWhenChildless)

        def failed(error):
            self._pending_folders.discard(path)
            self.feedback.setText(error)

        self.submit(lambda: self.session.tree(path, cursor), loaded, failed)

    def _select_file(self, item, previous=None):
        if item is None or item.data(0, KIND) != "file":
            return
        path = os.fsdecode(bytes(item.data(0, PATH)))
        self._file_version += 1
        selection = self._file_version
        if self._pending_file:
            self._pending_file.cancel()
        self._clear_file("Loading source…")
        self.file_path.setText(display(path))
        self.file_path.setToolTip(plain_tip(display(path)))

        def loaded(file):
            if self._file_version == selection:
                self._show_file(file)

        def failed(error):
            if self._file_version == selection:
                self.source.setPlaceholderText(error)

        self._pending_file = self.submit(lambda: self.session.file(path), loaded, failed)

    def _show_file(self, file):
        self.current_file = file
        if file.status == FileStatus.TEXT:
            self.source.setPlaceholderText("Empty file." if not file.text else "")
            self.source.setPlainText(file.text)
            blocks = file.blocks
            note = {"legacy": " · legacy outliner", "none": " · no outliner"}.get(file.support, "")
            self.outline_count.setText(f"{len(blocks)}{note}")
            ancestors = []
            for block in blocks:
                while ancestors:
                    parent_block = ancestors[-1].data(0, BLOCK)
                    if (parent_block.first <= block.first and parent_block.last >= block.last
                            and (parent_block.first < block.first or parent_block.last > block.last)):
                        break
                    ancestors.pop()
                root = ancestors[-1] if ancestors else self.outline.invisibleRootItem()
                span = str(block.first) if block.first == block.last else f"{block.first}–{block.last}"
                item = QTreeWidgetItem(root, [block.name or block.signature, span])
                item.setData(0, BLOCK, block)
                item.setToolTip(0, plain_tip(block.signature))
                item.setTextAlignment(1, Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter)
                item.setForeground(1, QColor("#90969e"))
                if block.signature and block.signature != block.name:
                    signature = QTreeWidgetItem(item, [block.signature])
                    signature.setData(0, BLOCK, block)
                    signature.setToolTip(0, plain_tip(block.signature))
                    signature.setForeground(0, QColor("#90969e"))
                ancestors.append(item)
        elif file.status == FileStatus.BINARY:
            self.source.setPlaceholderText(f"Binary file · {file.bytes} bytes")
        elif file.status == FileStatus.OVERSIZED:
            self.source.setPlaceholderText(f"File exceeds the 256 KiB preview limit · {file.bytes} bytes")
        else:
            self.source.setPlaceholderText("File unavailable at this revision.")
        self.context._selection_changed()

    def _select_block(self, item, previous=None):
        if item is None:
            return
        block = item.data(0, BLOCK)
        if block is not None:
            self.current_block = block
            self.source.select_block(block)
            self.context._selection_changed()

    def reference_at(self, line):
        """The reference of the smallest block that holds `line` (from 1), or None."""
        if self.current_file is None:
            return None
        holding = [block for block in self.current_file.blocks if block.first <= line <= block.last]
        return min(holding, key=lambda block: block.last - block.first).reference if holding else None

    def _add_copy_reference(self, menu, reference):
        menu.addAction("Copy block reference", lambda: QApplication.clipboard().setText(reference))

    def _outline_menu(self, at):
        item = self.outline.itemAt(at)
        if item is None:
            return
        menu = QMenu(self)
        self._add_copy_reference(menu, item.data(0, BLOCK).reference)
        menu.exec(self.outline.viewport().mapToGlobal(at))

    def _source_menu(self, at):
        menu = self.source.createStandardContextMenu()
        reference = self.reference_at(self.source.cursorForPosition(at).blockNumber() + 1)
        if reference:
            menu.addSeparator()
            self._add_copy_reference(menu, reference)
        menu.exec(self.source.viewport().mapToGlobal(at))
        menu.deleteLater()

    def _clear_file(self, message):
        self.current_file = self.current_block = None
        self.outline.clear()
        self.outline_count.clear()
        self.source.clear()
        self.source.setExtraSelections([])
        self.source.setPlaceholderText(message)
        self.file_path.clear()
        self.file_path.setToolTip("")
        self.context._selection_changed()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("repository", nargs="?", type=Path)
    parser.add_argument("revision", nargs="?", default="HEAD")
    parser.add_argument("--backend", choices=("cli", "libgit2", "auto"), default="auto")
    parser.add_argument("--block-details", action="store_true", help="Enable the bundled read-only block details panel")
    args = parser.parse_args()
    app = QApplication([])
    app.setApplicationName("Sub0Canvas")
    apply_style(app)
    viewer = Viewer(args.backend)
    if args.block_details:
        viewer.enable_block_details()
    viewer.show()
    if args.repository is not None:
        viewer.open_repository(args.repository, args.revision)
    return app.exec()
