#!/usr/bin/env python3
"""End-to-end integration test for the Sub0Canvas Antigravity MCP server & app."""

from __future__ import annotations

import json
import subprocess
import sys
import unittest
from pathlib import Path

PLUGIN_DIR = Path(__file__).resolve().parent
SERVER = PLUGIN_DIR / "bin" / "sub0canvas_mcp.py"
CANVAS_REPO = PLUGIN_DIR.parent
SQUAD_REPO = CANVAS_REPO.parent / "Sub0Squad"


class McpClient:
    def __init__(self) -> None:
        self.proc = subprocess.Popen(
            [sys.executable, str(SERVER)],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        self._id = 0

    def call(self, method: str, params: dict | None = None) -> dict:
        self._id += 1
        req = {"jsonrpc": "2.0", "id": self._id, "method": method}
        if params is not None:
            req["params"] = params
        assert self.proc.stdin and self.proc.stdout
        self.proc.stdin.write((json.dumps(req) + "\n").encode("utf-8"))
        self.proc.stdin.flush()
        line = self.proc.stdout.readline()
        assert line, f"EOF from MCP server; stderr={self.proc.stderr.read().decode()}"
        return json.loads(line.decode("utf-8"))

    def close(self) -> None:
        if self.proc.stdin:
            self.proc.stdin.close()
        self.proc.wait(timeout=5)
        if self.proc.stdout:
            self.proc.stdout.close()
        if self.proc.stderr:
            self.proc.stderr.close()


class TestSub0CanvasMcp(unittest.TestCase):
    def setUp(self) -> None:
        self.client = McpClient()
        init = self.client.call("initialize", {"protocolVersion": "2024-11-05"})
        self.assertIn("result", init)
        self.assertIn("tools", init["result"]["capabilities"])
        self.assertIn("resources", init["result"]["capabilities"])

    def tearDown(self) -> None:
        self.client.close()

    def test_tools_and_app_resource(self) -> None:
        tools = self.client.call("tools/list")["result"]["tools"]
        names = {t["name"] for t in tools}
        self.assertEqual(names, {"canvas_fold", "canvas_zoom", "canvas_info"})

        zoom_tool = next(t for t in tools if t["name"] == "canvas_zoom")
        self.assertIn("anyOf", zoom_tool["inputSchema"])
        self.assertNotIn("full", zoom_tool["inputSchema"]["properties"]["level"]["enum"])
        fold_tool = next(t for t in tools if t["name"] == "canvas_fold")
        self.assertEqual(fold_tool["_meta"]["ui"]["resourceUri"], "ui://sub0canvas/viewer.html")
        eps = fold_tool["_meta"]["com.google.antigravity/ui"]["entrypoints"]
        self.assertEqual({e["type"] for e in eps}, {"aux_pane", "global"})
        for tool in tools:
            ann = tool.get("annotations") or {}
            self.assertIs(ann.get("readOnlyHint"), True, f"{tool['name']} missing readOnlyHint")
            self.assertIs(ann.get("destructiveHint"), False, f"{tool['name']} missing destructiveHint=False")

        res = self.client.call("resources/read", {"uri": "ui://sub0canvas/viewer.html"})["result"]["contents"][0]
        self.assertEqual(res["mimeType"], "text/html;profile=mcp-app")
        self.assertIn("Sub0Canvas Fold Viewer", res["text"])
        self.assertIn("canvas_zoom", res["text"])
        self.assertLess(len(res["text"].encode("utf-8")), 10 * 1024 * 1024)

    def test_info_and_empty_entrypoint_launch(self) -> None:
        info = self.client.call("tools/call", {"name": "canvas_info", "arguments": {"workspaceRoot": str(CANVAS_REPO)}})
        self.assertFalse(info["result"].get("isError"), info)
        self.assertIn("sub0canvas fold", info["result"]["structuredContent"]["foldHelp"])
        self.assertIn("[--open TARGET]...", info["result"]["structuredContent"]["foldHelp"])

        welcome = self.client.call("tools/call", {"name": "canvas_fold", "arguments": {}})
        self.assertFalse(welcome["result"].get("isError"), welcome)
        self.assertEqual(welcome["result"]["structuredContent"]["mode"], "welcome")

    def test_fold_and_zoom_markdown_and_cpp(self) -> None:
        folded_cpp = self.client.call(
            "tools/call",
            {
                "name": "canvas_fold",
                "arguments": {
                    "workspaceRoot": str(CANVAS_REPO),
                    "files": ["app/fold.cpp"],
                    "level": "context",
                    "budget": 8000,
                },
            },
        )["result"]
        self.assertFalse(folded_cpp.get("isError"), folded_cpp)
        self.assertTrue(folded_cpp["content"][0]["text"].startswith("# sub0canvas: app/fold.cpp | level=context |"))
        self.assertIn("foldCommand", folded_cpp["structuredContent"]["rendered"])
        self.assertLess(folded_cpp["structuredContent"]["bytes"], folded_cpp["structuredContent"]["sourceBytes"])

        zoomed_cpp = self.client.call(
            "tools/call",
            {
                "name": "canvas_zoom",
                "arguments": {
                    "workspaceRoot": str(CANVAS_REPO),
                    "file": "app/fold.cpp",
                    "target": "foldCommand",
                },
            },
        )["result"]
        self.assertFalse(zoomed_cpp.get("isError"), zoomed_cpp)
        self.assertTrue(zoomed_cpp["structuredContent"]["targetMatched"])
        self.assertIn("--workspace-budget", zoomed_cpp["structuredContent"]["rendered"])

        # Typo miss emits a helpful warning so small models self-correct in 1 turn
        missed_cpp = self.client.call(
            "tools/call",
            {
                "name": "canvas_zoom",
                "arguments": {
                    "workspaceRoot": str(CANVAS_REPO),
                    "file": "app/fold.cpp",
                    "target": "nonexistentSymbolXYZ",
                },
            },
        )["result"]
        self.assertFalse(missed_cpp.get("isError"), missed_cpp)
        self.assertFalse(missed_cpp["structuredContent"]["targetMatched"])
        self.assertIn("# warning: target 'nonexistentSymbolXYZ' did not match", missed_cpp["content"][0]["text"])

        cli_ref = SQUAD_REPO / "docs" / "tooling" / "cli-reference.md"
        if cli_ref.is_file():
            folded_doc = self.client.call(
                "tools/call",
                {
                    "name": "canvas_fold",
                    "arguments": {
                        "workspaceRoot": str(SQUAD_REPO),
                        "files": ["docs/tooling/cli-reference.md"],
                        "level": "context",
                        "budget": 4000,
                    },
                },
            )["result"]
            self.assertFalse(folded_doc.get("isError"), folded_doc)
            self.assertIn("Lifecycle and Daemon", folded_doc["structuredContent"]["rendered"])
            self.assertIn("Workflows and Inbox", folded_doc["structuredContent"]["rendered"])
            self.assertLess(
                folded_doc["structuredContent"]["bytes"],
                folded_doc["structuredContent"]["sourceBytes"],
            )

            zoomed = self.client.call(
                "tools/call",
                {
                    "name": "canvas_zoom",
                    "arguments": {
                        "workspaceRoot": str(SQUAD_REPO),
                        "file": "docs/tooling/cli-reference.md",
                        "target": "Engine Spec Format",
                    },
                },
            )["result"]
            self.assertFalse(zoomed.get("isError"), zoomed)
            self.assertTrue(zoomed["structuredContent"]["targetMatched"])
            self.assertIn("EngineProfile::parse", zoomed["structuredContent"]["rendered"])

    def test_directory_folding(self) -> None:
        folded_dir = self.client.call(
            "tools/call",
            {
                "name": "canvas_fold",
                "arguments": {
                    "workspaceRoot": str(CANVAS_REPO),
                    "dir": "antigravity",
                    "level": "context",
                    "budget": 8000,
                },
            },
        )["result"]
        self.assertFalse(folded_dir.get("isError"), folded_dir)
        self.assertEqual(folded_dir["structuredContent"]["mode"], "dir")
        self.assertTrue(folded_dir["content"][0]["text"].startswith("# sub0canvas: dir=antigravity | level=context |"))
        self.assertIn("antigravity/", folded_dir["structuredContent"]["rendered"])

        sandbox_dir = SQUAD_REPO / "out" / "runs" / "ag-sandbox-flash-lite"
        if sandbox_dir.is_dir():
            folded_ignored = self.client.call(
                "tools/call",
                {
                    "name": "canvas_fold",
                    "arguments": {"workspaceRoot": str(sandbox_dir), "dir": ".", "level": "context"},
                },
            )["result"]
            self.assertFalse(folded_ignored.get("isError"), folded_ignored)
            self.assertIn("calc.py", folded_ignored["structuredContent"]["rendered"])

    def test_security_negative_controls(self) -> None:
        for bad_args in (
            {"workspaceRoot": str(CANVAS_REPO), "files": ["../Sub0Squad/README.md"]},
            {"workspaceRoot": str(CANVAS_REPO), "files": ["/etc/passwd"]},
            {"workspaceRoot": str(CANVAS_REPO), "dir": "../Sub0Squad"},
            {"workspaceRoot": str(CANVAS_REPO), "dir": "antigravity", "files": ["README.md"]},
            {"workspaceRoot": str(CANVAS_REPO), "files": ["README.md"], "level": "invalid"},
            {"workspaceRoot": str(CANVAS_REPO), "files": ["README.md"], "reveal": "50-10"},
        ):
            res = self.client.call("tools/call", {"name": "canvas_fold", "arguments": bad_args})["result"]
            self.assertTrue(res.get("isError"), f"Expected error for {bad_args}, got {res}")
        for bad_zoom in (
            {"workspaceRoot": str(CANVAS_REPO), "file": "app/fold.cpp"},
            {"workspaceRoot": str(CANVAS_REPO), "file": "app/fold.cpp", "level": "full", "target": "foldCommand"},
        ):
            res = self.client.call("tools/call", {"name": "canvas_zoom", "arguments": bad_zoom})["result"]
            self.assertTrue(res.get("isError"), f"Expected error for {bad_zoom}, got {res}")
        missing_target = self.client.call(
            "tools/call", {"name": "canvas_zoom", "arguments": {"workspaceRoot": str(CANVAS_REPO), "file": "app/fold.cpp"}}
        )["result"]
        self.assertIn("foldCommand", missing_target["content"][0]["text"])


if __name__ == "__main__":
    unittest.main(verbosity=2)
