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
EXPECTED_TOOLS = {"canvas_fold", "canvas_zoom", "canvas_edit_section", "canvas_grep"}   # the default tool set; batch and info stay callable but unlisted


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
                    prompt_files = {
                        p.relative_to(REPO / "antigravity").as_posix()
                        for p in (REPO / "antigravity" / "prompts").rglob("*.md")
                    }
                    self.assertEqual({p.relative_to(plugin).as_posix() for p in plugin.rglob("*") if p.is_file()}, {
                        config_name, manifest, "LICENSE.md", "bin/sub0canvas_mcp.py", "bin/canvas_script.py", "skills/sub0canvas-folding/SKILL.md",
                    } | prompt_files)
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

    def test_codex_marketplace_launch_and_workspace_fold(self) -> None:
        cli = Path(os.environ["SUB0CANVAS_EXE"]).resolve(strict=True)
        fixture = Path("docs/guide.md")
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            staging = root / "stage"
            result = run_stager("codex", staging)
            self.assertEqual(result.returncode, 0, result.stderr)

            marketplace = root / "local marketplace"
            staging.rename(marketplace)
            index = json.loads((marketplace / ".agents/plugins/marketplace.json").read_text(encoding="utf-8"))
            self.assertEqual(index["name"], "sub0canvas-local")
            entry, = index["plugins"]
            self.assertEqual(entry["name"], "sub0canvas")
            self.assertEqual(entry["source"], {"source": "local", "path": "./plugins/sub0canvas"})
            plugin = root / "installed plugin"
            shutil.copytree(marketplace / entry["source"]["path"], plugin)
            shutil.rmtree(marketplace)

            manifest = json.loads((plugin / ".codex-plugin/plugin.json").read_text(encoding="utf-8"))
            self.assertEqual(manifest["name"], entry["name"])
            self.assertEqual(manifest["mcpServers"], "./.mcp.json")
            self.assertEqual(manifest["skills"], "./skills/")
            self.assertTrue((plugin / manifest["skills"] / "sub0canvas-folding/SKILL.md").is_file())
            self.assertEqual((plugin / "LICENSE.md").read_bytes(), (REPO / "LICENSE.md").read_bytes())
            config = json.loads((plugin / manifest["mcpServers"]).read_text(encoding="utf-8"))["mcpServers"]["canvas"]
            self.assertEqual(config["command"], "python3")
            self.assertEqual(config["args"], ["bin/sub0canvas_mcp.py"])
            self.assertEqual(config["cwd"], ".")
            forwarded = {"SUB0CANVAS_EXE", "SUB0CANVAS_WORKSPACE", "SUB0CANVAS_MCP_COMPACT_RESPONSES"}
            self.assertEqual(set(config["env_vars"]), forwarded)

            workspace = root / "unrelated workspace"
            (workspace / fixture.parent).mkdir(parents=True)
            shutil.copyfile(REPO / "fixtures/sandbox/tree" / fixture, workspace / fixture)
            explicit = root / "explicit workspace"
            explicit.mkdir()
            env = {name: value for name, value in os.environ.items() if name not in forwarded}
            env.update(SUB0CANVAS_EXE=str(cli), SUB0CANVAS_WORKSPACE=str(workspace))

            def call(request_id: int, name: str, **arguments: object) -> dict:
                return {"id": request_id, "method": "tools/call", "params": {"name": name, "arguments": arguments}}

            fold = call(5, "canvas_fold", files=[fixture.as_posix()], level="full")

            def launch(messages: list[dict], runtime_env: dict[str, str]) -> dict:
                initial = [
                    {"id": 1, "method": "initialize", "params": {"protocolVersion": "2024-11-05"}},
                    {"method": "notifications/initialized"},
                ]
                # Use this test's Python interpreter, as for the other staged hosts.
                run = subprocess.run(
                    [sys.executable, *config["args"]], cwd=plugin / config["cwd"], env=runtime_env,
                    input="".join(json.dumps({"jsonrpc": "2.0", **msg}) + "\n" for msg in initial + messages),
                    text=True, capture_output=True, timeout=30,
                )
                self.assertEqual(run.returncode, 0, run.stderr)
                return {msg["id"]: msg["result"] for msg in map(json.loads, run.stdout.splitlines())}

            replies = launch([
                {"id": 2, "method": "tools/list"},
                call(3, "canvas_info"),
                call(4, "canvas_info", workspaceRoot=str(explicit)),
                fold,
            ], env)
            self.assertEqual(set(replies), {1, 2, 3, 4, 5})
            self.assertEqual(replies[1]["protocolVersion"], "2024-11-05")
            self.assertEqual(replies[1]["serverInfo"]["version"], manifest["version"])
            self.assertEqual({tool["name"] for tool in replies[2]["tools"]}, EXPECTED_TOOLS)

            for request_id, expected_root in ((3, workspace), (4, explicit)):
                info = replies[request_id]
                self.assertFalse(info.get("isError"), info)
                details = info["structuredContent"]
                self.assertEqual(Path(details["executable"]), cli)
                self.assertEqual(Path(details["workspaceRoot"]), expected_root.resolve())
                self.assertIn("sub0canvas fold", details["foldHelp"])

            full = replies[5]
            self.assertFalse(full.get("isError"), full)
            view = full["structuredContent"]
            self.assertEqual(Path(view["workspaceRoot"]), workspace.resolve())
            self.assertEqual(view["files"], [fixture.as_posix()])
            self.assertIn("Call start once.", view["rendered"])
            self.assertIn(view["rendered"], full["content"][0]["text"])

            compact = launch([fold], {**env, "SUB0CANVAS_MCP_COMPACT_RESPONSES": "text"})[5]
            self.assertFalse(compact.get("isError"), compact)
            self.assertEqual(compact["content"], full["content"])
            self.assertNotIn("structuredContent", compact)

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
