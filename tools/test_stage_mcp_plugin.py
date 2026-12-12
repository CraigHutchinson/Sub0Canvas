"""Run with `SUB0CANVAS_EXE=/path/to/sub0canvas python3 tools/test_stage_mcp_plugin.py`."""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


STAGER = Path(__file__).with_name("stage-mcp-plugin.py").resolve()
REPO = STAGER.parents[1]
HOSTS = {
    "antigravity": ("mcp_config.json", "${PLUGIN_ROOT}"),
    "claude": (".mcp.json", "${CLAUDE_PLUGIN_ROOT}"),
}
EXPECTED_TOOLS = {"canvas_fold", "canvas_zoom", "canvas_edit_section", "canvas_batch", "canvas_info"}


def run_stager(host: str, destination: Path) -> subprocess.CompletedProcess:
    return subprocess.run([sys.executable, str(STAGER), host, str(destination)],
                          text=True, capture_output=True, timeout=10)


class PluginPackages(unittest.TestCase):
    def test_installed_server_uses_path_instead_of_adjacent_build(self) -> None:
        cli = Path(os.environ["SUB0CANVAS_EXE"]).resolve(strict=True)
        exe = "sub0canvas.exe" if os.name == "nt" else "sub0canvas"
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            plugin = root / "antigravity"
            staged = run_stager("antigravity", plugin)
            self.assertEqual(staged.returncode, 0, staged.stderr)
            decoy = root / "build/default" / exe
            expected = root / "on-path" / exe
            for executable in (decoy, expected):
                executable.parent.mkdir(parents=True)
                shutil.copy2(cli, executable)
            workspace = root / "unrelated workspace"
            workspace.mkdir()
            env = dict(os.environ)
            del env["SUB0CANVAS_EXE"]
            env["PATH"] = os.pathsep.join((str(expected.parent), env.get("PATH", "")))
            requests = [
                {"id": 1, "method": "initialize", "params": {"protocolVersion": "2024-11-05"}},
                {"method": "notifications/initialized"},
                {"id": 2, "method": "tools/call", "params": {
                    "name": "canvas_info", "arguments": {"workspaceRoot": str(workspace)},
                }},
            ]
            result = subprocess.run(
                [sys.executable, str(plugin / "bin/sub0canvas_mcp.py")], cwd=workspace, env=env,
                input="".join(json.dumps({"jsonrpc": "2.0", **request}) + "\n" for request in requests),
                text=True, capture_output=True, timeout=30,
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            reply = json.loads(result.stdout.splitlines()[-1])["result"]
            self.assertFalse(reply.get("isError"), reply)
            self.assertEqual(Path(reply["structuredContent"]["executable"]), expected.resolve())

    def test_installable_plugin_contracts(self) -> None:
        cli = os.environ.get("SUB0CANVAS_EXE")
        self.assertTrue(cli, "Set SUB0CANVAS_EXE to the native sub0canvas CLI")
        cli = str(Path(cli).resolve(strict=True))
        schemas = {}
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            workspace = root / "unrelated workspace"
            workspace.mkdir()
            for host, (config_name, root_variable) in HOSTS.items():
                with self.subTest(host=host):
                    staging = root / "stage" / host
                    result = run_stager(host, staging)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    plugin = root / "installed plugins" / host
                    shutil.copytree(staging, plugin)
                    shutil.rmtree(staging)
                    manifest = "plugin.json" if host == "antigravity" else ".claude-plugin/plugin.json"
                    self.assertEqual({p.relative_to(plugin).as_posix() for p in plugin.rglob("*") if p.is_file()}, {
                        config_name, manifest, "LICENSE.md", "bin/sub0canvas_mcp.py", "bin/canvas_script.py", "skills/sub0canvas-folding/SKILL.md",
                    })
                    self.assertEqual((plugin / "LICENSE.md").read_bytes(), (REPO / "LICENSE.md").read_bytes())

                    config = json.loads((plugin / config_name).read_text(encoding="utf-8"))["mcpServers"]["canvas"]
                    self.assertEqual(config["command"], "python3")
                    self.assertEqual(len(config["args"]), 1)
                    self.assertTrue(config["args"][0].startswith(root_variable + "/"))
                    args = [arg.replace(root_variable, str(plugin)) for arg in config["args"]]
                    messages = [
                        {"id": 1, "method": "initialize", "params": {"protocolVersion": "2024-11-05"}},
                        {"method": "notifications/initialized"},
                        {"id": 2, "method": "tools/list"},
                        {"id": 3, "method": "tools/call", "params": {
                            "name": "canvas_info", "arguments": {"workspaceRoot": str(workspace)},
                        }},
                    ]
                    result = subprocess.run(
                        [sys.executable, *args], cwd=workspace, env={**os.environ, "SUB0CANVAS_EXE": cli},
                        input="".join(json.dumps({"jsonrpc": "2.0", **msg}) + "\n" for msg in messages),
                        text=True, capture_output=True, timeout=30,
                    )
                    self.assertEqual(result.returncode, 0, result.stderr)
                    replies = {msg["id"]: msg["result"] for msg in map(json.loads, result.stdout.splitlines())}
                    self.assertEqual(set(replies), {1, 2, 3})
                    self.assertEqual(replies[1]["protocolVersion"], "2024-11-05")
                    schemas[host] = {tool["name"]: tool["inputSchema"] for tool in replies[2]["tools"]}
                    self.assertEqual(set(schemas[host]), EXPECTED_TOOLS)
                    self.assertFalse(replies[3].get("isError"), replies[3])
                    info = replies[3]["structuredContent"]
                    self.assertEqual(Path(info["executable"]), Path(cli))
                    self.assertEqual(Path(info["workspaceRoot"]), workspace.resolve())
                    self.assertIn("sub0canvas fold", info["foldHelp"])
            self.assertEqual(schemas.get("antigravity"), schemas.get("claude"))

    def test_refuses_nonempty_destination(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            destination = Path(tmp)
            sentinel = destination / ".keep"
            sentinel.write_text("keep", encoding="utf-8")
            result = run_stager("claude", destination)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("empty directory", result.stderr)
            self.assertEqual(list(destination.iterdir()), [sentinel])
            self.assertEqual(sentinel.read_text(encoding="utf-8"), "keep")


if __name__ == "__main__":
    unittest.main()
