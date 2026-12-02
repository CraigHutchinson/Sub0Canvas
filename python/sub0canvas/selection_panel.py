"""Example extension showing the active block and the blocks it contains."""

from PySide6.QtCore import Qt
from PySide6.QtWidgets import QLabel


def register(context):
    label = QLabel("Select a block to see its source range.")
    label.setWordWrap(True)
    label.setTextFormat(Qt.TextFormat.PlainText)
    label.setContentsMargins(12, 12, 12, 12)
    label.setAlignment(Qt.AlignmentFlag.AlignTop)

    def refresh():
        file, block = context.file, context.block
        if file is None or block is None:
            label.setText("Select a block to see its source range.")
            return
        within = sum(candidate.id != block.id and block.first <= candidate.first
                     and candidate.last <= block.last for candidate in file.blocks)
        label.setText(f"{file.path}\n\n{block.name}\nLines {block.first}–{block.last}\n{within} contained blocks")

    context.register_panel("Block details", lambda: label)
    context.register_command("Refresh block details", refresh)
    context.on_selection_changed(refresh)
