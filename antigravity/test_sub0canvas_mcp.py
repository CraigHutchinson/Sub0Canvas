#!/usr/bin/env python3
"""End-to-end integration test for the Sub0Canvas Antigravity MCP server & app."""

from __future__ import annotations

import importlib.util
import json
import os
import shutil
import stat
import subprocess
import sys
import tempfile
import threading
import unittest
from pathlib import Path
from unittest.mock import patch

PLUGIN_DIR = Path(__file__).resolve().parent
SERVER = PLUGIN_DIR / "bin" / "sub0canvas_mcp.py"
CANVAS_REPO = PLUGIN_DIR.parent
SQUAD_REPO = CANVAS_REPO.parent / "Sub0Squad"


def load_server():
    spec = importlib.util.spec_from_file_location("sub0canvas_mcp", SERVER)
    assert spec is not None and spec.loader is not None
    server = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(server)
    return server


class McpClient:
    def __init__(self, *, compact: bool | str = False, env_extra: dict[str, str] | None = None) -> None:
        env = {**os.environ}
        if isinstance(compact, str):
            env["SUB0CANVAS_MCP_COMPACT_RESPONSES"] = compact
        else:
            env["SUB0CANVAS_MCP_COMPACT_RESPONSES"] = "1" if compact else "0"
        if env_extra:
            env.update(env_extra)
        self.proc = subprocess.Popen(
            [sys.executable, str(SERVER)],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            env=env,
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


class TestMcpNegotiation(unittest.TestCase):
    def test_supported_revision_and_fallback(self) -> None:
        for requested in ("2024-11-05", "2099-01-01"):
            with self.subTest(requested=requested):
                client = McpClient()
                self.addCleanup(client.close)
                reply = client.call("initialize", {"protocolVersion": requested})
                self.assertEqual(reply["result"]["protocolVersion"], "2024-11-05")

    def test_rejects_malformed_version(self) -> None:
        client = McpClient()
        self.addCleanup(client.close)
        for params in ({}, {"protocolVersion": 12}, {"protocolVersion": " "}):
            with self.subTest(params=params):
                reply = client.call("initialize", params)
                self.assertEqual(reply["error"]["code"], -32602)
        reply = client.call("initialize", {"protocolVersion": "2024-11-05"})
        self.assertEqual(reply["result"]["protocolVersion"], "2024-11-05")


class TestSub0CanvasMcp(unittest.TestCase):
    def test_compact_fold_keeps_text_and_metadata(self) -> None:
        compact = McpClient(compact=True)
        self.addCleanup(compact.close)
        args = {"name": "canvas_fold", "arguments": {
            "workspaceRoot": str(CANVAS_REPO), "files": ["antigravity/README.md"], "level": "full",
        }}
        full = self.client.call("tools/call", args)["result"]
        reduced = compact.call("tools/call", args)["result"]
        rendered = full["structuredContent"].pop("rendered")
        self.assertTrue(rendered)
        self.assertIn(rendered, full["content"][0]["text"])
        self.assertEqual(full, reduced)

    def setUp(self) -> None:
        self.client = McpClient()
        init = self.client.call("initialize", {"protocolVersion": "2024-11-05"})
        self.assertIn("result", init)
        self.assertIn("tools", init["result"]["capabilities"])
        self.assertIn("resources", init["result"]["capabilities"])
        self.assertEqual(init["result"]["serverInfo"]["version"], "0.6.4")
        self.assertIn("workspaceRoot", init["result"].get("instructions", ""))

    def tearDown(self) -> None:
        self.client.close()

    def test_canvas_script_ast_sandbox_and_f11_recovery(self) -> None:
        with tempfile.TemporaryDirectory(prefix="s0c-script-test-") as tmp:
            root = Path(tmp)
            target = root / "workers.py"
            target.write_text(
                "def w1(x):\n    return TODO_1\n\n"
                "def w2(x):\n    return TODO_2\n",
                encoding="utf-8",
            )

            # 1. Restricted script loops over grep hits and edits both atomically in 1 call
            res = self.client.call(
                "tools/call",
                {
                    "name": "canvas_batch",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "actor": "script-agent",
                        "script": (
                            "hits = grep('TODO_', files=['workers.py'])\n"
                            "for idx, h in enumerate(hits, 1):\n"
                            "    sym = h['symbol']\n"
                            "    edit('workers.py', sym, lines=[f'def {sym}(x):', f'    return x + {idx * 10}'])\n"
                            "print('staged', len(hits))"
                        ),
                    },
                },
            )["result"]
            self.assertFalse(res.get("isError"), res)
            self.assertEqual(res["structuredContent"]["writesApplied"], 2)
            self.assertIn("staged 2", res["content"][0]["text"])
            ns: dict[str, object] = {}
            exec(target.read_text(encoding="utf-8"), ns)
            self.assertEqual((ns["w1"](5), ns["w2"](5)), (15, 25))  # type: ignore[operator]

            # 2. Security controls block imports, dunders, open(), and runaway loops without modifying files
            snap = target.read_text(encoding="utf-8")
            for bad_script in (
                "import os\nos.system('id')",
                "x = ''.__class__.__mro__",
                "open('/etc/passwd')",
                "for i in range(100):\n    print(i)",
            ):
                bad_res = self.client.call(
                    "tools/call",
                    {"name": "canvas_batch", "arguments": {"workspaceRoot": str(root), "script": bad_script}},
                )["result"]
                self.assertTrue(bad_res.get("isError"), f"expected rejection for {bad_script!r}")
            self.assertEqual(target.read_text(encoding="utf-8"), snap)

            # 3. F11 double-escaped quote recovery heals \\\"\\\"\\\" while real syntax errors still roll back
            f11 = self.client.call(
                "tools/call",
                {
                    "name": "canvas_edit_section",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "file": "workers.py",
                        "target": "w1",
                        "actor": "f11-agent",
                        "returnFold": False,
                        "content": 'def w1(x):\n    \\"\\"\\"Healed doc.\\"\\"\\"\n    return x + 100\n',
                    },
                },
            )["result"]
            self.assertFalse(f11.get("isError"), f11)
            real_err = self.client.call(
                "tools/call",
                {
                    "name": "canvas_edit_section",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "file": "workers.py",
                        "target": "w2",
                        "actor": "f11-agent",
                        "content": 'def w2(x:\n    \\"\\"\\"Broken.\\"\\"\\"\n    return x\n',
                    },
                },
            )["result"]
            self.assertTrue(real_err.get("isError"))
            ns2: dict[str, object] = {}
            exec(target.read_text(encoding="utf-8"), ns2)
            self.assertEqual((ns2["w1"](5), ns2["w2"](5)), (105, 25))  # type: ignore[operator]

    def test_script_observes_staged_writes_and_discards_failed_actions(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            file = root / "demo.py"
            file.write_bytes(b"def old(): return 0\r\n# keep")
            extra = root / "extra.txt"
            extra.write_text("keep", encoding="utf-8")
            args = {"workspaceRoot": tmp, "actor": "script-view", "returnFold": True}

            def run(script: str) -> dict:
                return self.client.call("tools/call", {
                    "name": "canvas_batch", "arguments": {**args, "script": script}
                })["result"]

            script = (
                "edit('demo.py', 'old', content='def renamed(): return 1')\n"
                "hits = grep('renamed', files=['demo.py'])\n"
                "if len(hits) == 1:\n"
                "    edit('demo.py', hits[0]['symbol'], content='def renamed(): return 2')\n"
                "print(read_near('demo.py', beforeLines=0, afterLines=0))"
            )
            result = run(script)
            self.assertFalse(result.get("isError"), result)
            self.assertEqual(result["structuredContent"]["writesApplied"], 2)
            self.assertIn("def renamed(): return 2", result["content"][0]["text"])
            committed = b"def renamed(): return 2\r\n# keep"
            self.assertEqual(file.read_bytes(), committed)
            metadata = root / ".sub0canvas-lock"
            snapshot = {p.name: p.read_bytes() for p in metadata.glob("*.ndjson")}
            for ending in ("unknown_function()", "zoom('gone.py', 'x')",
                           "grep('demo', regex=True)"):
                with self.subTest(ending=ending):
                    result = run("zoom('demo.py', 'renamed')\n"
                                 "edit('demo.py', 'renamed', content='def renamed(): return 9')\n" + ending)
                    self.assertTrue(result.get("isError"), result)
                    self.assertEqual(file.read_bytes(), committed)
                    self.assertEqual(extra.read_text(encoding="utf-8"), "keep")
                    self.assertEqual({p.name: p.read_bytes() for p in metadata.glob("*.ndjson")}, snapshot)

    def test_script_revalidates_read_input_before_publish(self) -> None:
        server = load_server()
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root / "source.txt"
            source.write_bytes(b"before")
            target = root / "target.txt"
            target.write_bytes(b"original")
            publish = server._BatchView.publish

            def change_source_then_publish(view, actor):
                source.write_bytes(b"other writer")
                return publish(view, actor)

            with patch.object(server._BatchView, "publish", change_source_then_publish), \
                 patch.object(sys, "path", [str(SERVER.parent), *sys.path]):
                with self.assertRaisesRegex(server.FoldToolError, "source.txt changed"):
                    server.handle_batch({"workspaceRoot": tmp, "script": (
                        "if grep('before', files=['source.txt']):\n"
                        "    append('target.txt', position='back', content='update')"
                    )})
            self.assertEqual(target.read_bytes(), b"original")
            self.assertEqual(source.read_bytes(), b"other writer")
            self.assertFalse((root / ".sub0canvas-lock/claims.ndjson").exists())

    def test_isolated_single_file_parity_and_compact_edit_default(self) -> None:
        with tempfile.TemporaryDirectory(prefix="s0c-iso-test-") as tmp:
            root = Path(tmp)
            standalone = root / "alone.py"
            monolith = root / "bundle.py"
            standalone.write_text(
                "class Engine:\n"
                "    def compute(self, x):\n"
                "        return x * 2\n",
                encoding="utf-8",
            )
            helpers = "\n".join(
                f"def helper_{i}(v):\n    return v + {i}\n" for i in range(15)
            )
            monolith.write_text(
                helpers
                + "\nclass Engine:\n"
                + "    def helper(self):\n"
                + "        return 1\n\n"
                + "    def compute(self, x):\n"
                + "        return x * 2\n",
                encoding="utf-8",
            )

            f_alone = self.client.call(
                "tools/call",
                {
                    "name": "canvas_fold",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "files": ["alone.py"],
                        "open": ["alone.py#Engine.compute"],
                        "isolated": True,
                        "actor": "iso-a",
                    },
                },
            )["result"]
            f_mono = self.client.call(
                "tools/call",
                {
                    "name": "canvas_fold",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "files": ["bundle.py"],
                        "open": ["bundle.py#Engine.compute"],
                        "isolated": True,
                        "actor": "iso-b",
                    },
                },
            )["result"]
            self.assertFalse(f_alone.get("isError"), f_alone)
            self.assertFalse(f_mono.get("isError"), f_mono)
            b_alone = f_alone["structuredContent"]["bytes"]
            b_mono = f_mono["structuredContent"]["bytes"]
            self.assertLess(abs(b_mono - b_alone), 120, f"bytes diverged: mono={b_mono}, alone={b_alone}")
            self.assertIn("class Engine:", f_mono["structuredContent"]["rendered"])
            self.assertIn("def compute(self, x):", f_mono["structuredContent"]["rendered"])
            self.assertNotIn("helper_0", f_mono["structuredContent"]["rendered"])

            # Default returnFold=False keeps edit receipt compact; explicit True returns folded view
            ed_def = self.client.call(
                "tools/call",
                {
                    "name": "canvas_edit_section",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "file": "bundle.py",
                        "target": "Engine.compute",
                        "actor": "iso-b",
                        "lines": ["def compute(self, x):", "    return x * 3"],
                    },
                },
            )["result"]
            self.assertFalse(ed_def.get("isError"), ed_def)
            self.assertEqual(ed_def["structuredContent"]["rendered"], "")

            ed_full = self.client.call(
                "tools/call",
                {
                    "name": "canvas_edit_section",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "file": "bundle.py",
                        "target": "Engine.compute",
                        "returnFold": True,
                        "lines": ["def compute(self, x):", "    return x * 4"],
                    },
                },
            )["result"]
            self.assertFalse(ed_full.get("isError"), ed_full)
            self.assertIn("helper_0", ed_full["structuredContent"]["rendered"])


    def test_a_workspace_link_or_claim_note_leads_no_read_outside(self) -> None:
        with tempfile.TemporaryDirectory() as tmp, tempfile.TemporaryDirectory() as outside:
            root = Path(tmp)
            secret = Path(outside) / "held.txt"
            secret.write_text("zebra-token\n", encoding="utf-8")
            (root / "here.txt").write_text("zebra-local\n", encoding="utf-8")
            try:
                (root / "away.txt").symlink_to(secret)
                (root / "alias.txt").symlink_to("here.txt")
            except OSError:
                self.skipTest("File symlinks are unavailable")
            result = self.client.call("tools/call", {"name": "canvas_grep", "arguments": {"workspaceRoot": tmp, "pattern": "zebra"}})["result"]
            text = result["content"][0]["text"]
            self.assertIn("alias.txt", text)
            self.assertNotIn("zebra-token", text)
            # The claim book is a file in the workspace: what it says an actor last wrote may name any path.
            server = load_server()
            with patch.object(server, "_get_last_put", return_value={"file": str(secret), "line": 1}):
                with self.assertRaises(server.FoldToolError):
                    server._read_near(root.resolve(), "agent")

    def test_the_executable_is_not_taken_from_the_working_directory(self) -> None:
        server = load_server()
        name = "sub0canvas.exe" if os.name == "nt" else "sub0canvas"
        with tempfile.TemporaryDirectory() as tmp:
            planted = Path(tmp) / name
            planted.write_text("#!/bin/sh\n", encoding="utf-8")
            planted.chmod(0o755)
            server.__file__ = str(Path(tmp) / "bin" / "server.py")  # no checkout around it to find a build in
            before = os.getcwd()
            os.chdir(tmp)
            try:
                with patch.dict(os.environ, {"PATH": os.pathsep.join(["", "."]), "SUB0CANVAS_EXE": ""}):
                    with self.assertRaises(server.FoldToolError):
                        server.find_executable()
            finally:
                os.chdir(before)

    def test_tool_set_follows_the_environment(self) -> None:
        for choice, expected in (("core", {"canvas_fold", "canvas_edit_section"}), ("all", {"canvas_fold", "canvas_zoom", "canvas_edit_section", "canvas_grep", "canvas_batch", "canvas_info"}),
                                 ("canvas_zoom, canvas_info", {"canvas_zoom", "canvas_info"})):
            client = McpClient(env_extra={"SUB0CANVAS_MCP_TOOLS": choice})
            self.addCleanup(client.close)
            self.assertEqual({t["name"] for t in client.call("tools/list")["result"]["tools"]}, expected, choice)

    def test_grep_alternation_without_regex_flag_falls_back_to_a_regex(self) -> None:
        root = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, root, True)
        (Path(root) / "code.py").write_text("def alpha():\n    pass\n\ndef beta():\n    pass\n", encoding="utf-8")
        result = self.client.call("tools/call", {"name": "canvas_batch", "arguments": {"workspaceRoot": root, "ops": [
            {"op": "grep", "pattern": "def (alpha|beta)"}, {"op": "grep", "pattern": "a|b|c(", "regex": False}]}})["result"]
        self.assertFalse(result.get("isError"), result)
        text = result["content"][0]["text"]
        self.assertIn("2 hits", text)
        self.assertIn("matched as a regex", text)

    def test_grep_tool_reports_hits_with_symbols_and_retries_regex_syntax(self) -> None:
        root = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, root, True)
        (Path(root) / "code.py").write_text("def alpha():\n    return 1\n\ndef beta():\n    return 2\n", encoding="utf-8")
        for pattern, regex in (("def beta", False), ("alpha|beta", False), ("def (alpha|beta)", True)):
            result = self.client.call("tools/call", {"name": "canvas_grep", "arguments": {"workspaceRoot": root, "pattern": pattern, "regex": regex}})["result"]
            self.assertFalse(result.get("isError"), result)
            self.assertGreaterEqual(result["structuredContent"]["count"], 1, pattern)
        self.assertIn("code.py#beta:4:", result["content"][0]["text"])

    def test_an_omitted_actor_is_the_sessions_last_named_actor(self) -> None:
        root = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, root, True)
        (Path(root) / "code.py").write_text("def f():\n    return 1\n", encoding="utf-8")
        fold = self.client.call("tools/call", {"name": "canvas_fold", "arguments": {"workspaceRoot": root, "files": ["code.py"], "open": ["code.py#f"], "actor": "w1"}})["result"]
        self.assertFalse(fold.get("isError"), fold)
        edit = self.client.call("tools/call", {"name": "canvas_edit_section", "arguments": {"workspaceRoot": root, "file": "code.py", "target": "f", "content": "def f():\n    return 2"}})["result"]
        self.assertFalse(edit.get("isError"), edit)
        self.assertIn("actor=w1", edit["content"][0]["text"])

    def test_isolated_python_view_keeps_the_module_imports(self) -> None:
        root = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, root, True)
        (Path(root) / "code.py").write_text("from __future__ import annotations\nimport math\n\ndef other():\n    return 0\n\ndef chosen():\n    return math.pi\n", encoding="utf-8")
        result = self.client.call("tools/call", {"name": "canvas_fold", "arguments": {"workspaceRoot": root, "files": ["code.py"], "open": ["chosen"], "isolated": True}})["result"]
        text = result["structuredContent"]["rendered"]
        self.assertIn("import math", text)
        self.assertIn("return math.pi", text)
        self.assertNotIn("def other", text)

    def test_tools_and_app_resource(self) -> None:
        tools = self.client.call("tools/list")["result"]["tools"]
        names = {t["name"] for t in tools}
        self.assertEqual(names, {"canvas_fold", "canvas_zoom", "canvas_edit_section", "canvas_grep"})

        zoom_tool = next(t for t in tools if t["name"] == "canvas_zoom")
        self.assertIn("anyOf", zoom_tool["inputSchema"])
        self.assertNotIn("full", zoom_tool["inputSchema"]["properties"]["level"]["enum"])
        fold_tool = next(t for t in tools if t["name"] == "canvas_fold")
        self.assertEqual(fold_tool["_meta"]["ui"]["resourceUri"], "ui://sub0canvas/viewer.html")
        eps = fold_tool["_meta"]["com.google.antigravity/ui"]["entrypoints"]
        self.assertEqual({e["type"] for e in eps}, {"aux_pane", "global"})
        for tool in tools:
            ann = tool.get("annotations") or {}
            expected_ro = tool["name"] in ("canvas_info", "canvas_grep")
            self.assertIs(ann.get("readOnlyHint"), expected_ro, f"{tool['name']} readOnlyHint mismatch")
            self.assertIs(ann.get("destructiveHint"), tool["name"] in ("canvas_edit_section", "canvas_batch"))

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

    def _edit(self, root: str, file: str, target: str, content: str) -> tuple[bool, str]:
        result = self.client.call("tools/call", {"name": "canvas_edit_section", "arguments": {
            "workspaceRoot": root, "file": file, "target": target, "content": content}})["result"]
        return bool(result.get("isError")), result["content"][0]["text"]

    def test_the_writer_never_publishes_a_syntax_error(self) -> None:
        source = "def f():\n    return 1\n\ndef g():\n    return 2\n"
        broken = {
            "a string over two lines": "def f():\n    return '\n'.join([])\n",
            "an empty block": "def f():\n",
            "an uneven dedent": "def f():\n        a = 1\n    b = 2\n",
            "a print statement": "def f():\n    print 'x'\n",
            "mixed tabs": "def f():\n\ta = 1\n        b = 2\n",
            "argument order": "def f(a=1, b):\n    pass\n",
            "no colon": "def f()\n    return 1\n",
        }
        with tempfile.TemporaryDirectory() as tmp:
            file = Path(tmp) / "m.py"
            for name, content in broken.items():
                with self.subTest(name):
                    file.write_text(source, encoding="utf-8")
                    failed, text = self._edit(tmp, "m.py", "f", content)
                    self.assertTrue(failed, text)
                    self.assertIn("SyntaxError in replacement", text)
                    self.assertEqual(file.read_text(encoding="utf-8"), source)
            for name, before, target, content in (
                ("m.js", "function f() {\n  return 1;\n}\n", "f", "function f() {\n  return (;\n}\n"),
                ("m.cpp", "int f()\n{\n    return 1;\n}\n", "f", "int f()\n{\n    return 1 +;\n}\n"),
                ("m.go", "package m\n\nfunc f() int {\n\treturn 1\n}\n", "f", "func f() int {\n\treturn (\n}\n"),
            ):
                with self.subTest(name):
                    (Path(tmp) / name).write_text(before, encoding="utf-8")
                    failed, text = self._edit(tmp, name, target, content)
                    self.assertTrue(failed, text)
                    self.assertEqual((Path(tmp) / name).read_text(encoding="utf-8"), before)
            # The command's own publish refuses it too: the guarantee is the writer's, not the server's.
            server = load_server()
            file.write_text(source, encoding="utf-8")
            write = {"publish": True, "writes": [{"path": "m.py", "base": server._content_id(source.encode()), "text": "def f(:\n"}]}
            refused = subprocess.run([str(server.find_executable()), "edit", "--root", tmp, "--request", "-"],
                                     input=json.dumps(write).encode(), capture_output=True, timeout=30)
            self.assertIn(b"SyntaxError in replacement", refused.stderr)
            self.assertEqual(file.read_text(encoding="utf-8"), source)

    def test_the_writer_keeps_the_older_guarantees(self) -> None:
        server = load_server()

        def command(root: str, request: dict) -> subprocess.CompletedProcess:
            return subprocess.run([str(server.find_executable()), "edit", "--root", root, "--request", "-"],
                                  input=json.dumps(request).encode(), capture_output=True, timeout=30)

        with tempfile.TemporaryDirectory() as tmp, tempfile.TemporaryDirectory() as outside:
            root = Path(tmp)
            # A decorated method is replaced from its first decorator; an unqualified name means a definition, never one nested in a function.
            (root / "d.py").write_text("class A:\n    @staticmethod\n    def run():\n        return 1\n\ndef h():\n    def run():\n        pass\n    return run\n")
            failed, text = self._edit(tmp, "d.py", "run", "@staticmethod\ndef run():\n    return 2")
            self.assertFalse(failed, text)
            self.assertEqual((root / "d.py").read_text().count("@staticmethod"), 1)
            self.assertIn("return 2", (root / "d.py").read_text())
            # Python with bare carriage returns has no certain lines.
            (root / "cr.py").write_bytes(b"def f():\r    return 1\r")
            failed, text = self._edit(tmp, "cr.py", "f", "def f():\n    return 2")
            self.assertIn("LF or CRLF", text)
            # Python is editable past the size at which other languages' sections are no longer named.
            (root / "big.py").write_text("def f():\n    return 1\n\n" + "x = 1\n" * 60000)
            failed, text = self._edit(tmp, "big.py", "f", "def f():\n    return 2")
            self.assertFalse(failed, text)
            # A link that leads out of the root is neither read nor written, and a link within it stays a link.
            (Path(outside) / "secret.py").write_text("def f():\n    return 1\n")
            (root / "out.py").symlink_to(Path(outside) / "secret.py")
            refused = command(tmp, {"path": "out.py", "op": "replace", "target": "f", "content": "def f():\n    return 2"})
            self.assertIn(b"leads outside --root", refused.stderr)
            (root / "real.py").write_text("x = 1\n")
            (root / "alias.py").symlink_to("real.py")
            written = command(tmp, {"publish": True, "writes": [{"path": "alias.py", "base": server._content_id(b"x = 1\n"), "text": "x = 2\n"}]})
            self.assertEqual(written.returncode, 0, written.stderr)
            self.assertTrue((root / "alias.py").is_symlink())
            self.assertEqual((root / "real.py").read_text(), "x = 2\n")
            # Bytes that are not UTF-8 are refused, never rewritten.
            (root / "latin.py").write_bytes(b"x = '\xe9'\n")
            self.assertIn(b"not UTF-8", command(tmp, {"path": "latin.py", "op": "back", "content": "y = 1"}).stderr)
            # Escaped docstring delimiters are recovered only where a docstring stands.
            (root / "doc.py").write_text("def f():\n    return 1\n")
            quoted = '\\"\\"\\"Says.\\"\\"\\"'
            failed, text = self._edit(tmp, "doc.py", "f", f"def f():\n    x = 1\n    {quoted}\n    return x")
            self.assertTrue(failed, text)
            failed, text = self._edit(tmp, "doc.py", "f", f"def f():\n    {quoted}\n    return 2")
            self.assertFalse(failed, text)
            self.assertIn('    """Says."""', (root / "doc.py").read_text())
            # A stale base is never written over.
            stale = command(tmp, {"publish": True, "writes": [{"path": "real.py", "base": server._content_id(b"x = 1\n"), "text": "x = 3\n"}]})
            self.assertIn(b"changed since it was read", stale.stderr)

    def test_a_claim_holds_its_file_however_the_request_spells_it(self) -> None:
        server = load_server()
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "m.py"
            source.write_text("def f():\n    return 1\n", encoding="utf-8")

            def edit(request: dict) -> subprocess.CompletedProcess:
                return subprocess.run([str(server.find_executable()), "edit", "--root", tmp, "--request", "-"],
                                      input=json.dumps(request).encode(), capture_output=True, timeout=30)

            taken = edit({"publish": True, "actor": "a", "claim": [{"path": "./m.py", "target": "f"}]})
            self.assertEqual(taken.returncode, 0, taken.stderr)
            write = {"path": "m.py", "base": server._content_id(source.read_bytes()), "text": "def f():\n    return 2\n"}
            refused = edit({"publish": True, "actor": "b", "writes": [write]})
            self.assertNotEqual(refused.returncode, 0, refused.stdout)
            self.assertIn(b"claimed by", refused.stderr)

    def test_a_long_claim_log_is_rewritten_without_losing_what_is_live(self) -> None:
        server = load_server()
        with tempfile.TemporaryDirectory() as tmp:
            exe = str(server.find_executable())

            def tool(*args: str, request: dict | None = None) -> dict:
                done = subprocess.run([exe, *args], input=None if request is None else json.dumps(request).encode(), capture_output=True, timeout=60)
                self.assertEqual(done.returncode, 0, done.stderr)
                return json.loads(done.stdout)

            (Path(tmp) / "m.py").write_text("def f():\n    return 1\n")
            put = {"publish": True, "actor": "a", "puts": [{"path": "m.py", "target": "f", "sha": "s", "line": 1, "lines": 2}]}
            tool("edit", "--root", tmp, "--request", "-", request=put)
            tool("claim", "take", "--root", tmp, "--actor", "holder", "--ttl", "3600", "m.py#f")
            churn = {"publish": True, "actor": "b", "claim": [{"path": "m.py", "target": f"t{i}"} for i in range(300)]}
            release = {"publish": True, "actor": "b", "release": churn["claim"]}
            tool("edit", "--root", tmp, "--request", "-", request=churn)
            tool("edit", "--root", tmp, "--request", "-", request=release)
            log = Path(tmp) / ".sub0canvas-lock" / "claims.ndjson"
            self.assertLess(len(log.read_text().splitlines()), 10)
            self.assertEqual([(c["actor"], c["target"]) for c in tool("claim", "list", "--root", tmp)["claims"]], [("holder", "f")])
            self.assertEqual(tool("claim", "cursor", "--root", tmp, "--actor", "a")["cursor"]["line"], 1)
            self.assertIn("holder", tool("claim", "take", "--root", tmp, "--actor", "b", "m.py#f")["holder"])

    def test_a_publication_of_several_files_is_all_or_nothing(self) -> None:
        server = load_server()
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "a.py").write_text("x = 1\n")
            (root / "b.py").write_text("y = 1\n")

            def publish(*writes: dict) -> subprocess.CompletedProcess:
                return subprocess.run([str(server.find_executable()), "edit", "--root", tmp, "--request", "-"],
                                      input=json.dumps({"publish": True, "writes": list(writes)}).encode(), capture_output=True, timeout=30)

            def write(path: str, before: str, after: str) -> dict:
                return {"path": path, "base": server._content_id(before.encode()) if before else "", "text": after}

            for second, why in ((write("b.py", "y = 0\n", "y = 2\n"), b"changed since it was read"),
                                (write("b.py", "y = 1\n", "y = (\n"), b"SyntaxError"),
                                (write("b.py", "", "y = 2\n"), b"exists")):
                self.assertIn(why, publish(write("a.py", "x = 1\n", "x = 2\n"), second).stderr)
                self.assertEqual(((root / "a.py").read_text(), (root / "b.py").read_text()), ("x = 1\n", "y = 1\n"))
            done = publish(write("a.py", "x = 1\n", "x = 2\n"), write("new/c.py", "", "z = 3\n"))
            self.assertEqual(done.returncode, 0, done.stderr)
            self.assertEqual(((root / "a.py").read_text(), (root / "new/c.py").read_text()), ("x = 2\n", "z = 3\n"))
            # A writer that ended part way left its journal: the next one finishes the files nothing has touched.
            journal = root / ".sub0canvas-lock" / "publish.json"
            journal.write_text(json.dumps({"writes": [{"file": str(root / "a.py"), "base": server._content_id(b"x = 2\n"), "text": "x = 4\n"},
                                                      {"file": str(root / "b.py"), "base": server._content_id(b"other\n"), "text": "lost\n"}]}))
            self.assertEqual(publish().returncode, 0)
            self.assertEqual(((root / "a.py").read_text(), (root / "b.py").read_text(), journal.exists()), ("x = 4\n", "y = 1\n", False))
            batch = self.client.call("tools/call", {"name": "canvas_batch", "arguments": {"workspaceRoot": tmp, "ops": [
                {"op": "append", "file": "a.py", "position": "back", "content": "w = 1"},
                {"op": "append", "file": "b.py", "position": "back", "content": "v = 1"}]}})["result"]
            self.assertFalse(batch.get("isError"), batch)
            self.assertEqual(((root / "a.py").read_text(), (root / "b.py").read_text()), ("x = 4\nw = 1\n", "y = 1\nv = 1\n"))

    def test_a_batch_that_searched_past_a_file_that_is_not_text_still_publishes(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "a.py").write_text("x = 1\n")
            (root / "latin.txt").write_bytes(b"caf\xe9\n")
            result = self.client.call("tools/call", {"name": "canvas_batch", "arguments": {"workspaceRoot": tmp, "ops": [
                {"op": "grep", "pattern": "x ="}, {"op": "append", "file": "a.py", "position": "back", "content": "y = 2"}]}})["result"]
            self.assertFalse(result.get("isError"), result)
            self.assertEqual((root / "a.py").read_text(), "x = 1\ny = 2\n")

    def test_a_locked_server_refuses_another_root(self) -> None:
        server = load_server()
        with tempfile.TemporaryDirectory() as own, tempfile.TemporaryDirectory() as other:
            with patch.dict(os.environ, {"SUB0CANVAS_WORKSPACE": own, "SUB0CANVAS_WORKSPACE_LOCKED": "1"}):
                self.assertEqual(server.resolve_root(None), Path(own).resolve())
                self.assertEqual(server.resolve_root(own), Path(own).resolve())
                with self.assertRaisesRegex(server.FoldToolError, "locked to its workspace"):
                    server.resolve_root(other)

    def test_fold_passes_the_band_to_the_tool(self) -> None:
        with tempfile.TemporaryDirectory(prefix="s0c-band-") as tmp:
            root = Path(tmp)
            for name in ("a.py", "b.py"):
                (root / name).write_text("def f(first_argument, second_argument, third_argument):\n    one = 1\n    two = 2\n    return one + two\n", encoding="utf-8")

            def fold(**extra):
                args = {"workspaceRoot": str(root), "files": ["a.py", "b.py"], "level": "line", **extra}
                result = self.client.call("tools/call", {"name": "canvas_fold", "arguments": args})["result"]
                self.assertFalse(result.get("isError"), result)
                return result["structuredContent"]["rendered"]

            folded = fold()
            raised = fold(floor=len(folded.encode()) + 1, nearest=["b.py"])
            self.assertNotEqual(folded, raised)
            self.assertEqual(raised.split("=== b.py ===")[0], folded.split("=== b.py ===")[0])
            self.assertNotEqual(raised.split("=== b.py ===")[1], folded.split("=== b.py ===")[1])
            self.assertIn("return one + two", fold(floor=10000))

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

        # Shorthand target="file#symbol" without explicit file argument
        zoomed_shorthand = self.client.call(
            "tools/call",
            {
                "name": "canvas_zoom",
                "arguments": {
                    "workspaceRoot": str(CANVAS_REPO),
                    "target": "app/fold.cpp#foldCommand",
                },
            },
        )["result"]
        self.assertFalse(zoomed_shorthand.get("isError"), zoomed_shorthand)
        self.assertTrue(zoomed_shorthand["structuredContent"]["targetMatched"])
        self.assertIn("--workspace-budget", zoomed_shorthand["structuredContent"]["rendered"])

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

        # Also accept [start, end] integer list in reveal
        zoom_list = self.client.call(
            "tools/call",
            {
                "name": "canvas_zoom",
                "arguments": {"workspaceRoot": str(CANVAS_REPO), "file": "app/fold.cpp", "reveal": [1, 20]},
            },
        )["result"]
        self.assertFalse(zoom_list.get("isError"), zoom_list)
        self.assertIn("pathFrom", zoom_list["structuredContent"]["rendered"])

    def test_concurrent_edit_section_single_file(self) -> None:
        with tempfile.TemporaryDirectory(prefix="s0c-edit-test-") as tmp:
            root = Path(tmp)
            target_file = root / "pipeline.py"
            target_file.write_text(
                "def part_a():\n    return 0\n\n"
                "def part_b():\n    return 0\n\n"
                "def part_c():\n    return 0\n",
                encoding="utf-8",
            )

            # 1. Invalid syntax must be rejected without touching the file
            bad = self.client.call(
                "tools/call",
                {
                    "name": "canvas_edit_section",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "file": "pipeline.py",
                        "target": "part_a",
                        "content": "def part_a(:\n    return 1\n",
                    },
                },
            )["result"]
            self.assertTrue(bad.get("isError"))
            self.assertIn("SyntaxError", bad["content"][0]["text"])
            self.assertIn("return 0", target_file.read_text(encoding="utf-8"))

            # 2. Unknown target lists available symbols
            missing = self.client.call(
                "tools/call",
                {
                    "name": "canvas_edit_section",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "file": "pipeline.py",
                        "target": "part_missing",
                        "content": "def part_missing():\n    return 1\n",
                    },
                },
            )["result"]
            self.assertTrue(missing.get("isError"))
            self.assertIn("part_a", missing["content"][0]["text"])

            # 3. 3 separate MCP server processes editing 3 sections of ONE file concurrently
            errors: list[str] = []

            def worker(fn_name: str, val: int) -> None:
                c = McpClient()
                try:
                    c.call("initialize", {"protocolVersion": "2024-11-05"})
                    res = c.call(
                        "tools/call",
                        {
                            "name": "canvas_edit_section",
                            "arguments": {
                                "workspaceRoot": str(root),
                                "file": "pipeline.py",
                                "target": fn_name,
                                "actor": fn_name,
                                "content": f"def {fn_name}():\n    # multi-line replacement\n    x = {val}\n    return x\n",
                            },
                        },
                    )["result"]
                    if res.get("isError"):
                        errors.append(f"{fn_name}: {res}")
                finally:
                    c.close()

            threads = [
                threading.Thread(target=worker, args=("part_a", 11)),
                threading.Thread(target=worker, args=("part_b", 22)),
                threading.Thread(target=worker, args=("part_c", 33)),
            ]
            for t in threads:
                t.start()
            for t in threads:
                t.join()

            self.assertEqual(errors, [])
            ns: dict[str, object] = {}
            exec(target_file.read_text(encoding="utf-8"), ns)
            self.assertEqual((ns["part_a"](), ns["part_b"](), ns["part_c"]()), (11, 22, 33))  # type: ignore[operator]

    def test_active_claim_and_encroachment_guard(self) -> None:
        with tempfile.TemporaryDirectory(prefix="s0c-claim-test-") as tmp:
            root = Path(tmp)
            target_file = root / "pipeline.py"
            target_file.write_text("def part_a():\n    return 0\n\ndef part_b():\n    return 0\n", encoding="utf-8")

            # Actor A zooms into part_a -> claims part_a
            zoom_a = self.client.call(
                "tools/call",
                {
                    "name": "canvas_zoom",
                    "arguments": {"workspaceRoot": str(root), "file": "pipeline.py", "target": "part_a", "actor": "actor-a"},
                },
            )["result"]
            self.assertFalse(zoom_a.get("isError"), zoom_a)
            self.assertEqual(zoom_a["structuredContent"]["claimedBy"], "actor-a")

            # Fold surfaces active claim to collaborators
            folded = self.client.call(
                "tools/call",
                {"name": "canvas_fold", "arguments": {"workspaceRoot": str(root), "files": ["pipeline.py"], "level": "context"}},
            )["result"]
            self.assertIn("# active-claims: pipeline.py#part_a (actor-a)", folded["content"][0]["text"])

            # Actor B encroaching on part_a is refused naming actor-a
            encroach = self.client.call(
                "tools/call",
                {
                    "name": "canvas_edit_section",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "file": "pipeline.py",
                        "target": "part_a",
                        "actor": "actor-b",
                        "content": "def part_a():\n    return 99\n",
                    },
                },
            )["result"]
            self.assertTrue(encroach.get("isError"))
            self.assertIn("actor-a", encroach["content"][0]["text"])

            # Actor A edits part_a cleanly and releases claim
            edit_a = self.client.call(
                "tools/call",
                {
                    "name": "canvas_edit_section",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "file": "pipeline.py",
                        "target": "part_a",
                        "actor": "actor-a",
                        "content": "def part_a():\n    return 7\n",
                    },
                },
            )["result"]
            self.assertFalse(edit_a.get("isError"), edit_a)
            folded_after = self.client.call(
                "tools/call",
                {"name": "canvas_fold", "arguments": {"workspaceRoot": str(root), "files": ["pipeline.py"], "level": "context"}},
            )["result"]
            self.assertEqual(folded_after["structuredContent"]["activeClaims"], [])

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

    def test_ergonomic_paths_and_actionable_errors(self) -> None:
        with tempfile.TemporaryDirectory(prefix="s0c-ergo-test-") as tmp:
            root = Path(tmp)
            spec = root / "spec.md"
            code = root / "code.py"
            spec.write_text("# Spec\n\n## my_fn\nReturn 42.\n", encoding="utf-8")
            code.write_text("def my_fn():\n    return 0\n\ndef other():\n    return 1\n", encoding="utf-8")

            # 1. In-workspace absolute path normalizes cleanly without failing
            zoom_abs = self.client.call(
                "tools/call",
                {
                    "name": "canvas_zoom",
                    "arguments": {"workspaceRoot": str(root), "file": str(spec), "target": "my_fn"},
                },
            )["result"]
            self.assertFalse(zoom_abs.get("isError"), zoom_abs)
            self.assertTrue(zoom_abs["structuredContent"]["targetMatched"])
            self.assertIn("Return 42.", zoom_abs["structuredContent"]["rendered"])

            # 2. Filename mistakenly placed in target without file -> actionable file hint
            file_in_target = self.client.call(
                "tools/call",
                {"name": "canvas_zoom", "arguments": {"workspaceRoot": str(root), "target": "spec.md"}},
            )["result"]
            self.assertTrue(file_in_target.get("isError"))
            self.assertIn("is a file", file_in_target["content"][0]["text"])
            self.assertIn('"file":"spec.md"', file_in_target["content"][0]["text"])

            # 3. Missing file surfaces workspaceRoot and available entries
            missing_file = self.client.call(
                "tools/call",
                {"name": "canvas_zoom", "arguments": {"workspaceRoot": str(root), "file": "nope.py", "target": "my_fn"}},
            )["result"]
            self.assertTrue(missing_file.get("isError"))
            self.assertIn(str(root), missing_file["content"][0]["text"])
            self.assertIn("spec.md", missing_file["content"][0]["text"])

            # 4. Batch canvas_fold with open + actor expands both and records claim
            batched = self.client.call(
                "tools/call",
                {
                    "name": "canvas_fold",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "files": ["spec.md", "code.py"],
                        "open": ["spec.md#my_fn", "code.py#my_fn"],
                        "level": "context",
                        "actor": "ergo-worker",
                    },
                },
            )["result"]
            self.assertFalse(batched.get("isError"), batched)
            self.assertIn("Return 42.", batched["structuredContent"]["rendered"])
            self.assertIn("return 0", batched["structuredContent"]["rendered"])
            self.assertIn("code.py#my_fn (ergo-worker)", batched["content"][0]["text"])

            # 5. In-workspace abs path + file#target shorthand in canvas_edit_section
            edited = self.client.call(
                "tools/call",
                {
                    "name": "canvas_edit_section",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "target": f"{code}#my_fn",
                        "actor": "ergo-worker",
                        "content": "def my_fn():\n    return 42\n",
                    },
                },
            )["result"]
            self.assertFalse(edited.get("isError"), edited)
            self.assertIn("return 42", code.read_text(encoding="utf-8"))
            self.assertIn("return 1", code.read_text(encoding="utf-8"))

            # 6. Unknown fold keys fail fast (F12), while harmless TitleCase/path/nested aliases normalize cleanly (0.5.3)
            bad_case_fold = self.client.call(
                "tools/call",
                {"name": "canvas_fold", "arguments": {"workspaceRoot": str(root), "BogusKey": ["spec.md"]}},
            )["result"]
            self.assertTrue(bad_case_fold.get("isError"), bad_case_fold)
            self.assertIn("BogusKey", bad_case_fold["content"][0]["text"])
            self.assertIn('"files"', bad_case_fold["content"][0]["text"])

            alias_fold = self.client.call(
                "tools/call",
                {"name": "canvas_fold", "arguments": {"Arguments": {"WorkspaceRoot": str(root), "Files": ["spec.md"]}}},
            )["result"]
            self.assertFalse(alias_fold.get("isError"), alias_fold)
            self.assertIn("my_fn", alias_fold["structuredContent"]["rendered"])

            # 7. lines: string[] alternative in canvas_edit_section (F11)
            edited_lines = self.client.call(
                "tools/call",
                {
                    "name": "canvas_edit_section",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "path": "code.py",
                        "target": "my_fn",
                        "actor": "ergo-worker",
                        "lines": ["def my_fn():", "    return 99"],
                    },
                },
            )["result"]
            self.assertFalse(edited_lines.get("isError"), edited_lines)
            self.assertIn("return 99", code.read_text(encoding="utf-8"))

            # 8. Class.method dedented edit & unambiguous method lookup preserve class indentation (0.5.3)
            cls_file = root / "engine.py"
            cls_file.write_text(
                "class Engine:\n"
                "    def factor(self):\n"
                "        return 10\n\n"
                "    def compute(self, x):\n"
                "        return x\n",
                encoding="utf-8",
            )
            edit_m1 = self.client.call(
                "tools/call",
                {
                    "name": "canvas_edit_section",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "file": "engine.py",
                        "target": "Engine.compute",
                        "actor": "ergo-worker",
                        "content": "def compute(self, x):\n    return x + self.factor()\n",
                    },
                },
            )["result"]
            self.assertFalse(edit_m1.get("isError"), edit_m1)
            edit_m2 = self.client.call(
                "tools/call",
                {
                    "name": "canvas_edit_section",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "file": "engine.py",
                        "target": "compute",
                        "actor": "ergo-worker",
                        "lines": ["def compute(self, x):", "    return x * self.factor()"],
                    },
                },
            )["result"]
            self.assertFalse(edit_m2.get("isError"), edit_m2)
            ns: dict[str, object] = {}
            exec(cls_file.read_text(encoding="utf-8"), ns)
            self.assertEqual(ns["Engine"]().compute(3), 30)  # type: ignore[operator]

    def test_multi_action_batch_grep_append_read_near_and_rollback(self) -> None:
        with tempfile.TemporaryDirectory(prefix="s0c-batch-test-") as tmp:
            root = Path(tmp)
            spec = root / "spec.md"
            mod = root / "mod.py"
            spec.write_text("# Spec\n\n## alpha\nReturn a + b.\n\n## beta\nReturn a * b.\n", encoding="utf-8")
            mod.write_text(
                "def alpha(a, b):\n    return 0\n\n"
                "def beta(a, b):\n    return 0\n",
                encoding="utf-8",
            )

            # 1. canvas_batch: ls + grep (symbol-tagged) + fold + atomic multi-edit + append + read_near
            batch_res = self.client.call(
                "tools/call",
                {
                    "name": "canvas_batch",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "actor": "batch-w1",
                        "ops": [
                            {"op": "ls"},
                            {"op": "grep", "pattern": "return 0", "files": ["mod.py"]},
                            {"op": "edit", "file": "mod.py", "target": "alpha", "lines": ["def alpha(a, b):", "    return a + b"]},
                            {"op": "edit", "file": "mod.py", "target": "beta", "lines": ["def beta(a, b):", "    return a * b"]},
                            {"op": "append", "file": "mod.py", "position": "back", "content": "\ndef gamma(x):\n    return x + 1\n"},
                            {"op": "read_near", "file": "mod.py", "beforeLines": 3, "afterLines": 3},
                        ],
                    },
                },
            )["result"]
            self.assertFalse(batch_res.get("isError"), batch_res)
            batch_txt = batch_res["content"][0]["text"]
            self.assertIn("mod.py#alpha:", batch_txt)
            self.assertIn("anchor=last_put", batch_txt)
            self.assertEqual(batch_res["structuredContent"]["writesApplied"], 3)

            ns: dict[str, object] = {}
            exec(mod.read_text(encoding="utf-8"), ns)
            self.assertEqual((ns["alpha"](2, 3), ns["beta"](2, 3), ns["gamma"](5)), (5, 6, 6))  # type: ignore[operator]

            # 2. Atomic rollback: second write fails AST check -> first file/section stays untouched
            before_spec = spec.read_text(encoding="utf-8")
            before_mod = mod.read_text(encoding="utf-8")
            rollback_res = self.client.call(
                "tools/call",
                {
                    "name": "canvas_batch",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "actor": "batch-w2",
                        "ops": [
                            {"op": "edit", "file": "spec.md", "target": "alpha", "content": "## alpha\nChanged?\n"},
                            {"op": "edit", "file": "mod.py", "target": "alpha", "content": "def alpha(:\n    return 999\n"},
                        ],
                    },
                },
            )["result"]
            self.assertTrue(rollback_res.get("isError"), rollback_res)
            self.assertIn("SyntaxError", rollback_res["content"][0]["text"])
            self.assertEqual(spec.read_text(encoding="utf-8"), before_spec)
            self.assertEqual(mod.read_text(encoding="utf-8"), before_mod)

            # 3. canvas_edit_section(returnFold=False) omits re-folded body & edits[] works atomically
            compact_res = self.client.call(
                "tools/call",
                {
                    "name": "canvas_edit_section",
                    "arguments": {
                        "workspaceRoot": str(root),
                        "actor": "batch-w1",
                        "returnFold": False,
                        "edits": [
                            {"file": "mod.py", "target": "alpha", "lines": ["def alpha(a, b):", "    return a + b + 1"]},
                            {"file": "mod.py", "target": "beta", "lines": ["def beta(a, b):", "    return a * b + 1"]},
                        ],
                    },
                },
            )["result"]
            self.assertFalse(compact_res.get("isError"), compact_res)
            self.assertEqual(compact_res["structuredContent"]["rendered"], "")
            self.assertNotIn("| def alpha", compact_res["content"][0]["text"])
            ns2: dict[str, object] = {}
            exec(mod.read_text(encoding="utf-8"), ns2)
            self.assertEqual((ns2["alpha"](2, 3), ns2["beta"](2, 3)), (6, 7))  # type: ignore[operator]

            # 4. Concurrent cross-process canvas_batch writes to different sections of ONE file
            errors: list[str] = []

            def worker(fn_name: str, val: int) -> None:
                c = McpClient()
                try:
                    c.call("initialize", {"protocolVersion": "2024-11-05"})
                    res = c.call(
                        "tools/call",
                        {
                            "name": "canvas_batch",
                            "arguments": {
                                "workspaceRoot": str(root),
                                "actor": fn_name,
                                "ops": [
                                    {"op": "fold", "files": ["mod.py"], "open": [f"mod.py#{fn_name}"], "level": "names"},
                                    {"op": "edit", "file": "mod.py", "target": fn_name, "content": f"def {fn_name}(a, b):\n    return {val}\n"},
                                ],
                            },
                        },
                    )["result"]
                    if res.get("isError"):
                        errors.append(f"{fn_name}: {res}")
                finally:
                    c.close()

            threads = [
                threading.Thread(target=worker, args=("alpha", 101)),
                threading.Thread(target=worker, args=("beta", 202)),
            ]
            for t in threads:
                t.start()
            for t in threads:
                t.join()
            self.assertEqual(errors, [])
            ns3: dict[str, object] = {}
            exec(mod.read_text(encoding="utf-8"), ns3)
            self.assertEqual((ns3["alpha"](0, 0), ns3["beta"](0, 0)), (101, 202))  # type: ignore[operator]


    def test_batch_reads_see_only_preceding_writes(self) -> None:
        with tempfile.TemporaryDirectory(prefix="s0c-batch-order-") as tmp:
            root = Path(tmp)
            file = root / "spec.md"
            file.write_bytes("# Spec\r\n\r\nUNCHANGED\u2028TEXT\r\n".encode())
            if os.name != "nt":
                file.chmod(0o751)
            result = self.client.call("tools/call", {
                "name": "canvas_batch",
                "arguments": {"workspaceRoot": tmp, "returnFold": True, "ops": [
                    {"op": "append", "file": "spec.md", "position": "back", "content": "## First\r\nphase_one"},
                    {"op": "grep", "pattern": "phase_", "files": ["spec.md"]},
                    {"op": "fold", "files": ["spec.md"], "level": "full"},
                    {"op": "zoom", "file": "spec.md", "target": "First", "level": "names"},
                    {"op": "ls"},
                    {"op": "read_near", "beforeLines": 0, "afterLines": 1},
                    {"op": "append", "file": "spec.md", "position": "back", "content": "## Second\r\nphase_two"},
                    {"op": "grep", "pattern": "phase_", "files": ["spec.md"]},
                ]},
            })["result"]
            self.assertFalse(result.get("isError"), result)
            steps = result["structuredContent"]["results"]
            self.assertEqual([step["step"] for step in steps], list(range(1, 9)))
            self.assertEqual([hit["text"] for hit in steps[1]["matches"]], ["phase_one"])
            self.assertTrue(steps[3]["targetMatched"])
            self.assertEqual(steps[4]["entries"][0]["file"], "spec.md")
            self.assertEqual(steps[5]["anchorSource"], "last_put")
            self.assertEqual(steps[5]["anchor"], 4)
            self.assertNotEqual(steps[0]["sha256"], steps[6]["sha256"])
            self.assertEqual([hit["text"] for hit in steps[7]["matches"]], ["phase_one", "phase_two"])
            text = result["content"][0]["text"]
            fold = text.split("[3 fold]", 1)[1].split("[4 zoom]", 1)[0]
            self.assertIn("phase_one", fold)
            self.assertNotIn("phase_two", fold)
            self.assertIn("phase_one", text.split("[6 read_near]", 1)[1].split("[7 append]", 1)[0])
            self.assertIn("First, Second", text.split("[post-edit fold]", 1)[1])
            self.assertEqual(
                file.read_bytes(),
                "# Spec\r\n\r\nUNCHANGED\u2028TEXT\r\n## First\r\nphase_one\r\n## Second\r\nphase_two\r\n".encode(),
            )
            if os.name != "nt":
                self.assertEqual(stat.S_IMODE(file.stat().st_mode), 0o751)

    def test_batch_refusals_leave_worktree_cursors_and_claims_unchanged(self) -> None:
        with tempfile.TemporaryDirectory(prefix="s0c-batch-refusal-") as tmp:
            root = Path(tmp)
            files = {"a.md": b"# A\n", "b.md": b"# B\n"}
            for file, content in files.items():
                (root / file).write_bytes(content)
            append_a = {"op": "append", "file": "a.md", "position": "back", "content": "## New\nstaged"}
            cases = [
                (
                    [
                        append_a,
                        {"op": "zoom", "file": "a.md", "target": "New"},
                        {"op": "grep", "pattern": "[", "regex": True},
                    ],
                    "Invalid grep regex",
                ),
                (
                    [append_a, {"op": "append", "file": "b.md", "position": "back", "content": "also staged"}, {"op": "zoom", "file": "gone.md", "target": "x"}],
                    "gone.md",
                ),
                ([append_a, {"op": "fold", "dir": "."}], "explicit files for fold"),
            ]
            for ops, message in cases:
                with self.subTest(message=message):
                    result = self.client.call("tools/call", {
                        "name": "canvas_batch",
                        "arguments": {"workspaceRoot": tmp, "actor": "batch-refusal", "ops": ops},
                    })["result"]
                    self.assertTrue(result.get("isError"), result)
                    self.assertIn(message, result["content"][0]["text"])
                    for file, content in files.items():
                        self.assertEqual((root / file).read_bytes(), content)
                    self.assertFalse((root / ".sub0canvas-lock" / "claims.ndjson").exists())

    def test_read_only_batch_can_fold_directory_without_metadata_files(self) -> None:
        with tempfile.TemporaryDirectory(prefix="s0c-batch-directory-") as tmp:
            root = Path(tmp)
            (root / "spec.md").write_bytes(b"# Spec\n")
            (root / ".gitignore").write_bytes(b"ignored.md\n")
            (root / "ignored.md").write_bytes(b"# Ignored\n")
            git = ["git", "-C", tmp]
            subprocess.run([*git, "init", "-q"], check=True, capture_output=True)
            subprocess.run([*git, "add", "spec.md", ".gitignore"], check=True, capture_output=True)
            subprocess.run([
                *git, "-c", "user.name=Test", "-c", "user.email=test@example.test",
                "commit", "-qm", "Create directory fold fixture",
            ], check=True, capture_output=True)
            result = self.client.call("tools/call", {
                "name": "canvas_batch",
                "arguments": {"workspaceRoot": tmp, "ops": [{"op": "fold", "dir": ".", "level": "full"}]},
            })["result"]
            self.assertFalse(result.get("isError"), result)
            self.assertIn("spec.md", result["content"][0]["text"])
            self.assertNotIn("# Ignored", result["content"][0]["text"])
            self.assertFalse((root / ".sub0canvas-lock").exists())

    def test_batch_claim_conflict_at_publication_prevents_write(self) -> None:
        server = load_server()
        with tempfile.TemporaryDirectory(prefix="s0c-batch-claim-race-") as tmp:
            root = Path(tmp)
            file = root / "spec.md"
            original = b"# Spec\n\n## Existing\nOriginal body\n"
            file.write_bytes(original)
            publish = server._BatchView.publish

            def claim_then_publish(view, actor):
                server._acquire_claim(root, "spec.md", "Existing", "other-agent")
                return publish(view, actor)

            with patch.object(server._BatchView, "publish", claim_then_publish):
                with self.assertRaisesRegex(server.FoldToolError, "claimed by actor 'other-agent'"):
                    server.handle_batch({
                        "workspaceRoot": tmp,
                        "actor": "writing-agent",
                        "ops": [
                            {"op": "edit", "file": "spec.md", "target": "Existing", "content": "## Existing\nNew body"},
                            {"op": "zoom", "file": "spec.md", "target": "Existing"},
                        ],
                    })
            self.assertEqual(file.read_bytes(), original)
            self.assertEqual([c["actor"] for c in server._claims_for(root)], ["other-agent"])
            self.assertIsNone(server._get_last_put(root, "writing-agent"))

    def test_one_claim_store_refuses_every_writer_and_a_put_is_recorded_with_its_write(self) -> None:
        server = load_server()
        with tempfile.TemporaryDirectory(prefix="s0c-one-claim-") as tmp:
            root = Path(tmp)
            original = b"def f():\n    return 1\n\ndef g():\n    return 2\n"
            (root / "m.py").write_bytes(original)
            exe = server.find_executable()

            def tool(*args: str, request: dict | None = None) -> subprocess.CompletedProcess:
                return subprocess.run([str(exe), *args], input=None if request is None else json.dumps(request).encode(),
                                      capture_output=True, timeout=30)

            self.assertEqual(tool("claim", "take", "--root", tmp, "--actor", "shell", "m.py#f").returncode, 0)
            refused = self.client.call("tools/call", {"name": "canvas_edit_section", "arguments": {
                "workspaceRoot": tmp, "actor": "mcp", "file": "m.py", "target": "f", "content": "def f():\n    return 3"}})["result"]
            self.assertIn("claimed by actor 'shell'", refused["content"][0]["text"])
            self.assertEqual((root / "m.py").read_bytes(), original)
            # A claim taken through MCP refuses the command's writer, whatever name it gives the lines.
            self.client.call("tools/call", {"name": "canvas_zoom", "arguments": {
                "workspaceRoot": tmp, "actor": "mcp", "file": "m.py", "target": "g"}})
            write = {"publish": True, "actor": "shell", "writes": [{"path": "m.py", "base": server._content_id(original),
                                                             "text": original.decode().replace("return 2", "return 20")}]}
            blocked = tool("edit", "--root", tmp, "--request", "-", request=write)
            self.assertIn(b"m.py#g is currently claimed by actor 'mcp'", blocked.stderr)
            self.assertEqual((root / "m.py").read_bytes(), original)
            # A section nobody claims is written, and where it was written is kept for the next read.
            kept = self.client.call("tools/call", {"name": "canvas_batch", "arguments": {"workspaceRoot": tmp, "actor": "shell", "ops": [
                {"op": "edit", "file": "m.py", "target": "f", "content": "def f():\n    return 4"}]}})["result"]
            self.assertFalse(kept.get("isError"), kept)
            near = self.client.call("tools/call", {"name": "canvas_batch", "arguments": {"workspaceRoot": tmp, "actor": "shell", "ops": [
                {"op": "read_near", "beforeLines": 0, "afterLines": 0}]}})["result"]
            self.assertIn("anchor=last_put@1", near["content"][0]["text"])

    def test_batch_rejects_retargeted_symlink_before_publication(self) -> None:
        server = load_server()
        with tempfile.TemporaryDirectory(prefix="s0c-batch-alias-race-") as tmp:
            root = Path(tmp)
            first, second, alias = (root / name for name in ("first.md", "second.md", "alias.md"))
            first.write_bytes(b"# First\n")
            second.write_bytes(b"# Second\n")
            try:
                alias.symlink_to(first.name)
            except OSError:
                self.skipTest("File symlinks are unavailable")
            publish = server._BatchView.publish

            def retarget_then_publish(view, actor):
                alias.unlink()
                alias.symlink_to(second.name)
                return publish(view, actor)

            with patch.object(server._BatchView, "publish", retarget_then_publish):
                for ops in (
                    [
                        {"op": "grep", "pattern": "First"},
                        {"op": "append", "file": first.name, "position": "back", "content": "staged"},
                    ],
                    [{"op": "append", "file": alias.name, "position": "back", "content": "staged"}],
                ):
                    with self.subTest(ops=ops):
                        with self.assertRaisesRegex(server.FoldToolError, "alias.md resolved to a different file"):
                            server.handle_batch({"workspaceRoot": tmp, "ops": ops})
                        self.assertEqual(first.read_bytes(), b"# First\n")
                        self.assertEqual(second.read_bytes(), b"# Second\n")
                        self.assertFalse((root / ".sub0canvas-lock" / "claims.ndjson").exists())
                        alias.unlink()
                        alias.symlink_to(first.name)

    def test_compact_text_mode_env_workspace_f18_hint_and_doc_claim_filter(self) -> None:
        server = load_server()
        with tempfile.TemporaryDirectory(prefix="s0c-text-env-test-") as tmp:
            root = Path(tmp)
            spec = root / "design.md"
            code = root / "code.py"
            spec.write_text("# Top\n## work_fn\nSpec rules.\n", encoding="utf-8")
            code.write_text("def work_fn(x):\n    return x\n", encoding="utf-8")

            # 1. SUB0CANVAS_COMPACT_RESPONSES=text omits structuredContent completely while =1 keeps metadata
            text_client = McpClient(compact="text", env_extra={"SUB0CANVAS_WORKSPACE": str(root)})
            self.addCleanup(text_client.close)
            init = text_client.call("initialize", {"protocolVersion": "2024-11-05"})
            self.assertIn("result", init)

            folded = text_client.call(
                "tools/call",
                {
                    "name": "canvas_fold",
                    "arguments": {
                        "files": ["design.md", "code.py"],
                        "open": ["*#work_fn"],
                        "isolated": True,
                        "actor": "w1",
                    },
                },
            )["result"]
            self.assertFalse(folded.get("isError"), folded)
            self.assertNotIn("structuredContent", folded)
            rendered_text = folded["content"][0]["text"]
            self.assertIn("Spec rules.", rendered_text)
            self.assertIn("return x", rendered_text)
            # Doc section omitted from active claims while code section is claimed
            self.assertIn("# active-claims: code.py#work_fn (w1)", rendered_text)
            self.assertNotIn("design.md#work_fn", rendered_text)

            # 2. Edit omitting workspaceRoot works via SUB0CANVAS_WORKSPACE
            edited = text_client.call(
                "tools/call",
                {
                    "name": "canvas_edit_section",
                    "arguments": {
                        "file": "code.py",
                        "target": "work_fn",
                        "actor": "w1",
                        "content": "def work_fn(x):\n    return x + 1",
                    },
                },
            )["result"]
            self.assertFalse(edited.get("isError"), edited)
            self.assertNotIn("structuredContent", edited)
            self.assertIn("return x + 1", code.read_text(encoding="utf-8"))

            # 3. F18: omitted workspaceRoot & omitted SUB0CANVAS_WORKSPACE with external abs path yields actionable hint
            outside = root / "code.py"
            with patch.dict(os.environ, {}, clear=False):
                os.environ.pop("SUB0CANVAS_WORKSPACE", None)
                cwd_client = McpClient(compact="text")
                self.addCleanup(cwd_client.close)
                cwd_client.call("initialize", {"protocolVersion": "2024-11-05"})
                err = cwd_client.call(
                    "tools/call",
                    {
                        "name": "canvas_edit_section",
                        "arguments": {
                            "file": str(outside),
                            "target": "work_fn",
                            "actor": "w1",
                            "content": "def work_fn(x):\n    return x + 2",
                        },
                    },
                )["result"]
                self.assertTrue(err.get("isError"), err)
                err_txt = err["content"][0]["text"]
                self.assertIn(f'workspaceRoot="{root.resolve()}"', err_txt)
                self.assertIn("SUB0CANVAS_WORKSPACE", err_txt)


if __name__ == "__main__":
    unittest.main(verbosity=2)
