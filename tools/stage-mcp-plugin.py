#!/usr/bin/env python3
"""Stage a standalone plugin with `python3 tools/stage-mcp-plugin.py HOST DEST`.

HOST is antigravity, claude, codex, or vscode. DEST must be absent or an empty directory.
For Codex, DEST is a local marketplace containing the plugin.
The plugin requires Python 3 and the native sub0canvas CLI. Put the CLI on PATH
or set SUB0CANVAS_EXE in the environment inherited by the host.
"""

import argparse
import json
import shutil
from pathlib import Path


REPO = Path(__file__).resolve().parents[1]
SOURCE = REPO / "antigravity"
VSCODE = REPO / "vscode-extension"
SERVER = Path("bin/sub0canvas_mcp.py")
SCRIPT = Path("bin/canvas_script.py")
SKILL = Path("skills/sub0canvas-folding/SKILL.md")
LICENSE = Path("LICENSE.md")


def write_json(path: Path, data: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


def write_codex_marketplace(destination: Path, package_path: Path) -> None:
    metadata = json.loads((SOURCE / "plugin.json").read_text(encoding="utf-8"))
    plugin = destination / package_path
    write_json(plugin / ".codex-plugin/plugin.json", {
        "name": metadata["name"],
        "version": metadata["version"],
        "description": "Fold, navigate and edit source documents through Sub0Canvas MCP tools.",
        "repository": metadata["repository"],
        "license": "MIT",
        "skills": "./skills/",
        "mcpServers": "./.mcp.json",
        "interface": {"displayName": metadata["displayName"]},
    })
    write_json(plugin / ".mcp.json", {"mcpServers": {"canvas": {
        "command": "python3",
        "args": [SERVER.as_posix()],
        # Codex resolves a relative cwd from the installed plugin directory.
        "cwd": ".",
        "env_vars": [
            "SUB0CANVAS_EXE",
            "SUB0CANVAS_WORKSPACE",
            "SUB0CANVAS_MCP_COMPACT_RESPONSES",
        ],
    }}})
    write_json(destination / ".agents/plugins/marketplace.json", {
        "name": "sub0canvas-local",
        "interface": {"displayName": "Sub0Canvas Local"},
        "plugins": [{
            "name": metadata["name"],
            "source": {"source": "local", "path": "./" + package_path.as_posix()},
            "policy": {"installation": "AVAILABLE", "authentication": "ON_INSTALL"},
            "category": "Productivity",
        }],
    })


def stage(host: str, destination: Path) -> None:
    if destination.is_symlink() or (destination.exists() and (not destination.is_dir() or any(destination.iterdir()))):
        raise ValueError(f"destination must be absent or an empty directory: {destination}")

    package_path = Path("plugins/sub0canvas") if host == "codex" else Path()
    package = destination / package_path
    files = {SERVER: SOURCE / SERVER, SCRIPT: SOURCE / SCRIPT, SKILL: SOURCE / SKILL, LICENSE: REPO / LICENSE}
    files.update({path.relative_to(SOURCE): path for path in sorted((SOURCE / "prompts").rglob("*.md"))})
    if host == "antigravity":
        files.update({Path(name): SOURCE / name for name in ("plugin.json", "mcp_config.json")})
    elif host == "vscode":
        files.update({Path(name): VSCODE / name for name in (
            "package.json", "extension.js", "README.md", "CHANGELOG.md", ".vscodeignore",
            "images/icon.png", "images/banner.webp",
        )})
        files[Path("LICENSE")] = files.pop(LICENSE)

    for target, source in files.items():
        path = package / target
        path.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, path)

    if host == "claude":
        metadata = json.loads((SOURCE / "plugin.json").read_text(encoding="utf-8"))
        write_json(destination / ".claude-plugin/plugin.json", {
            "name": metadata["name"],
            "version": metadata["version"],
            "description": "Fold, navigate and edit source documents through Sub0Canvas MCP tools.",
            "repository": metadata["repository"],
            "license": "MIT",
        })
        write_json(destination / ".mcp.json", {"mcpServers": {"canvas": {
            "type": "stdio",
            "command": "python3",
            "args": ["${CLAUDE_PLUGIN_ROOT}/" + SERVER.as_posix()],
        }}})
    elif host == "codex":
        write_codex_marketplace(destination, package_path)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("host", choices=("antigravity", "claude", "codex", "vscode"))
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    try:
        stage(args.host, args.destination)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
