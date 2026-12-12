#!/usr/bin/env python3
"""Sub0Canvas stdio MCP Server + MCP App viewer for Antigravity IDE.

Zero external dependencies (Python 3 stdlib only). Mirrors the workspace path
safety and fold-budget contract of tools/vscode-fold.mjs while exposing:
  - canvas_fold         (files or directory; ui://sub0canvas/viewer.html aux_pane + global)
  - canvas_zoom         (progressive symbol/heading/range zoom-in with typo hint)
  - canvas_edit_section (lock-safe, rebased, syntax-checked symbol/section or multi-edit)
  - canvas_batch        (multi-action read/query/atomic-write pipeline in one round-trip)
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
SERVER_VERSION = "0.6.2"
APP_URI = "ui://sub0canvas/viewer.html"
APP_MIME = "text/html;profile=mcp-app"
SERVER_INSTRUCTIONS = (
    "Sub0Canvas folds files to fit a 16k budget. ALWAYS pass workspaceRoot explicitly.\n"
    "1) Batch read: canvas_fold({\"workspaceRoot\":\"/abs/dir\",\"files\":[\"spec.md\",\"code.py\"],"
    "\"open\":[\"spec.md#Heading\",\"code.py#fn\"],\"level\":\"context\",\"actor\":\"w1\"})\n"
    "2) Single zoom (never level='full'): canvas_zoom({\"workspaceRoot\":\"/abs/dir\","
    "\"file\":\"code.py\",\"target\":\"fn\",\"actor\":\"w1\"})\n"
    "3) Edit section atomically (set returnFold=false to omit re-fold): canvas_edit_section({\"workspaceRoot\":\"/abs/dir\","
    "\"file\":\"code.py\",\"target\":\"fn\",\"actor\":\"w1\",\"content\":\"def fn(...): ...\"})\n"
    "4) Multi-action read+query+atomic write pipeline: canvas_batch({\"workspaceRoot\":\"/abs/dir\","
    "\"actor\":\"w1\",\"ops\":[{\"op\":\"grep\",\"pattern\":\"def \"},{\"op\":\"edit\",...}]})"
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


def _cursor_op(root: Path, fn: Any) -> Any:
    lock_dir = root / ".sub0canvas-lock"
    lock_dir.mkdir(parents=True, exist_ok=True)
    cursors_path = lock_dir / "cursors.json"
    lock_path = lock_dir / "cursors.lock"
    now = time.time()
    with open(lock_path, "a+", encoding="utf-8") as lfh:
        with _exclusive_file_lock(lfh):
            data: dict[str, Any] = {}
            if cursors_path.is_file():
                try:
                    loaded = json.loads(cursors_path.read_text(encoding="utf-8"))
                    if isinstance(loaded, dict):
                        data = loaded
                except (OSError, json.JSONDecodeError):
                    data = {}
            res, updated = fn(data, now)
            if updated is not None:
                cursors_path.write_text(json.dumps(updated, indent=2), encoding="utf-8")
            return res


def _record_last_put(root: Path, actor: str, portable: str, target: str, start_line: int, line_count: int, digest: str) -> None:
    def _put(data: dict[str, Any], now: float) -> tuple[None, dict[str, Any]]:
        actor_map = data.get(actor) if isinstance(data.get(actor), dict) else {}
        actor_map[portable] = {
            "file": portable,
            "target": target,
            "line": start_line,
            "newLineCount": line_count,
            "sha256": digest,
            "updatedAt": now,
        }
        data[actor] = actor_map
        return None, data
    _cursor_op(root, _put)


def _get_last_put(root: Path, actor: str, portable: str | None = None) -> dict[str, Any] | None:
    def _get(data: dict[str, Any], _now: float) -> tuple[dict[str, Any] | None, None]:
        actor_map = data.get(actor)
        if not isinstance(actor_map, dict) or not actor_map:
            return None, None
        if portable is not None:
            rec = actor_map.get(portable)
            return (rec if isinstance(rec, dict) else None), None
        recs = [v for v in actor_map.values() if isinstance(v, dict)]
        recs.sort(key=lambda r: float(r.get("updatedAt", 0.0)), reverse=True)
        return (recs[0] if recs else None), None
    return _cursor_op(root, _get)


def handle_fold(args: dict[str, Any]) -> dict[str, Any]:
    root, root_defaulted = resolve_root_info(args.get("workspaceRoot"))
    files = args.get("files")
    dir_arg = args.get("dir")
    level = args.get("level", DEFAULT_LEVEL)
    budget = args.get("budget", DEFAULT_BUDGET)
    reveal = args.get("reveal")
    open_targets = args.get("open") or []
    actor = str(args.get("actor") or "").strip()
    isolated = bool(args.get("isolated", False))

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

    if isolated:
        if not open_targets:
            raise FoldToolError("isolated=true requires open=['file#target', ...] to select virtual sections")
        rendered = _render_isolated_files(exe, root, root_defaulted, resolved_files, open_targets)
    else:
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


def _python_symbol_index(text: str) -> tuple[dict[str, tuple[int, int]], list[str]]:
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
    return matches, available


def _find_python_symbol_span(text: str, target: str) -> tuple[int, int, list[str]]:
    matches, available = _python_symbol_index(text)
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


def _enclosing_symbol_for_line(path: Path, text: str, lineno: int, cache: dict[str, Any]) -> str | None:
    key = str(path)
    if path.suffix == ".py":
        if key not in cache:
            try:
                matches, _ = _python_symbol_index(text)
                cache[key] = sorted(matches.items(), key=lambda kv: kv[1][1] - kv[1][0])
            except SyntaxError:
                cache[key] = []
        for sym, (s, e) in cache[key]:
            if s <= lineno <= e:
                return sym
        return None
    if path.suffix in (".md", ".markdown"):
        if key not in cache:
            headings: list[tuple[int, str]] = []
            for idx, ln in enumerate(text.splitlines(), 1):
                mh = re.match(r"^#{1,6}\s+(.*)$", ln)
                if mh:
                    headings.append((idx, mh.group(1).strip()))
            cache[key] = headings
        cur: str | None = None
        for h_line, title in cache[key]:
            if h_line <= lineno:
                cur = title
            else:
                break
        return cur
    return None


SKIP_SCAN_DIRS = {".git", ".sub0canvas-lock", "__pycache__", "node_modules", ".venv", "venv"}
BINARY_EXTS = {".png", ".jpg", ".jpeg", ".gif", ".webp", ".ico", ".pdf", ".zip", ".gz", ".so", ".dll", ".exe", ".o", ".a"}


def _iter_workspace_files(
    root: Path,
    subdir: str | None = None,
    files: list[str] | None = None,
    defaulted: bool = False,
) -> list[str]:
    if files:
        out: list[str] = []
        seen: set[str] = set()
        for f in files:
            portable, _ = resolve_file(root, f, defaulted)
            if portable not in seen:
                seen.add(portable)
                out.append(portable)
        return sorted(out)

    rel_dir = resolve_dir(root, subdir or ".", defaulted)
    base = root if rel_dir == "." else (root / rel_dir)
    out = []
    for cur, dirs, names in os.walk(base):
        dirs[:] = sorted(d for d in dirs if d not in SKIP_SCAN_DIRS)
        cur_p = Path(cur)
        for name in sorted(names):
            p = cur_p / name
            if p.suffix.lower() in BINARY_EXTS:
                continue
            try:
                if not p.is_file() or p.stat().st_size > MAX_SOURCE_BYTES:
                    continue
            except OSError:
                continue
            out.append(p.relative_to(root).as_posix())
    return out


def _ls_workspace(root: Path, subdir: str | None = None, limit: int = 50, defaulted: bool = False) -> dict[str, Any]:
    if not isinstance(limit, int) or isinstance(limit, bool) or not (1 <= limit <= 200):
        raise FoldToolError("limit must be an integer between 1 and 200")
    files = _iter_workspace_files(root, subdir=subdir, defaulted=defaulted)
    claims = _claims_for(root)
    claims_by_file: dict[str, list[dict[str, Any]]] = {}
    for c in claims:
        claims_by_file.setdefault(str(c.get("file", "")), []).append(c)

    entries: list[dict[str, Any]] = []
    lines_out: list[str] = []
    for portable in files[:limit]:
        p = root / portable
        try:
            n_lines = len(p.read_text(encoding="utf-8", errors="replace").splitlines())
        except OSError:
            n_lines = 0
        fclaims = claims_by_file.get(portable, [])
        claim_txt = (
            " [claims: " + ", ".join(f"{c['target']}({c['actor']})" for c in fclaims) + "]"
            if fclaims
            else ""
        )
        entries.append({"file": portable, "lines": n_lines, "claims": fclaims})
        lines_out.append(f"{portable} ({n_lines} lines){claim_txt}")
    if len(files) > limit:
        lines_out.append(f"... ({len(files) - limit} more files; increase limit or narrow dir)")
    return {"total": len(files), "entries": entries, "rendered": "\n".join(lines_out) or "(no files)"}


def _grep_workspace(
    root: Path,
    pattern: str,
    files: list[str] | None = None,
    subdir: str | None = None,
    regex: bool = False,
    max_matches: int = 30,
    defaulted: bool = False,
) -> dict[str, Any]:
    if not isinstance(pattern, str) or not pattern:
        raise FoldToolError("grep requires a non-empty string pattern")
    if not isinstance(max_matches, int) or isinstance(max_matches, bool) or not (1 <= max_matches <= 200):
        raise FoldToolError("maxMatches must be an integer between 1 and 200")
    compiled = None
    if regex:
        try:
            compiled = re.compile(pattern)
        except re.error as exc:
            raise FoldToolError(f"Invalid grep regex {pattern!r}: {exc}") from exc

    scan_files = _iter_workspace_files(root, subdir=subdir, files=files, defaulted=defaulted)
    matches: list[dict[str, Any]] = []
    lines_out: list[str] = []
    sym_cache: dict[str, Any] = {}
    truncated = False

    for portable in scan_files:
        p = root / portable
        try:
            text = p.read_text(encoding="utf-8")
        except (OSError, UnicodeDecodeError):
            continue
        for lineno, line_txt in enumerate(text.splitlines(), 1):
            hit = bool(compiled.search(line_txt)) if compiled else (pattern in line_txt)
            if not hit:
                continue
            if len(matches) >= max_matches:
                truncated = True
                break
            sym = _enclosing_symbol_for_line(p, text, lineno, sym_cache)
            loc = f"{portable}#{sym}" if sym else portable
            matches.append({"file": portable, "line": lineno, "symbol": sym, "text": line_txt})
            lines_out.append(f"{loc}:{lineno}: {line_txt}")
        if truncated:
            break
    if truncated:
        lines_out.append(f"... (truncated at maxMatches={max_matches})")
    rendered = "\n".join(lines_out) if lines_out else f"(no matches for {pattern!r})"
    return {"pattern": pattern, "matches": matches, "count": len(matches), "truncated": truncated, "rendered": rendered}


def _read_near(
    root: Path,
    actor: str,
    file_arg: str | None = None,
    line: int | None = None,
    before_lines: int = 10,
    after_lines: int = 10,
    defaulted: bool = False,
) -> dict[str, Any]:
    if not isinstance(before_lines, int) or isinstance(before_lines, bool) or before_lines < 0 or before_lines > 200:
        raise FoldToolError("beforeLines must be an integer between 0 and 200")
    if not isinstance(after_lines, int) or isinstance(after_lines, bool) or after_lines < 0 or after_lines > 200:
        raise FoldToolError("afterLines must be an integer between 0 and 200")

    anchor_src = "line"
    if isinstance(file_arg, str) and file_arg.strip():
        portable, _ = resolve_file(root, file_arg.strip(), defaulted)
    else:
        cursor = _get_last_put(root, actor, None)
        if not cursor:
            raise FoldToolError(f"No last_put cursor recorded for actor '{actor}'; pass file/line or edit first.")
        portable = str(cursor["file"])

    if line is None:
        cursor = _get_last_put(root, actor, portable)
        if not cursor:
            raise FoldToolError(f"No last_put cursor recorded for actor '{actor}' on {portable}; pass explicit line.")
        anchor = int(cursor["line"])
        anchor_src = "last_put"
    else:
        if not isinstance(line, int) or isinstance(line, bool) or line < 1:
            raise FoldToolError("line must be a positive integer")
        anchor = line

    lines = (root / portable).read_text(encoding="utf-8", errors="replace").splitlines()
    start = max(1, anchor - before_lines)
    end = min(len(lines), anchor + after_lines) if lines else 0
    rendered_lines = [f"{i:5d}| {lines[i - 1]}" for i in range(start, end + 1)]
    return {
        "file": portable,
        "anchor": anchor,
        "anchorSource": anchor_src,
        "range": f"{start}-{end}",
        "rendered": f"# {portable} ({start}-{end}, anchor={anchor_src}@{anchor})\n" + "\n".join(rendered_lines),
    }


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


def _render_isolated_files(
    exe: Path,
    root: Path,
    root_defaulted: bool,
    resolved_files: list[str],
    open_targets: list[str],
) -> str:
    """Render ONLY opened sections with collapsed single-line stubs for unrelated sibling blocks."""
    targets_by_file: dict[str, list[str]] = {f: [] for f in resolved_files}
    for spec in open_targets:
        if "#" in spec:
            fpart, tpart = spec.split("#", 1)
            p_file, _ = resolve_file(root, fpart.strip(), root_defaulted)
            targets_by_file.setdefault(p_file, []).append(tpart.strip())
        elif len(resolved_files) == 1:
            targets_by_file[resolved_files[0]].append(spec.strip())
        else:
            raise FoldToolError(f"isolated open target {spec!r} must use 'file#target' format")

    chunks: list[str] = []
    multi = len(resolved_files) > 1
    for portable in resolved_files:
        p = root / portable
        text = p.read_text(encoding="utf-8", errors="replace")
        lines = text.splitlines()
        n_lines = len(lines)
        visible: set[int] = set()
        tlist = targets_by_file.get(portable) or []
        if not tlist and n_lines > 0:
            chunks_inner = [f"1-{n_lines}| ... ({n_lines} lines folded)"]
            if multi:
                chunks.append(f"=== {portable} ===\n" + "\n".join(chunks_inner))
            else:
                chunks.append("\n".join(chunks_inner))
            continue

        if p.suffix == ".py":
            matches, available = _python_symbol_index(text)
            for tgt in tlist:
                if tgt in matches:
                    s, e = matches[tgt]
                elif "." not in tgt:
                    suf = [(k, v) for k, v in matches.items() if k.endswith(f".{tgt}")]
                    if len(suf) != 1:
                        raise FoldToolError(
                            f"Symbol {tgt!r} not found in {portable}. Available: {', '.join(available) or '(none)'}"
                        )
                    tgt, (s, e) = suf[0]
                else:
                    raise FoldToolError(
                        f"Symbol {tgt!r} not found in {portable}. Available: {', '.join(available) or '(none)'}"
                    )
                if "." in tgt:
                    cls_name = tgt.split(".", 1)[0]
                    if cls_name in matches:
                        visible.add(matches[cls_name][0])
                visible.update(range(s, e + 1))
        else:
            for tgt in tlist:
                s, e = _find_cli_section_span(exe, root, portable, tgt)
                visible.update(range(s, e + 1))

        out_lines: list[str] = []
        ln = 1
        while ln <= n_lines:
            if ln in visible:
                out_lines.append(f"{ln:5d}| {lines[ln - 1]}")
                ln += 1
            else:
                g_start = ln
                while ln <= n_lines and ln not in visible:
                    ln += 1
                g_end = ln - 1
                cnt = g_end - g_start + 1
                if g_start == g_end:
                    out_lines.append(f"{g_start}| ... (1 line folded)")
                else:
                    out_lines.append(f"{g_start}-{g_end}| ... ({cnt} lines folded)")
        body = "\n".join(out_lines)
        chunks.append(f"=== {portable} ===\n{body}" if multi else body)

    return "\n".join(chunks) + ("\n" if chunks else "")


def _extract_write_content(op: dict[str, Any], op_kind: str) -> str:
    content = op.get("content")
    lines_arg = op.get("lines")
    if content is not None and lines_arg is not None:
        raise FoldToolError(f"Provide either content (string) or lines (array of lines) for {op_kind}, not both")
    if lines_arg is not None:
        if not isinstance(lines_arg, list) or not lines_arg or not all(isinstance(ln, str) for ln in lines_arg):
            raise FoldToolError(f"lines must be a non-empty array of strings for {op_kind}")
        content = "\n".join(lines_arg)
    if not isinstance(content, str) or not content.strip():
        raise FoldToolError(f"content (or lines) must be non-empty for {op_kind}")
    return content


def _resolve_span_in_text(
    exe: Path,
    root: Path,
    portable: str,
    target_path: Path,
    current_text: str,
    target: str,
    modified_flag: bool,
) -> tuple[int, int]:
    if target_path.suffix == ".py":
        start, end, _ = _find_python_symbol_span(current_text, target)
        return start, end
    if not modified_flag:
        return _find_cli_section_span(exe, root, portable, target)
    with tempfile.TemporaryDirectory(prefix=".s0c-stage-") as stage_dir:
        tmp_root = Path(stage_dir)
        tmp_file = tmp_root / portable
        tmp_file.parent.mkdir(parents=True, exist_ok=True)
        tmp_file.write_text(current_text, encoding="utf-8")
        return _find_cli_section_span(exe, tmp_root, portable, target)


def _apply_staged_writes(
    root: Path,
    root_defaulted: bool,
    actor: str,
    write_ops: list[dict[str, Any]],
) -> list[dict[str, Any]]:
    """Validate and apply one or more edit/append ops atomically across workspace files."""
    if not write_ops:
        return []

    exe = find_executable()
    normalized: list[dict[str, Any]] = []
    files_needed: set[str] = set()

    for idx, raw_op in enumerate(write_ops):
        if not isinstance(raw_op, dict):
            raise FoldToolError(f"Write op #{idx + 1} must be an object")
        op = _normalize_tool_args(raw_op)
        op_kind = str(op.get("op") or "edit").strip()
        if op_kind not in ("edit", "append"):
            raise FoldToolError(f"Unsupported write op {op_kind!r}; expected 'edit' or 'append'")

        file_arg = op.get("file")
        target = op.get("target")
        if (not isinstance(file_arg, str) or not file_arg.strip()) and isinstance(target, str) and "#" in target:
            split_file, split_target = target.split("#", 1)
            file_arg = split_file.strip()
            target = split_target.strip()
        if not isinstance(file_arg, str) or not file_arg.strip():
            raise FoldToolError(
                f"file is required for {op_kind} under {_root_hint(root, root_defaulted)}. Example: "
                f'{{"workspaceRoot":"{root}","file":"code.py","target":"my_fn","actor":"{actor}","content":"def my_fn(): ..."}}'
            )
        portable, _ = resolve_file(root, file_arg.strip(), root_defaulted)

        pos = str(op.get("position") or "after").strip().lower()
        if op_kind == "append" and pos not in ("front", "back", "before", "after"):
            raise FoldToolError("append position must be one of: front, back, before, after")

        needs_target = op_kind == "edit" or pos in ("before", "after")
        target_str = str(target or "").strip()
        if needs_target and not target_str:
            raise FoldToolError(
                f"target (symbol, function, class, or heading) is required for {op_kind} on {portable}. Example: "
                f'{{"workspaceRoot":"{root}","file":"{portable}","target":"my_fn","actor":"{actor}","content":"def my_fn(): ..."}}'
            )

        content = _extract_write_content(op, op_kind)
        keep_claim = bool(op.get("keepClaim", False))
        ensure_nl = bool(op.get("ensureNewline", True))
        op_actor = str(op.get("actor") or actor).strip() or "agent"
        files_needed.add(portable)
        normalized.append(
            {
                "op": op_kind,
                "portable": portable,
                "target": target_str,
                "position": pos,
                "content": content,
                "keepClaim": keep_claim,
                "ensureNewline": ensure_nl,
                "actor": op_actor,
            }
        )

    lock_dir = root / ".sub0canvas-lock"
    lock_dir.mkdir(parents=True, exist_ok=True)
    receipts: list[dict[str, Any]] = []

    with contextlib.ExitStack() as stack:
        for portable in sorted(files_needed):
            escaped = portable.replace("%", "%25").replace("/", "%2F")
            lock_path = lock_dir / f"{escaped}.lock"
            lfh = stack.enter_context(open(lock_path, "a+", encoding="utf-8"))
            stack.enter_context(_exclusive_file_lock(lfh))

        # Check foreign claims up front before mutating any staged buffer
        for step in normalized:
            if step["target"]:
                _assert_no_foreign_claim(root, step["portable"], step["target"], step["actor"])

        staged: dict[str, str] = {
            p: (root / p).read_text(encoding="utf-8") for p in sorted(files_needed)
        }
        orig_staged = dict(staged)
        modified_bufs: set[str] = set()
        per_file_steps: dict[str, list[dict[str, Any]]] = {}

        def _apply_one(text: str, step: dict[str, Any], mod_flag: bool, fix_f11: bool = False) -> tuple[str, str, int, int]:
            lines = text.splitlines()
            rep_src = step["content"].replace('\\"', '"') if fix_f11 else step["content"]
            rep_lines = rep_src.rstrip("\n").splitlines()
            if step["op"] == "edit":
                start, end = _resolve_span_in_text(
                    exe, root, step["portable"], root / step["portable"], text, step["target"], mod_flag
                )
                orig_first = lines[start - 1]
                base_indent = orig_first[: len(orig_first) - len(orig_first.lstrip(" \t"))]
                first_rep = next((ln for ln in rep_lines if ln.strip()), "")
                if base_indent and first_rep and not first_rep[:1].isspace():
                    dedented = textwrap.dedent("\n".join(rep_lines)).splitlines()
                    rep_lines = [(base_indent + ln if ln else "") for ln in dedented]
                new_lines = lines[: start - 1] + rep_lines + lines[end:]
                span_label = f"{start}-{end}"
                anchor_line = start
            else:
                pos = step["position"]
                if pos == "front":
                    new_lines = rep_lines + lines
                    span_label = "0-0"
                    anchor_line = 1
                elif pos == "back":
                    anchor_line = len(lines) + 1
                    new_lines = lines + rep_lines
                    span_label = f"{anchor_line}-{anchor_line}"
                else:
                    start, end = _resolve_span_in_text(
                        exe, root, step["portable"], root / step["portable"], text, step["target"], mod_flag
                    )
                    if pos == "before":
                        new_lines = lines[: start - 1] + rep_lines + lines[start - 1 :]
                        span_label = f"{start}-{start}"
                        anchor_line = start
                    else:
                        new_lines = lines[:end] + rep_lines + lines[end:]
                        anchor_line = end + 1
                        span_label = f"{anchor_line}-{anchor_line}"
            trailing = "\n" if (new_lines and (step["ensureNewline"] or text.endswith("\n"))) else ""
            return "\n".join(new_lines) + trailing, span_label, anchor_line, len(rep_lines)

        for step in normalized:
            portable = step["portable"]
            next_text, span_label, anchor_line, rep_count = _apply_one(
                staged[portable], step, portable in modified_bufs, fix_f11=False
            )
            staged[portable] = next_text
            modified_bufs.add(portable)
            per_file_steps.setdefault(portable, []).append(step)
            receipts.append(
                {
                    "op": step["op"],
                    "file": portable,
                    "target": step["target"] or step["position"],
                    "actor": step["actor"],
                    "keepClaim": step["keepClaim"],
                    "replacedLines": span_label,
                    "anchorLine": anchor_line,
                    "newLineCount": rep_count,
                }
            )

        # Atomic pre-commit gate: validate every modified Python file BEFORE any disk write
        digests: dict[str, str] = {}
        for portable in sorted(files_needed):
            new_text = staged[portable]
            if (root / portable).suffix == ".py":
                try:
                    ast.parse(new_text)
                except SyntaxError as exc:
                    repaired_ok = False
                    steps_for_file = per_file_steps.get(portable, [])
                    if any('\\"' in s["content"] for s in steps_for_file):
                        cand_text = orig_staged[portable]
                        for idx_s, s in enumerate(steps_for_file):
                            cand_text, _, _, _ = _apply_one(cand_text, s, idx_s > 0, fix_f11=True)
                        try:
                            ast.parse(cand_text)
                            staged[portable] = cand_text
                            new_text = cand_text
                            repaired_ok = True
                        except SyntaxError:
                            repaired_ok = False
                    if not repaired_ok:
                        rel_steps = [r["target"] for r in receipts if r["file"] == portable]
                        raise FoldToolError(
                            f"SyntaxError in replacement for {portable}#{','.join(rel_steps)} "
                            f"(line {exc.lineno}): {exc.msg}; file unchanged"
                        ) from exc
            digests[portable] = hashlib.sha256(new_text.encode("utf-8")).hexdigest()[:12]

        # Commit staged buffers to disk atomically per file
        for portable in sorted(files_needed):
            target_path = root / portable
            fd, tmp_name = tempfile.mkstemp(prefix=".s0c-edit-", dir=str(target_path.parent))
            try:
                with os.fdopen(fd, "w", encoding="utf-8") as tmp_fh:
                    tmp_fh.write(staged[portable])
                os.replace(tmp_name, target_path)
            except Exception:
                try:
                    os.unlink(tmp_name)
                except OSError:
                    pass
                raise

    # Update cursors & claims post-commit
    for r in receipts:
        portable = r["file"]
        r["sha256"] = digests[portable]
        _record_last_put(
            root, r["actor"], portable, r["target"], r["anchorLine"], r["newLineCount"], digests[portable]
        )
        if not r["keepClaim"] and r["target"]:
            _release_claim(root, portable, r["target"], r["actor"])

    return receipts


def handle_edit_section(args: dict[str, Any]) -> dict[str, Any]:
    root, root_defaulted = resolve_root_info(args.get("workspaceRoot"))
    actor = str(args.get("actor") or "agent").strip() or "agent"
    return_fold = bool(args.get("returnFold", False))
    edits_arg = args.get("edits")

    if edits_arg is not None:
        if not isinstance(edits_arg, list) or not edits_arg:
            raise FoldToolError("edits must be a non-empty array of {file, target, content|lines} objects")
        write_ops = [{"op": "edit", **dict(item)} if isinstance(item, dict) else item for item in edits_arg]
        receipts = _apply_staged_writes(root, root_defaulted, actor, write_ops)
        touched_files = sorted(dict.fromkeys(r["file"] for r in receipts))
        header_lines = [
            f"# edited {r['file']}#{r['target']} (lines {r['replacedLines']} -> {r['newLineCount']} lines, sha256={r['sha256']}, actor={r['actor']})"
            for r in receipts
        ]
        rendered = ""
        text_body = "\n".join(header_lines) + "\n"
        if return_fold:
            folded = handle_fold({"workspaceRoot": str(root), "files": touched_files, "level": "context"})
            rendered = folded["structuredContent"]["rendered"]
            text_body += folded["content"][0]["text"]
        return {
            "content": [{"type": "text", "text": text_body}],
            "structuredContent": {
                "mode": "edit",
                "workspaceRoot": str(root),
                "files": touched_files,
                "edits": receipts,
                "actor": actor,
                "rendered": rendered,
            },
        }

    single_op = {
        "op": "edit",
        "file": args.get("file"),
        "target": args.get("target"),
        "content": args.get("content"),
        "lines": args.get("lines"),
        "actor": actor,
        "keepClaim": args.get("keepClaim", False),
    }
    rec = _apply_staged_writes(root, root_defaulted, actor, [single_op])[0]
    portable = rec["file"]
    rendered = ""
    head = (
        f"# edited {portable}#{rec['target']} (lines {rec['replacedLines']} -> "
        f"{rec['newLineCount']} lines, sha256={rec['sha256']}, actor={actor})\n"
    )
    if return_fold:
        folded = handle_fold({"workspaceRoot": str(root), "files": [portable], "level": "context"})
        rendered = folded["structuredContent"]["rendered"]
        text_body = head + folded["content"][0]["text"]
    else:
        text_body = head
    return {
        "content": [{"type": "text", "text": text_body}],
        "structuredContent": {
            "mode": "edit",
            "workspaceRoot": str(root),
            "file": portable,
            "target": rec["target"],
            "actor": actor,
            "replacedLines": rec["replacedLines"],
            "newLineCount": rec["newLineCount"],
            "sha256": rec["sha256"],
            "rendered": rendered,
        },
    }


MAX_SCRIPT_STEPS = 250
MAX_LOOP_ITERS = 64
SAFE_METHODS = {
    "str": {"strip", "lstrip", "rstrip", "lower", "upper", "replace", "split", "splitlines", "join", "startswith", "endswith", "find"},
    "list": {"append", "extend"},
    "dict": {"get", "keys", "values", "items"},
}


def _eval_canvas_script(
    root: Path,
    root_defaulted: bool,
    actor: str,
    script: str,
    return_fold: bool,
) -> dict[str, Any]:
    """Evaluate a strictly whitelisted Python-AST expression script over Canvas ops."""
    if not isinstance(script, str) or not script.strip():
        raise FoldToolError("script must be a non-empty Python-subset string")
    if len(script) > 16384:
        raise FoldToolError("script exceeds 16 KiB limit")
    try:
        tree = ast.parse(script, mode="exec")
    except SyntaxError as exc:
        raise FoldToolError(f"SyntaxError in script (line {exc.lineno}): {exc.msg}") from exc

    staged_writes: list[dict[str, Any]] = []
    logs: list[str] = []
    steps = 0

    def _tick() -> None:
        nonlocal steps
        steps += 1
        if steps > MAX_SCRIPT_STEPS:
            raise FoldToolError(f"canvas_batch script exceeded {MAX_SCRIPT_STEPS} AST steps")

    def _fn_ls(dir: str | None = None, limit: int = 50) -> list[dict[str, Any]]:
        res = _ls_workspace(root, subdir=dir, limit=limit, defaulted=root_defaulted)
        logs.append(f"[ls {res['total']} files]\n{res['rendered']}")
        return list(res["entries"])

    def _fn_grep(
        pattern: str,
        files: list[str] | None = None,
        dir: str | None = None,
        regex: bool = False,
        maxMatches: int = 30,
    ) -> list[dict[str, Any]]:
        res = _grep_workspace(root, pattern, files=files, subdir=dir, regex=regex, max_matches=maxMatches, defaulted=root_defaulted)
        logs.append(f"[grep {res['count']} hits]\n{res['rendered']}")
        return list(res["matches"])

    def _fn_fold(
        files: list[str] | None = None,
        dir: str | None = None,
        open: list[str] | None = None,
        level: str = DEFAULT_LEVEL,
        budget: int = DEFAULT_BUDGET,
        isolated: bool = False,
    ) -> str:
        res = handle_fold(
            {
                "workspaceRoot": str(root),
                "files": files,
                "dir": dir,
                "open": open or [],
                "level": level,
                "budget": budget,
                "isolated": isolated,
                "actor": actor,
            }
        )
        logs.append(res["content"][0]["text"].rstrip())
        return str(res["structuredContent"]["rendered"])

    def _fn_zoom(file: str, target: str | None = None, reveal: str | None = None, level: str = DEFAULT_LEVEL) -> str:
        res = handle_zoom({"workspaceRoot": str(root), "file": file, "target": target, "reveal": reveal, "level": level, "actor": actor})
        logs.append(res["content"][0]["text"].rstrip())
        return str(res["structuredContent"]["rendered"])

    def _fn_read_near(file: str | None = None, line: int | None = None, beforeLines: int = 10, afterLines: int = 10) -> str:
        res = _read_near(root, actor, file_arg=file, line=line, before_lines=beforeLines, after_lines=afterLines, defaulted=root_defaulted)
        logs.append(res["rendered"])
        return str(res["rendered"])

    def _fn_edit(
        file: str,
        target: str,
        content: str | None = None,
        lines: list[str] | None = None,
        keepClaim: bool = False,
    ) -> dict[str, Any]:
        op = {"op": "edit", "file": file, "target": target, "content": content, "lines": lines, "keepClaim": keepClaim, "actor": actor}
        staged_writes.append(op)
        return {"staged": True, "op": "edit", "file": file, "target": target}

    def _fn_append(
        file: str,
        content: str | None = None,
        lines: list[str] | None = None,
        target: str | None = None,
        position: str = "after",
        ensureNewline: bool = True,
    ) -> dict[str, Any]:
        op = {"op": "append", "file": file, "target": target, "position": position, "content": content, "lines": lines, "ensureNewline": ensureNewline, "actor": actor}
        staged_writes.append(op)
        return {"staged": True, "op": "append", "file": file, "position": position}

    def _fn_print(*parts: Any) -> None:
        logs.append(" ".join(str(p) for p in parts))

    env: dict[str, Any] = {
        "ls": _fn_ls,
        "grep": _fn_grep,
        "fold": _fn_fold,
        "zoom": _fn_zoom,
        "read_near": _fn_read_near,
        "edit": _fn_edit,
        "append": _fn_append,
        "print": _fn_print,
        "len": len,
        "sorted": sorted,
        "min": min,
        "max": max,
        "range": range,
        "enumerate": enumerate,
        "str": str,
        "int": int,
        "bool": bool,
        "list": list,
        "dict": dict,
    }

    def _eval_expr(node: ast.AST) -> Any:
        _tick()
        if isinstance(node, ast.Constant):
            return node.value
        if isinstance(node, ast.Name):
            if node.id.startswith("_"):
                raise FoldToolError(f"Disallowed private/dunder identifier in script: {node.id!r}")
            if node.id not in env:
                raise FoldToolError(f"Unknown name in script: {node.id!r}")
            return env[node.id]
        if isinstance(node, ast.List):
            return [_eval_expr(e) for e in node.elts]
        if isinstance(node, ast.Tuple):
            return tuple(_eval_expr(e) for e in node.elts)
        if isinstance(node, ast.Dict):
            return {(_eval_expr(k) if k is not None else None): _eval_expr(v) for k, v in zip(node.keys, node.values)}
        if isinstance(node, ast.JoinedStr):
            return "".join(str(_eval_expr(v)) for v in node.values)
        if isinstance(node, ast.FormattedValue):
            return _eval_expr(node.value)
        if isinstance(node, ast.Subscript):
            obj = _eval_expr(node.value)
            if isinstance(node.slice, ast.Slice):
                lo = _eval_expr(node.slice.lower) if node.slice.lower is not None else None
                hi = _eval_expr(node.slice.upper) if node.slice.upper is not None else None
                st = _eval_expr(node.slice.step) if node.slice.step is not None else None
                return obj[lo:hi:st]
            return obj[_eval_expr(node.slice)]
        if isinstance(node, ast.Attribute):
            if node.attr.startswith("_"):
                raise FoldToolError(f"Disallowed private/dunder attribute in script: {node.attr!r}")
            obj = _eval_expr(node.value)
            allowed = (
                SAFE_METHODS["str"] if isinstance(obj, str)
                else SAFE_METHODS["list"] if isinstance(obj, list)
                else SAFE_METHODS["dict"] if isinstance(obj, dict)
                else set()
            )
            if node.attr not in allowed:
                raise FoldToolError(f"Disallowed attribute {node.attr!r} on {type(obj).__name__}")
            return getattr(obj, node.attr)
        if isinstance(node, ast.UnaryOp):
            val = _eval_expr(node.operand)
            if isinstance(node.op, ast.Not):
                return not val
            if isinstance(node.op, ast.USub):
                return -val
            raise FoldToolError(f"Unsupported unary op: {type(node.op).__name__}")
        if isinstance(node, ast.BoolOp):
            if isinstance(node.op, ast.And):
                res: Any = True
                for v in node.values:
                    res = _eval_expr(v)
                    if not res:
                        return res
                return res
            if isinstance(node.op, ast.Or):
                res = False
                for v in node.values:
                    res = _eval_expr(v)
                    if res:
                        return res
                return res
            raise FoldToolError(f"Unsupported bool op: {type(node.op).__name__}")
        if isinstance(node, ast.Compare):
            left = _eval_expr(node.left)
            for cmp_op, comp_node in zip(node.ops, node.comparators):
                right = _eval_expr(comp_node)
                ok_cmp = (
                    (left == right) if isinstance(cmp_op, ast.Eq)
                    else (left != right) if isinstance(cmp_op, ast.NotEq)
                    else (left < right) if isinstance(cmp_op, ast.Lt)
                    else (left <= right) if isinstance(cmp_op, ast.LtE)
                    else (left > right) if isinstance(cmp_op, ast.Gt)
                    else (left >= right) if isinstance(cmp_op, ast.GtE)
                    else (left in right) if isinstance(cmp_op, ast.In)
                    else (left not in right) if isinstance(cmp_op, ast.NotIn)
                    else None
                )
                if ok_cmp is None:
                    raise FoldToolError(f"Unsupported comparison op: {type(cmp_op).__name__}")
                if not ok_cmp:
                    return False
                left = right
            return True
        if isinstance(node, ast.BinOp):
            lval, rval = _eval_expr(node.left), _eval_expr(node.right)
            if isinstance(node.op, ast.Add):
                return lval + rval
            if isinstance(node.op, ast.Sub):
                return lval - rval
            if isinstance(node.op, ast.Mult):
                return lval * rval
            raise FoldToolError(f"Unsupported binary op: {type(node.op).__name__}")
        if isinstance(node, ast.ListComp):
            if len(node.generators) != 1 or node.generators[0].is_async:
                raise FoldToolError("Only single synchronous list comprehensions are allowed")
            gen = node.generators[0]
            if not isinstance(gen.target, ast.Name) or gen.target.id.startswith("_"):
                raise FoldToolError("Disallowed comprehension loop target")
            items = list(_eval_expr(gen.iter))[:MAX_LOOP_ITERS]
            saved = env.get(gen.target.id, _MISSING)
            out_list: list[Any] = []
            try:
                for it in items:
                    env[gen.target.id] = it
                    if all(_eval_expr(c) for c in gen.ifs):
                        out_list.append(_eval_expr(node.elt))
            finally:
                if saved is _MISSING:
                    env.pop(gen.target.id, None)
                else:
                    env[gen.target.id] = saved
            return out_list
        if isinstance(node, ast.Call):
            fn = _eval_expr(node.func)
            if not callable(fn):
                raise FoldToolError("Target of call in script is not callable")
            pos_args = [_eval_expr(a) for a in node.args]
            kw_args: dict[str, Any] = {}
            for kw in node.keywords:
                if kw.arg is None:
                    raise FoldToolError("**kwargs unpacking not allowed in script")
                kw_args[kw.arg] = _eval_expr(kw.value)
            return fn(*pos_args, **kw_args)
        raise FoldToolError(f"Disallowed AST expression node in canvas script: {type(node).__name__}")

    def _exec_stmts(stmts: list[ast.stmt]) -> None:
        for st in stmts:
            _tick()
            if isinstance(st, ast.Assign):
                if len(st.targets) != 1 or not isinstance(st.targets[0], ast.Name) or st.targets[0].id.startswith("_"):
                    raise FoldToolError("Script assignments must target a single simple variable")
                env[st.targets[0].id] = _eval_expr(st.value)
            elif isinstance(st, ast.AugAssign):
                if not isinstance(st.target, ast.Name) or st.target.id not in env or st.target.id.startswith("_"):
                    raise FoldToolError("Invalid augmented assignment target in script")
                if not isinstance(st.op, (ast.Add, ast.Sub)):
                    raise FoldToolError("Script only allows += and -= augmented assignments")
                cur_v = env[st.target.id]
                delta = _eval_expr(st.value)
                env[st.target.id] = (cur_v + delta) if isinstance(st.op, ast.Add) else (cur_v - delta)
            elif isinstance(st, ast.Expr):
                _eval_expr(st.value)
            elif isinstance(st, ast.If):
                if _eval_expr(st.test):
                    _exec_stmts(st.body)
                elif st.orelse:
                    _exec_stmts(st.orelse)
            elif isinstance(st, ast.For):
                if st.orelse:
                    raise FoldToolError("For loops in script do not support an else clause")
                if isinstance(st.target, ast.Name) and not st.target.id.startswith("_"):
                    bind_names = [st.target.id]
                    unpack = False
                elif (
                    isinstance(st.target, ast.Tuple)
                    and st.target.elts
                    and all(isinstance(e, ast.Name) and not e.id.startswith("_") for e in st.target.elts)
                ):
                    bind_names = [e.id for e in st.target.elts]  # type: ignore[union-attr]
                    unpack = True
                else:
                    raise FoldToolError("For loops in script require simple identifier or flat tuple targets")
                seq = list(_eval_expr(st.iter))
                if len(seq) > MAX_LOOP_ITERS:
                    raise FoldToolError(f"Script for-loop exceeds {MAX_LOOP_ITERS} iterations")
                for item in seq:
                    if unpack:
                        vals = list(item)
                        if len(vals) != len(bind_names):
                            raise FoldToolError("Tuple unpack mismatch in script for-loop")
                        for bn, bv in zip(bind_names, vals):
                            env[bn] = bv
                    else:
                        env[bind_names[0]] = item
                    _exec_stmts(st.body)
            else:
                raise FoldToolError(f"Disallowed statement in canvas script: {type(st).__name__}")

    _exec_stmts(tree.body)
    receipts = _apply_staged_writes(root, root_defaulted, actor, staged_writes) if staged_writes else []
    for rec in receipts:
        logs.append(
            f"[script {rec['op']}] {rec['file']}#{rec['target']} "
            f"(lines {rec['replacedLines']} -> {rec['newLineCount']} lines, sha256={rec['sha256']})"
        )
    if return_fold and receipts:
        touched = sorted(dict.fromkeys(r["file"] for r in receipts))
        folded = handle_fold({"workspaceRoot": str(root), "files": touched, "level": "context"})
        logs.append("[post-edit fold]\n" + folded["content"][0]["text"].rstrip())

    rendered_txt = ("\n".join(logs) + "\n") if logs else "# script executed (0 ops staged)\n"
    return {
        "content": [{"type": "text", "text": rendered_txt}],
        "structuredContent": {
            "mode": "script",
            "workspaceRoot": str(root),
            "actor": actor,
            "writesApplied": len(receipts),
            "receipts": receipts,
            "stepsExecuted": steps,
        },
    }


_MISSING = object()


def handle_batch(args: dict[str, Any]) -> dict[str, Any]:
    """Execute ordered read/query/atomic-write ops or a restricted script in one MCP call."""
    root, root_defaulted = resolve_root_info(args.get("workspaceRoot"))
    actor = str(args.get("actor") or "agent").strip() or "agent"
    ops_raw = args.get("ops")
    script_raw = args.get("script")
    return_fold = bool(args.get("returnFold", False))

    if script_raw is not None and ops_raw is not None:
        raise FoldToolError("Provide either ops or script to canvas_batch, not both")
    if script_raw is not None:
        return _eval_canvas_script(root, root_defaulted, actor, script_raw, return_fold)

    if not isinstance(ops_raw, list) or not (1 <= len(ops_raw) <= 32):
        raise FoldToolError("canvas_batch requires ops (1..32 objects) or script (restricted Python expression)")

    norm_ops: list[dict[str, Any]] = []
    write_ops: list[dict[str, Any]] = []
    for idx, raw_op in enumerate(ops_raw):
        if not isinstance(raw_op, dict):
            raise FoldToolError(f"Batch op #{idx + 1} must be an object")
        op = _normalize_tool_args(raw_op)
        kind = str(op.get("op") or "").strip().lower()
        if kind not in ("fold", "zoom", "grep", "ls", "read_near", "edit", "append"):
            raise FoldToolError(
                f"Batch op #{idx + 1} invalid op {kind!r}; expected fold|zoom|grep|ls|read_near|edit|append"
            )
        op["op"] = kind
        op.setdefault("workspaceRoot", str(root))
        op.setdefault("actor", actor)
        norm_ops.append(op)
        if kind in ("edit", "append"):
            write_ops.append(op)

    read_results: list[dict[str, Any]] = []
    text_chunks: list[str] = []
    writes_applied = False
    receipts: list[dict[str, Any]] = []
    write_idx = 0

    def _ensure_writes() -> None:
        nonlocal writes_applied, receipts
        if not writes_applied and write_ops:
            receipts = _apply_staged_writes(root, root_defaulted, actor, write_ops)
            writes_applied = True

    # Run read-before-write phases in order; execute all writes atomically on first write op
    for step_num, op in enumerate(norm_ops, 1):
        kind = op["op"]
        if kind in ("edit", "append"):
            _ensure_writes()
            rec = receipts[write_idx]
            write_idx += 1
            read_results.append({"step": step_num, **rec})
            text_chunks.append(
                f"[{step_num} {kind}] {rec['file']}#{rec['target']} "
                f"(lines {rec['replacedLines']} -> {rec['newLineCount']} lines, sha256={rec['sha256']})"
            )
        elif kind == "fold":
            res = handle_fold(op)
            sc = res["structuredContent"]
            read_results.append({"step": step_num, "op": "fold", "bytes": sc.get("bytes"), "activeClaims": sc.get("activeClaims", [])})
            text_chunks.append(f"[{step_num} fold]\n" + res["content"][0]["text"].rstrip())
        elif kind == "zoom":
            res = handle_zoom(op)
            sc = res["structuredContent"]
            read_results.append({"step": step_num, "op": "zoom", "targetMatched": sc.get("targetMatched"), "claimedBy": sc.get("claimedBy")})
            text_chunks.append(f"[{step_num} zoom]\n" + res["content"][0]["text"].rstrip())
        elif kind == "grep":
            res = _grep_workspace(
                root,
                str(op.get("pattern") or ""),
                files=op.get("files") or ([op["file"]] if isinstance(op.get("file"), str) else None),
                subdir=op.get("dir"),
                regex=bool(op.get("regex", False)),
                max_matches=int(op.get("maxMatches", 30)),
                defaulted=root_defaulted,
            )
            read_results.append({"step": step_num, "op": "grep", "count": res["count"], "matches": res["matches"]})
            text_chunks.append(f"[{step_num} grep {res['count']} hits]\n" + res["rendered"])
        elif kind == "ls":
            res = _ls_workspace(
                root,
                subdir=op.get("dir"),
                limit=int(op.get("limit", 50)),
                defaulted=root_defaulted,
            )
            read_results.append({"step": step_num, "op": "ls", "total": res["total"], "entries": res["entries"]})
            text_chunks.append(f"[{step_num} ls {res['total']} files]\n" + res["rendered"])
        elif kind == "read_near":
            res = _read_near(
                root,
                actor,
                file_arg=op.get("file"),
                line=op.get("line"),
                before_lines=int(op.get("beforeLines", 10)),
                after_lines=int(op.get("afterLines", 10)),
                defaulted=root_defaulted,
            )
            read_results.append({"step": step_num, "op": "read_near", **{k: v for k, v in res.items() if k != "rendered"}})
            text_chunks.append(f"[{step_num} read_near]\n" + res["rendered"])

    if return_fold and receipts:
        touched = sorted(dict.fromkeys(r["file"] for r in receipts))
        folded = handle_fold({"workspaceRoot": str(root), "files": touched, "level": "context"})
        text_chunks.append("[post-edit fold]\n" + folded["content"][0]["text"].rstrip())

    return {
        "content": [{"type": "text", "text": "\n".join(text_chunks) + "\n"}],
        "structuredContent": {
            "mode": "batch",
            "workspaceRoot": str(root),
            "actor": actor,
            "opCount": len(norm_ops),
            "writesApplied": len(receipts),
            "results": read_results,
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
                "isolated": {
                    "type": "boolean",
                    "default": False,
                    "description": "Collapse all non-opened sibling blocks into 1-line stubs so single-file views match standalone files.",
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
                "returnFold": {"type": "boolean", "default": False, "description": "Return re-folded file view after edit (default false keeps receipt compact)."},
                "edits": {
                    "type": "array",
                    "items": {"type": "object"},
                    "description": "Optional atomic multi-section edit list of {file, target, content|lines, actor?, keepClaim?}.",
                },
            },
            "anyOf": [
                {"required": ["edits"]},
                {"required": ["file", "target", "content"]},
                {"required": ["file", "target", "lines"]},
                {"required": ["target", "content"]},
                {"required": ["target", "lines"]},
            ],
            "additionalProperties": False,
        },
        "annotations": EDIT_ANNOTATIONS,
        "_meta": {"ui": {"resourceUri": APP_URI}},
    },
    {
        "name": "canvas_batch",
        "title": "Sub0Canvas Multi-Action Batch",
        "description": (
            "Execute ordered read/query/atomic-write ops in one turn (fold, zoom, grep, ls, read_near, edit, append). "
            "All writes validate AST syntax before committing and roll back cleanly on any error."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "workspaceRoot": {
                    "type": "string",
                    "description": "Absolute path to workspace root (ALWAYS pass explicitly).",
                },
                "actor": {"type": "string", "description": "Agent identifier for claim ownership and last_put cursor tracking."},
                "returnFold": {"type": "boolean", "default": False, "description": "Fold edited files after writes commit (default false)."},
                "script": {
                    "type": "string",
                    "description": "Optional restricted Python-AST expression/loop calling ls/grep/fold/zoom/edit/append/read_near atomically (mutually exclusive with ops).",
                },
                "ops": {
                    "type": "array",
                    "minItems": 1,
                    "maxItems": 32,
                    "items": {
                        "type": "object",
                        "properties": {
                            "op": {"type": "string", "enum": ["fold", "zoom", "grep", "ls", "read_near", "edit", "append"]},
                            "file": {"type": "string"},
                            "files": {"type": "array", "items": {"type": "string"}},
                            "dir": {"type": "string"},
                            "level": {"type": "string", "enum": list(LEVELS)},
                            "open": {"type": "array", "items": {"type": "string"}},
                            "reveal": {"type": "string"},
                            "target": {"type": "string"},
                            "pattern": {"type": "string"},
                            "regex": {"type": "boolean"},
                            "maxMatches": {"type": "integer"},
                            "limit": {"type": "integer"},
                            "line": {"type": "integer"},
                            "beforeLines": {"type": "integer"},
                            "afterLines": {"type": "integer"},
                            "position": {"type": "string", "enum": ["front", "back", "before", "after"]},
                            "ensureNewline": {"type": "boolean"},
                            "content": {"type": "string"},
                            "lines": {"type": "array", "items": {"type": "string"}},
                            "keepClaim": {"type": "boolean"},
                            "isolated": {"type": "boolean"},
                            "actor": {"type": "string"},
                        },
                        "required": ["op"],
                    },
                    "description": "Ordered list of operations to run (mutually exclusive with script).",
                },
            },
            "anyOf": [{"required": ["ops"]}, {"required": ["script"]}],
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
    appInfo: { name: "Sub0Canvas", version: "0.6.2" },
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
    "Ops": "ops",
    "Edits": "edits",
    "ReturnFold": "returnFold",
    "Pattern": "pattern",
    "Position": "position",
    "EnsureNewline": "ensureNewline",
    "BeforeLines": "beforeLines",
    "AfterLines": "afterLines",
    "Regex": "regex",
    "MaxMatches": "maxMatches",
    "Limit": "limit",
    "Line": "line",
    "Script": "script",
    "Isolated": "isolated",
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
            if name == "canvas_batch":
                return ok(handle_batch(arguments))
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
