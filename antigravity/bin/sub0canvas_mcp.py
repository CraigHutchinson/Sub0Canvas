#!/usr/bin/env python3
"""Sub0Canvas stdio MCP Server + MCP App viewer for Antigravity IDE.

Zero external dependencies (Python 3 stdlib only). Mirrors the workspace path
safety and fold-budget contract of tools/vscode-fold.mjs while exposing:
  - sub0canvas_fold  (with ui://sub0canvas/viewer.html aux_pane + global app)
  - sub0canvas_zoom  (progressive symbol/heading/range zoom-in)
  - sub0canvas_info  (CLI readiness & capabilities)
"""

from __future__ import annotations

import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Any

PROTOCOL_VERSION = "2024-11-05"
SERVER_NAME = "sub0canvas"
SERVER_VERSION = "0.5.0"
APP_URI = "ui://sub0canvas/viewer.html"
APP_MIME = "text/html;profile=mcp-app"

MAX_FILE_PATH_LEN = 1024
MAX_FILES = 16
MAX_SOURCE_BYTES = 8 * 1024 * 1024
DEFAULT_LEVEL = "context"
DEFAULT_BUDGET = 16_000
MAX_BUDGET_BYTES = 64 * 1024
MAX_OUTPUT_BYTES = 128 * 1024
TIMEOUT_SEC = 30
LEVELS = ("line", "names", "context", "declarations", "full")
RANGE_RE = re.compile(r"^[0-9]{1,7}-[0-9]{1,7}$")
WIN_ROOT_RE = re.compile(r"^[A-Za-z]:[\\/]|^\\\\")


class FoldToolError(Exception):
    """Actionable error surfaced to the caller."""


def find_executable() -> Path:
    env_exe = os.environ.get("SUB0CANVAS_EXE", "").strip()
    if env_exe:
        p = Path(env_exe).expanduser().resolve()
        if p.is_file() and os.access(p, os.X_OK):
            return p
        raise FoldToolError(f"SUB0CANVAS_EXE is not an executable file: {p}")

    exe_name = "sub0canvas.exe" if os.name == "nt" else "sub0canvas"
    # Resolve relative to <repo>/antigravity/bin/sub0canvas_mcp.py (following symlinks)
    repo_root = Path(__file__).resolve().parents[2]
    candidates = [
        repo_root / "build" / "default" / exe_name,
        repo_root / "out" / "build" / "default" / exe_name,
        repo_root / "out" / "build" / "dev" / exe_name,
    ]
    for cand in candidates:
        if cand.is_file() and os.access(cand, os.X_OK):
            return cand

    which = shutil.which(exe_name)
    if which:
        return Path(which).resolve()

    raise FoldToolError(
        "Sub0Canvas CLI is unavailable; build sub0canvas_app in Sub0Canvas "
        "or set SUB0CANVAS_EXE to the built binary."
    )


def resolve_root(workspace_root: str | None) -> Path:
    raw = (workspace_root or os.environ.get("SUB0CANVAS_WORKSPACE") or os.getcwd()).strip()
    if not raw:
        raise FoldToolError("workspaceRoot cannot be empty")
    try:
        root = Path(raw).expanduser().resolve(strict=True)
    except OSError as exc:
        raise FoldToolError(f"Cannot resolve workspaceRoot ({exc.strerror or exc}): {raw}") from exc
    if not root.is_dir():
        raise FoldToolError(f"workspaceRoot is not a directory: {raw}")
    return root


def is_within(root: Path, candidate: Path) -> bool:
    try:
        rel = candidate.relative_to(root)
    except ValueError:
        return False
    return str(rel) not in ("", ".")


def resolve_file(root: Path, rel_path: str) -> tuple[str, int]:
    if (
        not isinstance(rel_path, str)
        or not rel_path
        or len(rel_path) > MAX_FILE_PATH_LEN
        or "\0" in rel_path
        or os.path.isabs(rel_path)
        or WIN_ROOT_RE.match(rel_path)
        or ".." in re.split(r"[\\/]", rel_path)
    ):
        raise FoldToolError(f"file must be a non-empty workspace-relative path: {rel_path!r}")

    try:
        candidate = (root / rel_path).resolve(strict=True)
    except OSError as exc:
        raise FoldToolError(f"Cannot resolve workspace file ({exc.strerror or exc}): {rel_path}") from exc

    if not is_within(root, candidate):
        raise FoldToolError(f"file must resolve inside workspaceRoot: {rel_path}")
    if not candidate.is_file():
        raise FoldToolError(f"file must be a regular file: {rel_path}")

    portable = candidate.relative_to(root).as_posix()
    return portable, candidate.stat().st_size


def validate_range(reveal: str) -> str:
    if not isinstance(reveal, str) or not RANGE_RE.match(reveal):
        raise FoldToolError("reveal must be an ordered positive line range such as 12-24")
    a, b = (int(x) for x in reveal.split("-", 1))
    if a < 1 or a > b:
        raise FoldToolError("reveal must be an ordered positive line range such as 12-24")
    return reveal


def run_cli(exe: Path, cwd: Path, args: list[str]) -> str:
    try:
        proc = subprocess.run(
            [str(exe), *args],
            cwd=str(cwd),
            stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            timeout=TIMEOUT_SEC,
            check=False,
        )
    except subprocess.TimeoutExpired as exc:
        raise FoldToolError(f"Sub0Canvas CLI exceeded {TIMEOUT_SEC}s timeout") from exc
    except OSError as exc:
        raise FoldToolError(f"Cannot start Sub0Canvas CLI: {exc}") from exc

    if len(proc.stdout) > MAX_OUTPUT_BYTES:
        raise FoldToolError("Fold output exceeded 128 KiB; choose a lower detail level or budget")
    if proc.returncode != 0:
        err = proc.stderr.decode("utf-8", errors="replace").strip()[:4096]
        raise FoldToolError(err or f"Sub0Canvas CLI exited with code {proc.returncode}")
    return proc.stdout.decode("utf-8", errors="replace")


def handle_fold(args: dict[str, Any]) -> dict[str, Any]:
    root = resolve_root(args.get("workspaceRoot"))
    files = args.get("files")
    level = args.get("level", DEFAULT_LEVEL)
    budget = args.get("budget", DEFAULT_BUDGET)
    reveal = args.get("reveal")
    open_targets = args.get("open") or []

    # Entrypoint launches call tools with {} — return a helpful default view.
    if not files:
        exe_str = ""
        try:
            exe_str = str(find_executable())
        except FoldToolError as exc:
            exe_str = f"(unavailable: {exc})"
        summary = (
            f"Sub0Canvas ready.\nWorkspace: {root}\nCLI: {exe_str}\n"
            "Pass files (workspace-relative paths) to fold at line|names|context|declarations|full."
        )
        return {
            "content": [{"type": "text", "text": summary}],
            "structuredContent": {
                "mode": "welcome",
                "workspaceRoot": str(root),
                "cli": exe_str,
                "levels": list(LEVELS),
                "files": [],
                "rendered": summary,
                "bytes": len(summary.encode("utf-8")),
                "approxTokens": len(summary.encode("utf-8")) // 4,
                "budget": budget,
            },
        }

    if not isinstance(files, list) or not (1 <= len(files) <= MAX_FILES):
        raise FoldToolError(f"files must contain between 1 and {MAX_FILES} workspace-relative paths")
    if level not in LEVELS:
        raise FoldToolError(f"level must be one of: {', '.join(LEVELS)}")
    if not isinstance(budget, int) or isinstance(budget, bool) or not (0 <= budget <= MAX_BUDGET_BYTES):
        raise FoldToolError(f"budget must be an integer from 0 to {MAX_BUDGET_BYTES} bytes")
    if reveal is not None:
        reveal = validate_range(reveal)
    if not isinstance(open_targets, list) or not all(isinstance(t, str) and t for t in open_targets):
        raise FoldToolError("open must be an array of non-empty FILE#TARGET strings")

    resolved_files: list[str] = []
    seen: set[str] = set()
    total_bytes = 0
    for f in files:
        portable, size = resolve_file(root, f)
        total_bytes += size
        if total_bytes > MAX_SOURCE_BYTES:
            raise FoldToolError("Workspace inputs exceed 8 MiB; select fewer or smaller files")
        if portable in seen:
            raise FoldToolError(f"files must resolve to distinct workspace paths: {portable}")
        seen.add(portable)
        resolved_files.append(portable)

    exe = find_executable()
    cli_args = [
        "fold",
        "--root",
        str(root),
        "--workspace-budget",
        str(budget),
        "--format",
        "ranges",
        "--line-numbers",
        "all",
    ]
    if reveal is not None:
        cli_args.extend(["--reveal", reveal])
    for target in open_targets:
        cli_args.extend(["--open", target])
    for extra in resolved_files[1:]:
        cli_args.extend(["--file", extra])
    cli_args.extend(["--", resolved_files[0], level])

    rendered = run_cli(exe, root, cli_args)
    out_bytes = len(rendered.encode("utf-8"))
    return {
        "content": [{"type": "text", "text": rendered}],
        "structuredContent": {
            "mode": "fold",
            "workspaceRoot": str(root),
            "files": resolved_files,
            "level": level,
            "budget": budget,
            "reveal": reveal,
            "open": open_targets,
            "bytes": out_bytes,
            "approxTokens": out_bytes // 4,
            "sourceBytes": total_bytes,
            "rendered": rendered,
        },
    }


def handle_zoom(args: dict[str, Any]) -> dict[str, Any]:
    file_arg = args.get("file")
    if not isinstance(file_arg, str) or not file_arg:
        raise FoldToolError("file is required for sub0canvas_zoom")
    target = args.get("target")
    reveal = args.get("reveal")
    if not target and not reveal:
        raise FoldToolError("Provide either target (symbol/heading) or reveal (FIRST-LAST line range)")

    fold_args: dict[str, Any] = {
        "workspaceRoot": args.get("workspaceRoot"),
        "files": [file_arg],
        "level": args.get("level", DEFAULT_LEVEL),
        "budget": args.get("budget", DEFAULT_BUDGET),
    }
    if reveal:
        fold_args["reveal"] = reveal
    if target:
        root = resolve_root(args.get("workspaceRoot"))
        portable, _ = resolve_file(root, file_arg)
        open_spec = target if target.startswith(f"{portable}#") else f"{portable}#{target}"
        fold_args["open"] = [open_spec]
    return handle_fold(fold_args)


def handle_info(args: dict[str, Any]) -> dict[str, Any]:
    root = resolve_root(args.get("workspaceRoot"))
    exe = find_executable()
    help_text = run_cli(exe, root, ["fold", "--help"]).strip()
    info = {
        "server": SERVER_NAME,
        "version": SERVER_VERSION,
        "executable": str(exe),
        "workspaceRoot": str(root),
        "levels": list(LEVELS),
        "maxBudgetBytes": MAX_BUDGET_BYTES,
        "foldHelp": help_text,
    }
    return {
        "content": [{"type": "text", "text": json.dumps(info, indent=2)}],
        "structuredContent": info,
    }


TOOLS = [
    {
        "name": "sub0canvas_fold",
        "title": "Sub0Canvas Fold",
        "description": (
            "Render 1-16 workspace files through Sub0Canvas folding within a byte budget. "
            "Start with level='context' (signatures and Markdown headings) or 'names' to keep "
            "a 16k context lean, then zoom in via open=['FILE#Symbol'] or reveal='12-24'."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "workspaceRoot": {
                    "type": "string",
                    "description": "Absolute path to workspace root (defaults to current directory).",
                },
                "files": {
                    "type": "array",
                    "minItems": 1,
                    "maxItems": MAX_FILES,
                    "items": {"type": "string"},
                    "description": "Workspace-relative file paths in display order (up to 8 MiB total).",
                },
                "level": {
                    "type": "string",
                    "enum": list(LEVELS),
                    "default": DEFAULT_LEVEL,
                    "description": "Detail level: line, names, context, declarations, or full.",
                },
                "budget": {
                    "type": "integer",
                    "minimum": 0,
                    "maximum": MAX_BUDGET_BYTES,
                    "default": DEFAULT_BUDGET,
                    "description": "Rendered byte budget (default 16000 bytes, ~4k tokens).",
                },
                "reveal": {
                    "type": "string",
                    "pattern": RANGE_RE.pattern,
                    "description": "Positive 1-based line range in the first file, e.g. 12-40.",
                },
                "open": {
                    "type": "array",
                    "items": {"type": "string"},
                    "description": "Targets to expand, e.g. ['docs/tooling/cli-reference.md#Workflows and Inbox'].",
                },
            },
            "additionalProperties": False,
        },
        "_meta": {
            "ui": {"resourceUri": APP_URI},
            "com.google.antigravity/ui": {
                "entrypoints": [
                    {"type": "aux_pane", "title": "Sub0Canvas"},
                    {"type": "global", "title": "Sub0Canvas"},
                ]
            },
        },
    },
    {
        "name": "sub0canvas_zoom",
        "title": "Sub0Canvas Zoom",
        "description": (
            "Progressive zoom-in on a single symbol, Markdown heading, or line range in a workspace file "
            "while keeping surrounding sections folded."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "workspaceRoot": {"type": "string", "description": "Workspace root directory."},
                "file": {"type": "string", "description": "Workspace-relative path to the file."},
                "target": {"type": "string", "description": "Symbol or heading name to expand."},
                "reveal": {
                    "type": "string",
                    "pattern": RANGE_RE.pattern,
                    "description": "Line range to reveal, e.g. 25-60.",
                },
                "level": {"type": "string", "enum": list(LEVELS), "default": DEFAULT_LEVEL},
                "budget": {
                    "type": "integer",
                    "minimum": 0,
                    "maximum": MAX_BUDGET_BYTES,
                    "default": DEFAULT_BUDGET,
                },
            },
            "required": ["file"],
            "additionalProperties": False,
        },
        "_meta": {"ui": {"resourceUri": APP_URI}},
    },
    {
        "name": "sub0canvas_info",
        "title": "Sub0Canvas Info",
        "description": "Verify Sub0Canvas CLI readiness, binary path, and supported fold options.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "workspaceRoot": {"type": "string", "description": "Optional workspace root directory."},
            },
            "additionalProperties": False,
        },
    },
]


VIEWER_HTML = """<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width, initial-scale=1" />
<title>Sub0Canvas Fold Viewer</title>
<style>
  :root { color-scheme: light dark; }
  body {
    margin: 0; padding: 12px;
    background: var(--color-background-primary, #11161c);
    color: var(--color-text-primary, #e6edf3);
    font-family: var(--font-sans, system-ui, -apple-system, sans-serif);
    font-size: 13px;
  }
  .bar {
    display: flex; flex-wrap: wrap; gap: 6px; align-items: center;
    padding: 8px 10px; border-radius: 8px; margin-bottom: 10px;
    background: var(--color-background-secondary, #1b222c);
    border: 1px solid var(--color-border-primary, #30363d);
  }
  .bar input, .bar select, .bar button {
    font: inherit; padding: 4px 8px; border-radius: 6px;
    border: 1px solid var(--color-border-primary, #30363d);
    background: var(--color-background-primary, #0d1117);
    color: var(--color-text-primary, #e6edf3);
  }
  .bar button { cursor: pointer; font-weight: 600; }
  .meta {
    display: flex; flex-wrap: wrap; gap: 12px; margin-bottom: 8px;
    color: var(--color-text-secondary, #8b949e); font-size: 12px;
  }
  pre {
    margin: 0; padding: 12px; border-radius: 8px; overflow: auto;
    max-height: 75vh; white-space: pre; line-height: 1.45;
    font-family: ui-monospace, SFMono-Regular, Menlo, Consolas, monospace; font-size: 12px;
    background: var(--color-background-secondary, #161b22);
    border: 1px solid var(--color-border-primary, #30363d);
  }
  .err { color: var(--color-text-danger, #f85149); margin-top: 6px; }
</style>
</head>
<body>
  <div class="bar">
    <input id="file" placeholder="workspace-relative file (e.g. docs/tooling/cli-reference.md)" style="flex:1;min-width:220px" />
    <select id="level">
      <option value="line">line</option>
      <option value="names">names</option>
      <option value="context" selected>context</option>
      <option value="declarations">declarations</option>
      <option value="full">full</option>
    </select>
    <input id="reveal" placeholder="reveal 1-40" style="width:110px" />
    <button id="go">Fold</button>
  </div>
  <div class="meta" id="meta">Connecting to Antigravity host...</div>
  <pre id="out">Waiting for Sub0Canvas tool result...</pre>
  <div class="err" id="err"></div>
<script>
(() => {
  let reqId = 1;
  let lastRoot = "";
  const pending = new Map();
  const $ = (id) => document.getElementById(id);

  function applyTheme(ctx) {
    if (!ctx || !ctx.styles || !ctx.styles.variables) return;
    for (const [k, v] of Object.entries(ctx.styles.variables)) {
      document.documentElement.style.setProperty(k, v);
    }
  }

  function renderData(data) {
    if (!data) return;
    if (data.workspaceRoot) lastRoot = data.workspaceRoot;
    if (data.files && data.files.length) $("file").value = data.files[0];
    if (data.level) $("level").value = data.level;
    $("meta").textContent = [
      data.workspaceRoot ? "root: " + data.workspaceRoot : "",
      data.level ? "level: " + data.level : "",
      typeof data.bytes === "number" ? data.bytes + " B (~" + data.approxTokens + " tok)" : "",
      typeof data.budget === "number" ? "budget: " + data.budget + " B" : ""
    ].filter(Boolean).join("  |  ");
    $("out").textContent = data.rendered || "";
    $("err").textContent = "";
  }

  function sendRpc(method, params) {
    const id = reqId++;
    return new Promise((resolve, reject) => {
      pending.set(id, { resolve, reject });
      window.parent.postMessage({ jsonrpc: "2.0", id, method, params }, "*");
    });
  }

  window.addEventListener("message", (ev) => {
    const msg = ev.data;
    if (!msg || msg.jsonrpc !== "2.0") return;
    if (msg.id && pending.has(msg.id)) {
      const { resolve, reject } = pending.get(msg.id);
      pending.delete(msg.id);
      if (msg.error) reject(new Error(msg.error.message || "RPC error"));
      else resolve(msg.result);
      return;
    }
    if (msg.method === "ui/notifications/tool-result" && msg.params) {
      const sc = msg.params.structuredContent;
      if (sc) renderData(sc);
      else if (msg.params.content && msg.params.content[0]) {
        $("out").textContent = msg.params.content[0].text || "";
      }
    } else if (msg.method === "ui/notifications/host-context-changed") {
      applyTheme(msg.params);
    }
  });

  $("go").addEventListener("click", async () => {
    const file = $("file").value.trim();
    if (!file) return;
    const args = { files: [file], level: $("level").value };
    if (lastRoot) args.workspaceRoot = lastRoot;
    const rev = $("reveal").value.trim();
    if (rev) args.reveal = rev;
    try {
      const res = await sendRpc("tools/call", { name: "sub0canvas_fold", arguments: args });
      if (res && res.structuredContent) renderData(res.structuredContent);
      else if (res && res.content && res.content[0]) $("out").textContent = res.content[0].text || "";
    } catch (e) {
      $("err").textContent = String(e.message || e);
    }
  });

  sendRpc("ui/initialize", {
    appInfo: { name: "Sub0Canvas", version: "0.5.0" },
    appCapabilities: {},
    protocolVersion: "2026-01-26"
  }).then((res) => {
    applyTheme(res && res.hostContext);
    window.parent.postMessage({ jsonrpc: "2.0", method: "ui/notifications/initialized" }, "*");
    $("meta").textContent = "Sub0Canvas connected.";
  }).catch((e) => {
    $("meta").textContent = "Standalone preview (" + (e.message || e) + ")";
  });
})();
</script>
</body>
</html>
"""


def dispatch(msg: dict[str, Any]) -> dict[str, Any] | None:
    method = msg.get("method")
    req_id = msg.get("id")
    params = msg.get("params") or {}

    if method == "notifications/initialized":
        return None

    def ok(result: Any) -> dict[str, Any]:
        return {"jsonrpc": "2.0", "id": req_id, "result": result}

    def err(code: int, message: str) -> dict[str, Any]:
        return {"jsonrpc": "2.0", "id": req_id, "error": {"code": code, "message": message}}

    if method == "initialize":
        client_ver = params.get("protocolVersion") or PROTOCOL_VERSION
        return ok(
            {
                "protocolVersion": client_ver,
                "capabilities": {"tools": {}, "resources": {}},
                "serverInfo": {"name": SERVER_NAME, "version": SERVER_VERSION},
            }
        )
    if method == "ping":
        return ok({})
    if method == "tools/list":
        return ok({"tools": TOOLS})
    if method == "resources/list":
        return ok(
            {
                "resources": [
                    {
                        "uri": APP_URI,
                        "name": "Sub0Canvas Fold Viewer",
                        "description": "Interactive folded document & progressive zoom viewer.",
                        "mimeType": APP_MIME,
                        "_meta": {"ui": {"prefersBorder": False}},
                    }
                ]
            }
        )
    if method == "resources/read":
        uri = params.get("uri")
        if uri != APP_URI:
            return err(-32602, f"Unknown resource URI: {uri}")
        return ok(
            {
                "contents": [
                    {
                        "uri": APP_URI,
                        "mimeType": APP_MIME,
                        "text": VIEWER_HTML,
                        "_meta": {"ui": {"prefersBorder": False}},
                    }
                ]
            }
        )
    if method == "tools/call":
        name = params.get("name")
        arguments = params.get("arguments") or {}
        try:
            if name == "sub0canvas_fold":
                return ok(handle_fold(arguments))
            if name == "sub0canvas_zoom":
                return ok(handle_zoom(arguments))
            if name == "sub0canvas_info":
                return ok(handle_info(arguments))
            return err(-32601, f"Unknown tool: {name}")
        except FoldToolError as exc:
            return ok({"isError": True, "content": [{"type": "text", "text": str(exc)}]})
        except Exception as exc:  # pragma: no cover
            return ok({"isError": True, "content": [{"type": "text", "text": f"Internal error: {exc}"}]})

    if req_id is None:
        return None
    return err(-32601, f"Method not found: {method}")


def read_message(stdin: Any) -> tuple[dict[str, Any] | None, str]:
    """Read either a Content-Length framed or newline-delimited JSON-RPC message."""
    first = stdin.readline()
    if not first:
        return None, "jsonl"
    if first.startswith(b"Content-Length:"):
        length = int(first.split(b":", 1)[1].strip())
        while True:
            line = stdin.readline()
            if not line or line in (b"\r\n", b"\n"):
                break
        body = stdin.read(length)
        return json.loads(body.decode("utf-8")), "lsp"
    line = first.strip()
    if not line:
        return None, "jsonl"
    return json.loads(line.decode("utf-8")), "jsonl"


def write_message(stdout: Any, payload: dict[str, Any], framing: str) -> None:
    encoded = json.dumps(payload, separators=(",", ":")).encode("utf-8")
    if framing == "lsp":
        header = f"Content-Length: {len(encoded)}\r\n\r\n".encode("ascii")
        stdout.write(header + encoded)
    else:
        stdout.write(encoded + b"\n")
    stdout.flush()


def main() -> int:
    stdin = sys.stdin.buffer
    stdout = sys.stdout.buffer
    while True:
        try:
            msg, framing = read_message(stdin)
        except Exception as exc:
            write_message(
                stdout,
                {"jsonrpc": "2.0", "id": None, "error": {"code": -32700, "message": f"Parse error: {exc}"}},
                "jsonl",
            )
            continue
        if msg is None:
            break
        reply = dispatch(msg)
        if reply is not None:
            write_message(stdout, reply, framing)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
