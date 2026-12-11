#!/usr/bin/env python3
"""Sub0Canvas stdio MCP Server + MCP App viewer for Antigravity IDE.

Zero external dependencies (Python 3 stdlib only). Mirrors the workspace path
safety and fold-budget contract of tools/vscode-fold.mjs while exposing:
  - canvas_fold         (files or directory; ui://sub0canvas/viewer.html aux_pane + global)
  - canvas_zoom         (progressive symbol/heading/range zoom-in with typo hint)
  - canvas_edit_section (lock-safe, rebased, syntax-checked symbol/section edit)
  - canvas_info         (CLI readiness & capabilities)
"""

from __future__ import annotations

import ast
import contextlib
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import textwrap
import time
from pathlib import Path
from typing import Any

if os.name == "nt":
    import msvcrt
else:
    import fcntl

PROTOCOL_VERSION = "2024-11-05"
SERVER_NAME = "sub0canvas"
SERVER_VERSION = "0.5.3"
APP_URI = "ui://sub0canvas/viewer.html"
APP_MIME = "text/html;profile=mcp-app"
SERVER_INSTRUCTIONS = (
    "Sub0Canvas folds files to fit a 16k budget. ALWAYS pass workspaceRoot explicitly.\n"
    "1) Batch read: canvas_fold({\"workspaceRoot\":\"/abs/dir\",\"files\":[\"spec.md\",\"code.py\"],"
    "\"open\":[\"spec.md#Heading\",\"code.py#fn\"],\"level\":\"context\",\"actor\":\"w1\"})\n"
    "2) Single zoom (never level='full'): canvas_zoom({\"workspaceRoot\":\"/abs/dir\","
    "\"file\":\"code.py\",\"target\":\"fn\",\"actor\":\"w1\"})\n"
    "3) Edit section atomically: canvas_edit_section({\"workspaceRoot\":\"/abs/dir\","
    "\"file\":\"code.py\",\"target\":\"fn\",\"actor\":\"w1\",\"content\":\"def fn(...): ...\"})"
)

MAX_FILE_PATH_LEN = 1024
MAX_FILES = 16
MAX_SOURCE_BYTES = 8 * 1024 * 1024
DEFAULT_LEVEL = "context"
DEFAULT_BUDGET = 16_000
MAX_BUDGET_BYTES = 64 * 1024
MAX_OUTPUT_BYTES = 128 * 1024
TIMEOUT_SEC = 30
CLAIM_TTL_SEC = 60
LEVELS = ("line", "names", "context", "declarations", "full")
ZOOM_LEVELS = ("line", "names", "context", "declarations")
LEVEL_DESCRIPTION = (
    "Detail level: line (1 line/file), names (top-level), "
    "context (signatures & headings, recommended), declarations, full."
)
ZOOM_LEVEL_DESCRIPTION = (
    "Detail level for SURROUNDING folded context (keep 'context' default; "
    "target/reveal already expands the selected block in full)."
)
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


def resolve_root_info(workspace_root: str | None) -> tuple[Path, bool]:
    explicit = (workspace_root or "").strip()
    defaulted = not bool(explicit)
    raw = (explicit or os.environ.get("SUB0CANVAS_WORKSPACE") or os.getcwd()).strip()
    if not raw:
        raise FoldToolError("workspaceRoot cannot be empty")
    try:
        root = Path(raw).expanduser().resolve(strict=True)
    except OSError as exc:
        raise FoldToolError(f"Cannot resolve workspaceRoot ({exc.strerror or exc}): {raw}") from exc
    if not root.is_dir():
        raise FoldToolError(f"workspaceRoot is not a directory: {raw}")
    return root, defaulted


def resolve_root(workspace_root: str | None) -> Path:
    root, _ = resolve_root_info(workspace_root)
    return root


def is_within(root: Path, candidate: Path, allow_root: bool = False) -> bool:
    try:
        rel = candidate.relative_to(root)
    except ValueError:
        return False
    if str(rel) in ("", "."):
        return allow_root
    return True


def _sample_root_entries(root: Path, limit: int = 10) -> str:
    try:
        entries = sorted(
            (p.name + ("/" if p.is_dir() else ""))
            for p in root.iterdir()
            if not p.name.startswith(".sub0canvas-lock") and p.name != "__pycache__"
        )
    except OSError:
        return ""
    if not entries:
        return "(empty directory)"
    shown = ", ".join(entries[:limit])
    if len(entries) > limit:
        shown += f", ... (+{len(entries) - limit} more)"
    return shown


def _root_hint(root: Path, defaulted: bool) -> str:
    src = "defaulted from CWD — pass workspaceRoot='/abs/path' explicitly" if defaulted else "explicit workspaceRoot"
    entries = _sample_root_entries(root)
    extra = f"; top-level entries: [{entries}]" if entries else ""
    return f"workspaceRoot={root} ({src}){extra}"


def _resolve_workspace_path(root: Path, defaulted: bool, rel_path: str, kind: str, allow_root: bool) -> Path:
    if (
        not isinstance(rel_path, str)
        or not rel_path
        or len(rel_path) > MAX_FILE_PATH_LEN
        or "\0" in rel_path
        or ".." in re.split(r"[\\/]", rel_path)
    ):
        raise FoldToolError(f"{kind} must be a non-empty path inside workspaceRoot ({root}): {rel_path!r}")

    is_abs = os.path.isabs(rel_path) or bool(WIN_ROOT_RE.match(rel_path))
    raw_target = Path(rel_path) if is_abs else (root / rel_path)
    try:
        candidate = raw_target.resolve(strict=True)
    except OSError as exc:
        raise FoldToolError(
            f"Cannot resolve {kind} {rel_path!r} ({exc.strerror or exc}) under {_root_hint(root, defaulted)}"
        ) from exc
    if not is_within(root, candidate, allow_root=allow_root):
        raise FoldToolError(f"{kind} must resolve inside workspaceRoot ({root}): {rel_path!r}")
    return candidate


def resolve_file(root: Path, rel_path: str, defaulted: bool = False) -> tuple[str, int]:
    candidate = _resolve_workspace_path(root, defaulted, rel_path, "file", allow_root=False)
    if not candidate.is_file():
        raise FoldToolError(f"file must be a regular file under workspaceRoot ({root}): {rel_path!r}")
    return candidate.relative_to(root).as_posix(), candidate.stat().st_size


def resolve_dir(root: Path, rel_path: str, defaulted: bool = False) -> str:
    candidate = _resolve_workspace_path(root, defaulted, rel_path, "dir", allow_root=True)
    if not candidate.is_dir():
        raise FoldToolError(f"dir must be an existing directory under workspaceRoot ({root}): {rel_path!r}")
    rel = candidate.relative_to(root).as_posix()
    return "." if rel == "" else rel


def validate_range(reveal: Any) -> str:
    if isinstance(reveal, list) and len(reveal) == 2 and all(isinstance(x, int) and not isinstance(x, bool) for x in reveal):
        a, b = reveal
        if a < 1 or a > b:
            raise FoldToolError("reveal must be an ordered positive line range such as '12-24'")
        return f"{a}-{b}"
    if not isinstance(reveal, str) or not RANGE_RE.match(reveal):
        raise FoldToolError("reveal must be an ordered positive line range such as '12-24'")
    a, b = (int(x) for x in reveal.split("-", 1))
    if a < 1 or a > b:
        raise FoldToolError("reveal must be an ordered positive line range such as '12-24'")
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


@contextlib.contextmanager
def _exclusive_file_lock(fh: Any) -> Any:
    """Acquire an advisory exclusive lock on an open lock file across POSIX and Windows."""
    if os.name != "nt":
        fcntl.flock(fh.fileno(), fcntl.LOCK_EX)
        try:
            yield
        finally:
            fcntl.flock(fh.fileno(), fcntl.LOCK_UN)
        return

    fh.seek(0, os.SEEK_END)
    if fh.tell() == 0:
        fh.write("\n")
        fh.flush()
    deadline = time.monotonic() + 15.0
    locked = False
    while True:
        fh.seek(0)
        try:
            msvcrt.locking(fh.fileno(), msvcrt.LK_LOCK, 1)  # type: ignore[attr-defined]
            locked = True
            break
        except OSError:
            if time.monotonic() >= deadline:
                raise
            time.sleep(0.05)
    try:
        yield
    finally:
        if locked:
            fh.seek(0)
            msvcrt.locking(fh.fileno(), msvcrt.LK_UNLCK, 1)  # type: ignore[attr-defined]


def _claim_op(root: Path, fn: Any) -> Any:
    lock_dir = root / ".sub0canvas-lock"
    lock_dir.mkdir(parents=True, exist_ok=True)
    claims_path = lock_dir / "claims.json"
    lock_path = lock_dir / "claims.lock"
    now = time.time()
    with open(lock_path, "a+", encoding="utf-8") as lfh:
        with _exclusive_file_lock(lfh):
            raw: list[dict[str, Any]] = []
            if claims_path.is_file():
                try:
                    loaded = json.loads(claims_path.read_text(encoding="utf-8"))
                    if isinstance(loaded, list):
                        raw = loaded
                except (OSError, json.JSONDecodeError):
                    raw = []
            active = [c for c in raw if isinstance(c, dict) and float(c.get("expiresAt", 0)) > now]
            result, updated = fn(active, now)
            if updated is not None:
                claims_path.write_text(json.dumps(updated, indent=2), encoding="utf-8")
            return result


def _claims_for(root: Path, files: list[str] | None = None) -> list[dict[str, Any]]:
    def _read(active: list[dict[str, Any]], _now: float) -> tuple[list[dict[str, Any]], list[dict[str, Any]] | None]:
        out = [c for c in active if files is None or c.get("file") in files]
        return out, active
    return _claim_op(root, _read)


def _acquire_claim(root: Path, portable: str, target: str, actor: str) -> tuple[str | None, int]:
    def _acq(active: list[dict[str, Any]], now: float) -> tuple[tuple[str | None, int], list[dict[str, Any]] | None]:
        for c in active:
            if c.get("file") == portable and c.get("target") == target and c.get("actor") != actor:
                ttl = max(1, int(float(c["expiresAt"]) - now))
                return (str(c["actor"]), ttl), active
        kept = [c for c in active if not (c.get("file") == portable and c.get("target") == target)]
        kept.append({"file": portable, "target": target, "actor": actor, "expiresAt": now + CLAIM_TTL_SEC})
        return (None, 0), kept
    return _claim_op(root, _acq)


def _assert_no_foreign_claim(root: Path, portable: str, target: str, actor: str) -> None:
    def _chk(active: list[dict[str, Any]], now: float) -> tuple[tuple[str | None, int], None]:
        for c in active:
            if c.get("file") == portable and c.get("target") == target and c.get("actor") != actor:
                ttl = max(1, int(float(c["expiresAt"]) - now))
                return (str(c["actor"]), ttl), None
        return (None, 0), None
    holder, ttl = _claim_op(root, _chk)
    if holder is not None:
        raise FoldToolError(
            f"Section {portable}#{target} is currently claimed by actor '{holder}' "
            f"(expires in {ttl}s); wait or coordinate before editing."
        )


def _release_claim(root: Path, portable: str, target: str, actor: str) -> None:
    def _rel(active: list[dict[str, Any]], _now: float) -> tuple[None, list[dict[str, Any]]]:
        kept = [
            c for c in active
            if not (c.get("file") == portable and c.get("target") == target and c.get("actor") == actor)
        ]
        return None, kept
    _claim_op(root, _rel)


def handle_fold(args: dict[str, Any]) -> dict[str, Any]:
    root, root_defaulted = resolve_root_info(args.get("workspaceRoot"))
    files = args.get("files")
    dir_arg = args.get("dir")
    level = args.get("level", DEFAULT_LEVEL)
    budget = args.get("budget", DEFAULT_BUDGET)
    reveal = args.get("reveal")
    open_targets = args.get("open") or []
    actor = str(args.get("actor") or "").strip()

    if files and dir_arg:
        raise FoldToolError("Provide either files or dir, not both")

    # Entrypoint launches call tools with {} (or workspaceRoot only) — return a helpful default view.
    # Reject non-empty calls with unknown/TitleCase keys (F12) instead of silently swallowing them.
    if not files and not dir_arg:
        extra_keys = sorted(k for k in args.keys() if k not in ("workspaceRoot", "level", "budget"))
        if extra_keys:
            raise FoldToolError(
                f"canvas_fold received unexpected parameter(s) {extra_keys} without lowercase 'files' or 'dir'. "
                f'Example: {{"workspaceRoot":"{root}","files":["spec.md","code.py"],'
                f'"open":["spec.md#Heading","code.py#fn"],"level":"context"}}'
            )
        try:
            exe_str = str(find_executable())
        except FoldToolError as exc:
            exe_str = f"(unavailable: {exc})"
        summary = (
            f"Sub0Canvas ready.\nWorkspace: {root}\nCLI: {exe_str}\n"
            "Pass files (workspace-relative paths) or dir to fold at line|names|context|declarations|full."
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

    if level not in LEVELS:
        raise FoldToolError(f"level must be one of: {', '.join(LEVELS)}")
    if not isinstance(budget, int) or isinstance(budget, bool) or not (0 <= budget <= MAX_BUDGET_BYTES):
        raise FoldToolError(f"budget must be an integer from 0 to {MAX_BUDGET_BYTES} bytes")
    if reveal is not None:
        reveal = validate_range(reveal)
    if not isinstance(open_targets, list) or not all(isinstance(t, str) and t for t in open_targets):
        raise FoldToolError("open must be an array of non-empty FILE#TARGET strings")

    exe = find_executable()

    if dir_arg:
        portable_dir = resolve_dir(root, dir_arg, root_defaulted)
        cli_args = [
            "fold",
            "--root",
            str(root),
            "--format",
            "ranges",
            "--line-numbers",
            "all",
            "--budget",
            str(budget),
        ]
        if reveal is not None:
            cli_args.extend(["--reveal", reveal])
        for target in open_targets:
            cli_args.extend(["--open", target])
        cli_args.extend(["--", portable_dir, level])
        rendered = run_cli(exe, root, cli_args)
        out_bytes = len(rendered.encode("utf-8"))
        approx_tok = out_bytes // 4
        claims = _claims_for(root)
        claims_line = (
            "# active-claims: " + ", ".join(f"{c['file']}#{c['target']} ({c['actor']})" for c in claims) + "\n"
            if claims
            else ""
        )
        header = f"# sub0canvas: dir={portable_dir} | level={level} | {out_bytes} B (~{approx_tok} tok)\n" + claims_line
        return {
            "content": [{"type": "text", "text": header + rendered}],
            "structuredContent": {
                "mode": "dir",
                "workspaceRoot": str(root),
                "dir": portable_dir,
                "files": [],
                "level": level,
                "budget": budget,
                "reveal": reveal,
                "open": open_targets,
                "activeClaims": claims,
                "bytes": out_bytes,
                "approxTokens": approx_tok,
                "rendered": rendered,
            },
        }

    if not isinstance(files, list) or not (1 <= len(files) <= MAX_FILES):
        raise FoldToolError(f"files must contain between 1 and {MAX_FILES} workspace-relative paths")

    resolved_files: list[str] = []
    seen: set[str] = set()
    total_bytes = 0
    for f in files:
        portable, size = resolve_file(root, f, root_defaulted)
        total_bytes += size
        if total_bytes > MAX_SOURCE_BYTES:
            raise FoldToolError("Workspace inputs exceed 8 MiB; select fewer or smaller files")
        if portable in seen:
            raise FoldToolError(f"files must resolve to distinct workspace paths: {portable}")
        seen.add(portable)
        resolved_files.append(portable)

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
    approx_tok = out_bytes // 4
    targets_label = ", ".join(resolved_files)
    if actor and open_targets and "(nothing is named " not in rendered:
        for spec in open_targets:
            if "#" in spec:
                spec_file, spec_target = spec.split("#", 1)
                if spec_file.strip() and spec_target.strip():
                    try:
                        p_file, _ = resolve_file(root, spec_file.strip(), root_defaulted)
                        _acquire_claim(root, p_file, spec_target.strip(), actor)
                    except FoldToolError:
                        pass
    claims = _claims_for(root, resolved_files)
    claims_line = (
        "# active-claims: " + ", ".join(f"{c['file']}#{c['target']} ({c['actor']})" for c in claims) + "\n"
        if claims
        else ""
    )
    header = f"# sub0canvas: {targets_label} | level={level} | {out_bytes} B (~{approx_tok} tok)\n" + claims_line
    return {
        "content": [{"type": "text", "text": header + rendered}],
        "structuredContent": {
            "mode": "fold",
            "workspaceRoot": str(root),
            "files": resolved_files,
            "level": level,
            "budget": budget,
            "reveal": reveal,
            "open": open_targets,
            "activeClaims": claims,
            "bytes": out_bytes,
            "approxTokens": approx_tok,
            "sourceBytes": total_bytes,
            "rendered": rendered,
        },
    }


def handle_zoom(args: dict[str, Any]) -> dict[str, Any]:
    root, root_defaulted = resolve_root_info(args.get("workspaceRoot"))
    file_arg = args.get("file")
    target = args.get("target")
    if (not isinstance(file_arg, str) or not file_arg.strip()) and isinstance(target, str) and "#" in target:
        split_file, split_target = target.split("#", 1)
        file_arg = split_file.strip()
        target = split_target.strip()
    if not isinstance(file_arg, str) or not file_arg.strip():
        if isinstance(target, str) and target.strip():
            cand_text = target.strip()
            try:
                cand_portable, _ = resolve_file(root, cand_text, root_defaulted)
            except FoldToolError:
                cand_portable = ""
            if cand_portable:
                raise FoldToolError(
                    f"{cand_text!r} is a file under {root}, not a symbol. "
                    f'Pass {{"workspaceRoot":"{root}","file":"{cand_portable}","target":"<symbol>"}} '
                    f'or reveal="1-40" (or call canvas_fold).'
                )
        raise FoldToolError(
            "file is required for canvas_zoom under "
            f'{_root_hint(root, root_defaulted)}. Example: '
            f'{{"workspaceRoot":"{root}","file":"spec.md","target":"my_fn","level":"context"}}'
        )
    reveal = args.get("reveal")
    level = args.get("level", DEFAULT_LEVEL)
    budget = args.get("budget", DEFAULT_BUDGET)
    if level == "full":
        raise FoldToolError(
            "canvas_zoom keeps surrounding context folded and does not accept level='full'; "
            "use level='context' with target/reveal (or call canvas_fold with level='full')."
        )
    if not target and not reveal:
        hint = ""
        try:
            outline = handle_fold(
                {
                    "workspaceRoot": str(root),
                    "files": [file_arg],
                    "level": "declarations",
                    "budget": budget,
                }
            )["structuredContent"]["rendered"]
            hint = f"\nAvailable sections/symbols in {file_arg}:\n{outline.strip()}"
        except FoldToolError:
            pass
        raise FoldToolError(
            "Provide either target (symbol/heading) or reveal (FIRST-LAST line range)." + hint
        )

    portable, _ = resolve_file(root, file_arg, root_defaulted)
    fold_args: dict[str, Any] = {
        "workspaceRoot": str(root),
        "files": [portable],
        "level": level,
        "budget": budget,
    }
    if reveal:
        fold_args["reveal"] = reveal
    if target:
        open_spec = target if target.startswith(f"{portable}#") else f"{portable}#{target}"
        fold_args["open"] = [open_spec]

    result = handle_fold(fold_args)

    # Detect unmatched target misses so small models self-correct in one turn.
    if target and level != "full":
        rendered = result["structuredContent"]["rendered"]
        unmatched = "(nothing is named " in rendered
        if not unmatched:
            baseline = handle_fold(
                {
                    "workspaceRoot": str(root),
                    "files": [portable],
                    "level": level,
                    "budget": budget,
                }
            )
            unmatched = rendered == baseline["structuredContent"]["rendered"]
        if unmatched:
            warn = (
                f"# warning: target {target!r} did not match any symbol or heading; "
                "check exact names below:\n"
            )
            result["content"][0]["text"] = warn + result["content"][0]["text"]
            result["structuredContent"]["targetMatched"] = False
        else:
            result["structuredContent"]["targetMatched"] = True
            actor = str(args.get("actor") or "").strip()
            if actor:
                holder, ttl = _acquire_claim(root, portable, str(target), actor)
                if holder is not None:
                    notice = f"# notice: {portable}#{target} currently claimed by '{holder}' (expires in {ttl}s)\n"
                    result["content"][0]["text"] = notice + result["content"][0]["text"]
                    result["structuredContent"]["claimedBy"] = holder
                else:
                    result["structuredContent"]["claimedBy"] = actor
    return result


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
        "zoomLevels": list(ZOOM_LEVELS),
        "maxBudgetBytes": MAX_BUDGET_BYTES,
        "mcpExamples": {
            "foldFiles": {"files": ["api-spec.md", "calc.py"], "level": "context", "workspaceRoot": str(root)},
            "foldDir": {"dir": ".", "level": "context", "workspaceRoot": str(root)},
            "zoomSymbol": {"file": "calc.py", "target": "evaluate", "level": "context", "workspaceRoot": str(root)},
            "editSection": {
                "file": "calc.py",
                "target": "evaluate",
                "content": "def evaluate(expr: str) -> float:\n    return 0.0\n",
                "actor": "agent-1",
                "workspaceRoot": str(root),
            },
        },
        "foldHelp": help_text,
    }
    return {
        "content": [{"type": "text", "text": json.dumps(info, indent=2)}],
        "structuredContent": info,
    }


def _find_python_symbol_span(text: str, target: str) -> tuple[int, int, list[str]]:
    tree = ast.parse(text)
    available: list[str] = []
    matches: dict[str, tuple[int, int]] = {}
    for node in tree.body:
        if isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef)):
            start = node.decorator_list[0].lineno if node.decorator_list else node.lineno
            end = node.end_lineno or node.lineno
            available.append(node.name)
            matches[node.name] = (start, end)
            if isinstance(node, ast.ClassDef):
                for sub in node.body:
                    if isinstance(sub, (ast.FunctionDef, ast.AsyncFunctionDef)):
                        s2 = sub.decorator_list[0].lineno if sub.decorator_list else sub.lineno
                        e2 = sub.end_lineno or sub.lineno
                        qname = f"{node.name}.{sub.name}"
                        available.append(qname)
                        matches[qname] = (s2, e2)
    if target in matches:
        s, e = matches[target]
        return s, e, available
    if "." not in target:
        suffix_matches = [(k, v) for k, v in matches.items() if k.endswith(f".{target}")]
        if len(suffix_matches) == 1:
            _, (s, e) = suffix_matches[0]
            return s, e, available
    raise FoldToolError(
        f"Symbol {target!r} not found. Available Python symbols: {', '.join(available) or '(none)'}"
    )


def _find_cli_section_span(exe: Path, root: Path, portable: str, target: str) -> tuple[int, int]:
    rendered = run_cli(
        exe,
        root,
        [
            "fold",
            "--root",
            str(root),
            "--format",
            "ranges",
            "--line-numbers",
            "all",
            "--open",
            f"{portable}#{target}",
            "--",
            portable,
            "names",
        ],
    )
    if "(nothing is named " in rendered:
        raise FoldToolError(f"Target {target!r} not found in {portable}:\n{rendered.strip()}")
    expanded_nums: list[int] = []
    for line in rendered.splitlines():
        m = re.match(r"^\s*(\d+)\|\s?(.*)$", line)
        if m:
            expanded_nums.append(int(m.group(1)))
    if not expanded_nums:
        raise FoldToolError(f"Could not determine line span for {portable}#{target}")
    return min(expanded_nums), max(expanded_nums)


def handle_edit_section(args: dict[str, Any]) -> dict[str, Any]:
    root, root_defaulted = resolve_root_info(args.get("workspaceRoot"))
    file_arg = args.get("file")
    target = args.get("target")
    content = args.get("content")
    lines_arg = args.get("lines")
    actor = str(args.get("actor") or "agent")

    if (not isinstance(file_arg, str) or not file_arg.strip()) and isinstance(target, str) and "#" in target:
        split_file, split_target = target.split("#", 1)
        file_arg = split_file.strip()
        target = split_target.strip()
    if not isinstance(file_arg, str) or not file_arg.strip():
        raise FoldToolError(
            f"file is required for canvas_edit_section under {_root_hint(root, root_defaulted)}. Example: "
            f'{{"workspaceRoot":"{root}","file":"code.py","target":"my_fn","actor":"w1","content":"def my_fn(): ..."}}'
        )
    if not isinstance(target, str) or not target.strip():
        raise FoldToolError(
            "target (symbol, function, class, or heading) is required for canvas_edit_section. Example: "
            f'{{"workspaceRoot":"{root}","file":"{file_arg}","target":"my_fn","actor":"w1","content":"def my_fn(): ..."}}'
        )
    if content is not None and lines_arg is not None:
        raise FoldToolError("Provide either content (string) or lines (array of lines), not both")
    if lines_arg is not None:
        if not isinstance(lines_arg, list) or not lines_arg or not all(isinstance(ln, str) for ln in lines_arg):
            raise FoldToolError("lines must be a non-empty array of strings")
        content = "\n".join(lines_arg)
    if not isinstance(content, str) or not content.strip():
        raise FoldToolError("content (or lines) must be non-empty replacement code (full symbol/section body including signature)")
    target = target.strip()
    keep_claim = bool(args.get("keepClaim", False))

    portable, _ = resolve_file(root, file_arg, root_defaulted)
    _assert_no_foreign_claim(root, portable, target, actor)
    target_path = root / portable
    lock_dir = root / ".sub0canvas-lock"
    lock_dir.mkdir(parents=True, exist_ok=True)
    escaped = portable.replace("%", "%25").replace("/", "%2F")
    lock_path = lock_dir / f"{escaped}.lock"

    exe = find_executable()
    with open(lock_path, "a+", encoding="utf-8") as lock_fh:
        with _exclusive_file_lock(lock_fh):
            current_text = target_path.read_text(encoding="utf-8")
            if target_path.suffix == ".py":
                start, end, _ = _find_python_symbol_span(current_text, target)
            else:
                start, end = _find_cli_section_span(exe, root, portable, target)

            lines = current_text.splitlines()
            replacement = content.rstrip("\n").splitlines()
            orig_first = lines[start - 1]
            base_indent = orig_first[: len(orig_first) - len(orig_first.lstrip(" \t"))]
            first_rep = next((ln for ln in replacement if ln.strip()), "")
            if base_indent and first_rep and not first_rep[:1].isspace():
                dedented = textwrap.dedent("\n".join(replacement)).splitlines()
                replacement = [(base_indent + ln if ln else "") for ln in dedented]
            new_lines = lines[: start - 1] + replacement + lines[end:]
            new_text = "\n".join(new_lines) + ("\n" if new_lines else "")

            if target_path.suffix == ".py":
                try:
                    ast.parse(new_text)
                except SyntaxError as exc:
                    raise FoldToolError(
                        f"SyntaxError in replacement for {portable}#{target} (line {exc.lineno}): {exc.msg}; file unchanged"
                    ) from exc

            fd, tmp_name = tempfile.mkstemp(prefix=".s0c-edit-", dir=str(target_path.parent))
            try:
                with os.fdopen(fd, "w", encoding="utf-8") as tmp_fh:
                    tmp_fh.write(new_text)
                os.replace(tmp_name, target_path)
            except Exception:
                try:
                    os.unlink(tmp_name)
                except OSError:
                    pass
                raise
            digest = hashlib.sha256(new_text.encode("utf-8")).hexdigest()[:12]

    if not keep_claim:
        _release_claim(root, portable, target, actor)

    folded = handle_fold({"workspaceRoot": str(root), "files": [portable], "level": "context"})
    summary = (
        f"# edited {portable}#{target} (lines {start}-{end} -> {len(replacement)} lines, sha256={digest}, actor={actor})\n"
        + folded["content"][0]["text"]
    )
    return {
        "content": [{"type": "text", "text": summary}],
        "structuredContent": {
            "mode": "edit",
            "workspaceRoot": str(root),
            "file": portable,
            "target": target,
            "actor": actor,
            "replacedLines": f"{start}-{end}",
            "newLineCount": len(replacement),
            "sha256": digest,
            "rendered": folded["structuredContent"]["rendered"],
        },
    }


READ_ONLY_ANNOTATIONS = {
    "readOnlyHint": True,
    "destructiveHint": False,
    "idempotentHint": True,
    "openWorldHint": False,
}
EDIT_ANNOTATIONS = {
    "readOnlyHint": False,
    "destructiveHint": False,
    "idempotentHint": False,
    "openWorldHint": False,
}

TOOLS = [
    {
        "name": "canvas_fold",
        "title": "Sub0Canvas Fold",
        "description": (
            "Render 1-16 workspace files or a directory folded within a budget. Batch-open multiple sections in one turn: "
            '{"workspaceRoot":"/abs/dir","files":["spec.md","code.py"],"open":["spec.md#Heading","code.py#fn"],"level":"context","actor":"w1"}'
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "workspaceRoot": {
                    "type": "string",
                    "description": "Absolute path to workspace root (ALWAYS pass explicitly in sandboxes/subfolders).",
                },
                "files": {
                    "type": "array",
                    "minItems": 1,
                    "maxItems": MAX_FILES,
                    "items": {"type": "string"},
                    "description": "File paths relative to workspaceRoot (or inside it; mutually exclusive with dir).",
                },
                "dir": {
                    "type": "string",
                    "description": "Directory relative to workspaceRoot (mutually exclusive with files).",
                },
                "level": {
                    "type": "string",
                    "enum": list(LEVELS),
                    "default": DEFAULT_LEVEL,
                    "description": LEVEL_DESCRIPTION,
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
                    "description": "Positive 1-based line range in the first file, e.g. '12-40'.",
                },
                "open": {
                    "type": "array",
                    "items": {"type": "string"},
                    "description": "Sections to expand in full while keeping other blocks folded, e.g. ['spec.md#my_fn','code.py#my_fn'].",
                },
                "actor": {
                    "type": "string",
                    "description": "Optional agent identifier; when paired with 'open', claims opened sections for concurrency visibility.",
                },
            },
            "additionalProperties": False,
        },
        "annotations": READ_ONLY_ANNOTATIONS,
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
        "name": "canvas_zoom",
        "title": "Sub0Canvas Zoom",
        "description": (
            "Progressive zoom-in on a single symbol, heading, or line range while keeping other sections folded. "
            'Example: {"workspaceRoot":"/abs/dir","file":"code.py","target":"compute_stats","level":"context","actor":"w1"}'
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "workspaceRoot": {
                    "type": "string",
                    "description": "Absolute path to workspace root (ALWAYS pass explicitly in sandboxes/subfolders).",
                },
                "file": {
                    "type": "string",
                    "description": "Path relative to workspaceRoot (or inside it), e.g. 'spec.md' or 'code.py'.",
                },
                "target": {
                    "type": "string",
                    "description": "Symbol, Class.method, or Markdown heading inside 'file' (e.g. 'compute_stats'); never a filename alone.",
                },
                "reveal": {
                    "type": "string",
                    "pattern": RANGE_RE.pattern,
                    "description": "Line range string to reveal, e.g. '25-60'.",
                },
                "level": {
                    "type": "string",
                    "enum": list(ZOOM_LEVELS),
                    "default": DEFAULT_LEVEL,
                    "description": ZOOM_LEVEL_DESCRIPTION,
                },
                "budget": {
                    "type": "integer",
                    "minimum": 0,
                    "maximum": MAX_BUDGET_BYTES,
                    "default": DEFAULT_BUDGET,
                },
                "actor": {"type": "string", "description": "Optional agent identifier; records an active section claim."},
            },
            "required": ["file"],
            "anyOf": [{"required": ["target"]}, {"required": ["reveal"]}],
            "additionalProperties": False,
        },
        "annotations": READ_ONLY_ANNOTATIONS,
        "_meta": {"ui": {"resourceUri": APP_URI}},
    },
    {
        "name": "canvas_info",
        "title": "Sub0Canvas Info",
        "description": "Verify Sub0Canvas CLI readiness, binary path, and supported fold options.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "workspaceRoot": {"type": "string", "description": "Absolute path to workspace root."},
            },
            "additionalProperties": False,
        },
        "annotations": READ_ONLY_ANNOTATIONS,
    },
    {
        "name": "canvas_edit_section",
        "title": "Sub0Canvas Edit Section",
        "description": (
            "Atomically replace one symbol/section under a cross-platform per-file lock with AST syntax guard and claim check. "
            'Example: {"workspaceRoot":"/abs/dir","file":"code.py","target":"compute_stats","actor":"w1","content":"def compute_stats(...): ..."}'
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "workspaceRoot": {
                    "type": "string",
                    "description": "Absolute path to workspace root (ALWAYS pass explicitly in sandboxes/subfolders).",
                },
                "file": {
                    "type": "string",
                    "description": "Path relative to workspaceRoot (or inside it), e.g. 'pipeline.py'.",
                },
                "target": {"type": "string", "description": "Top-level function, Class.method, or section name to replace."},
                "content": {"type": "string", "description": "Complete replacement text for the target section (including def/class signature)."},
                "lines": {
                    "type": "array",
                    "items": {"type": "string"},
                    "minItems": 1,
                    "description": "Alternative to 'content': array of source lines joined with newlines (avoids multiline escaping issues).",
                },
                "actor": {"type": "string", "description": "Agent identifier for attribution and claim ownership (e.g. 'worker-1')."},
                "keepClaim": {"type": "boolean", "default": False, "description": "Keep actor's active claim after editing (default false releases it)."},
            },
            "required": ["file", "target"],
            "anyOf": [{"required": ["content"]}, {"required": ["lines"]}],
            "additionalProperties": False,
        },
        "annotations": EDIT_ANNOTATIONS,
        "_meta": {"ui": {"resourceUri": APP_URI}},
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
    <input id="file" placeholder="file or dir (e.g. docs/tooling/cli-reference.md)" style="flex:1;min-width:200px" />
    <select id="level">
      <option value="line">line</option>
      <option value="names">names</option>
      <option value="context" selected>context</option>
      <option value="declarations">declarations</option>
      <option value="full">full</option>
    </select>
    <input id="target" placeholder="symbol/heading" style="width:140px" />
    <input id="reveal" placeholder="reveal 1-40" style="width:95px" />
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
    else if (data.dir) $("file").value = data.dir;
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
    const tgt = $("target").value.trim();
    const rev = $("reveal").value.trim();
    const level = $("level").value;
    let tool = "canvas_fold";
    let args;
    if (tgt) {
      tool = "canvas_zoom";
      args = { file, target: tgt, level };
      if (rev) args.reveal = rev;
    } else {
      args = { files: [file], level };
      if (rev) args.reveal = rev;
    }
    if (lastRoot) args.workspaceRoot = lastRoot;
    try {
      const res = await sendRpc("tools/call", { name: tool, arguments: args });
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


_ARG_ALIASES = {
    "Path": "file",
    "path": "file",
    "File": "file",
    "Files": "files",
    "Dir": "dir",
    "Root": "workspaceRoot",
    "root": "workspaceRoot",
    "WorkspaceRoot": "workspaceRoot",
    "workspace_root": "workspaceRoot",
    "Target": "target",
    "Open": "open",
    "Level": "level",
    "Budget": "budget",
    "Reveal": "reveal",
    "Content": "content",
    "Lines": "lines",
    "Actor": "actor",
    "KeepClaim": "keepClaim",
}


def _normalize_tool_args(raw: Any) -> dict[str, Any]:
    if not isinstance(raw, dict):
        return {}
    data = raw
    if set(data.keys()) == {"Arguments"}:
        inner = data["Arguments"]
        if isinstance(inner, str):
            try:
                inner = json.loads(inner)
            except json.JSONDecodeError:
                inner = None
        if isinstance(inner, dict):
            data = inner
    out: dict[str, Any] = {}
    for k, v in data.items():
        canon = _ARG_ALIASES.get(k, k)
        if canon not in out:
            out[canon] = v
    return out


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
                "instructions": SERVER_INSTRUCTIONS,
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
        arguments = _normalize_tool_args(params.get("arguments"))
        try:
            if name == "canvas_fold":
                return ok(handle_fold(arguments))
            if name == "canvas_zoom":
                return ok(handle_zoom(arguments))
            if name == "canvas_info":
                return ok(handle_info(arguments))
            if name == "canvas_edit_section":
                return ok(handle_edit_section(arguments))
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
