#!/usr/bin/env python3
"""Sub0Canvas stdio MCP Server + MCP App viewer for Antigravity IDE.

Zero external dependencies (Python 3 stdlib only). Mirrors the workspace path
safety and fold-budget contract of tools/vscode-fold.mjs while exposing:
  - canvas_fold         (files or directory; ui://sub0canvas/viewer.html aux_pane + global)
  - canvas_zoom         (progressive symbol/heading/range zoom-in with typo hint)
  - canvas_edit_section (lock-safe, rebased, syntax-checked symbol/section or multi-edit)
  - canvas_batch        (ordered read and single-file write pipeline in one round-trip)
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
import stat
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
SERVER_VERSION = "0.6.4"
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
CLAIM_TTL_SEC = 60
LEVELS = ("line", "names", "context", "declarations", "full")
ZOOM_LEVELS = ("line", "names", "context", "declarations")
# MCP wording lives in antigravity/prompts/ (per-tool files plus common/
# partials, in the shape of Sub0Squad's registry/prompts/), loaded relative
# to this file so a copied plugin tree keeps working. A missing prompt file
# or section is a hard error: wording is part of the product, and a silent
# embedded fallback would be a second source of truth.
_PROMPTS_DIR = Path(__file__).resolve().parents[1] / "prompts"
_PROMPT_CACHE: dict[str, dict[str, str]] = {}
_PROMPT_VALUES = {
    "maxFiles": str(MAX_FILES),
    "defaultBudget": str(DEFAULT_BUDGET),
    "maxBudgetBytes": str(MAX_BUDGET_BYTES),
}


def _prompt_file(relative: str) -> Path:
    path = _PROMPTS_DIR / relative
    if not path.is_file():
        raise RuntimeError(f"missing MCP prompt file: {path} (the prompts/ tree must be installed beside bin/)")
    return path


def _render_prompt(text: str) -> str:
    def partial(match: re.Match[str]) -> str:
        return _prompt_file(match.group(1).strip() + ".md").read_text(encoding="utf-8").strip("\n")

    text = re.sub(r"\{\{>\s*([^}]+)\}\}", partial, text)
    for key, value in _PROMPT_VALUES.items():
        text = text.replace("{{" + key + "}}", value)
    return text


def _prompt_text(relative: str) -> str:
    return _render_prompt(_prompt_file(relative).read_text(encoding="utf-8").strip("\n"))


def _prompt_section(tool: str, section: str) -> str:
    relative = f"tools/{tool}.md"
    if relative not in _PROMPT_CACHE:
        sections: dict[str, str] = {}
        current = None
        for line in _prompt_file(relative).read_text(encoding="utf-8").splitlines():
            if line.startswith("## "):
                current = line[3:].strip()
                sections[current] = ""
            elif current is not None:
                sections[current] += line + "\n"
        _PROMPT_CACHE[relative] = {key: value.strip("\n") for key, value in sections.items()}
    try:
        return _render_prompt(_PROMPT_CACHE[relative][section])
    except KeyError:
        raise RuntimeError(f"missing section '## {section}' in MCP prompt file: {_PROMPTS_DIR / relative}") from None

SERVER_INSTRUCTIONS = _prompt_text("server-instructions.md")
LEVEL_DESCRIPTION = _prompt_text("common/level.md")
ZOOM_LEVEL_DESCRIPTION = _prompt_text("common/zoom-level.md")
RANGE_RE = re.compile(r"^[0-9]{1,7}-[0-9]{1,7}$")
WIN_ROOT_RE = re.compile(r"^[A-Za-z]:[\\/]|^\\\\")
_DOC_SUFFIXES = {".md", ".markdown", ".txt", ".rst"}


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
    server = Path(__file__).resolve()
    repo_root = server.parents[2]
    if server.parent.parent.name == "antigravity" and all((repo_root / marker).is_file() for marker in (
        "CMakeLists.txt", "CMakePresets.json", "app/fold_tool.cpp",
    )):
        for build in ("build/default", "out/build/default", "out/build/dev"):
            candidate = repo_root / build / exe_name
            if candidate.is_file() and os.access(candidate, os.X_OK):
                return candidate

    which = shutil.which(exe_name)
    if which:
        return Path(which).resolve()

    raise FoldToolError(
        "Sub0Canvas CLI is unavailable; build sub0canvas_app in Sub0Canvas "
        "or set SUB0CANVAS_EXE to the built binary."
    )


def resolve_root_info(workspace_root: str | None) -> tuple[Path, bool]:
    explicit = (workspace_root or "").strip()
    env_root = os.environ.get("SUB0CANVAS_WORKSPACE", "").strip()
    defaulted = not bool(explicit or env_root)
    raw = explicit or env_root or os.getcwd()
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
        if defaulted and is_abs:
            parent = candidate.parent if kind == "file" else candidate
            leaf = candidate.name if kind == "file" else "."
            raise FoldToolError(
                f"{kind} must resolve inside workspaceRoot ({root}, defaulted from CWD): {rel_path!r}. "
                f'Pass workspaceRoot="{parent}" and {kind}="{leaf}" (or set SUB0CANVAS_WORKSPACE).'
            )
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


def run_cli(exe: Path, cwd: Path, args: list[str], *, request: bytes | None = None) -> str:
    try:
        proc = subprocess.run(
            [str(exe), *args],
            cwd=str(cwd),
            stdin=subprocess.DEVNULL if request is None else None,
            input=request,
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


def _write_metadata(path: Path, data: Any) -> None:
    fd, temporary = tempfile.mkstemp(prefix="metadata-", dir=path.parent)
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as output:
            json.dump(data, output, indent=2)
        os.replace(temporary, path)
    finally:
        with contextlib.suppress(OSError):
            os.unlink(temporary)


def _claim_op(root: Path, fn: Any, view: _BatchView | None = None, *, read_only: bool = False) -> Any:
    if view is not None:
        return view.claim_op(fn)
    lock_dir = root / ".sub0canvas-lock"
    claims_path = lock_dir / "claims.json"
    if read_only and not claims_path.is_file():
        return fn([], time.time())[0]
    lock_dir.mkdir(parents=True, exist_ok=True)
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
                _write_metadata(claims_path, updated)
            return result


def _claims_for(root: Path, files: list[str] | None = None, view: _BatchView | None = None) -> list[dict[str, Any]]:
    def _read(active: list[dict[str, Any]], _now: float) -> tuple[list[dict[str, Any]], list[dict[str, Any]] | None]:
        out = [c for c in active if files is None or c.get("file") in files]
        return out, None
    return _claim_op(root, _read, view, read_only=True)


def _acquire_claim(root: Path, portable: str, target: str, actor: str, view: _BatchView | None = None) -> tuple[str | None, int]:
    def _acq(active: list[dict[str, Any]], now: float) -> tuple[tuple[str | None, int], list[dict[str, Any]] | None]:
        for c in active:
            if c.get("file") == portable and c.get("target") == target and c.get("actor") != actor:
                ttl = max(1, int(float(c["expiresAt"]) - now))
                return (str(c["actor"]), ttl), None
        kept = [c for c in active if not (c.get("file") == portable and c.get("target") == target)]
        kept.append({"file": portable, "target": target, "actor": actor, "expiresAt": now + CLAIM_TTL_SEC})
        return (None, 0), kept
    return _claim_op(root, _acq, view)


def _assert_no_foreign_claim(root: Path, portable: str, target: str, actor: str, view: _BatchView | None = None) -> None:
    def _chk(active: list[dict[str, Any]], now: float) -> tuple[tuple[str | None, int], None]:
        for c in active:
            if c.get("file") == portable and c.get("target") == target and c.get("actor") != actor:
                ttl = max(1, int(float(c["expiresAt"]) - now))
                return (str(c["actor"]), ttl), None
        return (None, 0), None
    holder, ttl = _claim_op(root, _chk, view)
    if holder is not None:
        raise FoldToolError(
            f"Section {portable}#{target} is currently claimed by actor '{holder}' "
            f"(expires in {ttl}s); wait or coordinate before editing."
        )


def _release_claim(root: Path, portable: str, target: str, actor: str, view: _BatchView | None = None) -> None:
    def _rel(active: list[dict[str, Any]], _now: float) -> tuple[None, list[dict[str, Any]]]:
        kept = [
            c for c in active
            if not (c.get("file") == portable and c.get("target") == target and c.get("actor") == actor)
        ]
        return None, kept if kept != active else None
    _claim_op(root, _rel, view)


def _cursor_op(root: Path, fn: Any, view: _BatchView | None = None, *, read_only: bool = False) -> Any:
    if view is not None:
        return view.cursor_op(fn)
    lock_dir = root / ".sub0canvas-lock"
    cursors_path = lock_dir / "cursors.json"
    if read_only and not cursors_path.is_file():
        return fn({}, time.time())[0]
    lock_dir.mkdir(parents=True, exist_ok=True)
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
                _write_metadata(cursors_path, updated)
            return res


def _record_last_put(root: Path, actor: str, portable: str, target: str, start_line: int, line_count: int, digest: str, view: _BatchView | None = None) -> None:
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
    _cursor_op(root, _put, view)


def _get_last_put(root: Path, actor: str, portable: str | None = None, view: _BatchView | None = None) -> dict[str, Any] | None:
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
    return _cursor_op(root, _get, view, read_only=True)


def _isolated_rows(portable: str, text: str, spans: list[tuple[int, int]], multi: bool):
    if multi:
        yield f"=== {portable} ===\n"
    lines = _display_lines(text)

    def gap(first: int, last: int) -> str:
        if first == last:
            return f"{first}| ... (1 line folded)\n"
        return f"{first}-{last}| ... ({last - first + 1} lines folded)\n"

    next_line = 1
    for first, last in sorted(spans):
        if first > next_line:
            yield gap(next_line, first - 1)
        for line_number in range(max(first, next_line), last + 1):
            yield f"{line_number:5d}| {lines[line_number - 1]}\n"
        next_line = max(next_line, last + 1)
    if next_line <= len(lines):
        yield gap(next_line, len(lines))


def _render_isolated_files(
    exe: Path, root: Path, root_defaulted: bool, files: list[str], targets: list[str],
    budget: int, view: _BatchView | None,
) -> tuple[str, bool]:
    targets_by_file: dict[str, list[str]] = {file: [] for file in files}
    for spec in targets:
        if "#" in spec:
            file, target = spec.split("#", 1)
            portable, _ = view.resolve_file(file.strip()) if view else resolve_file(root, file.strip(), root_defaulted)
            if portable not in targets_by_file:
                raise FoldToolError(f"isolated open target must name a selected file: {spec!r}")
        elif len(files) == 1:
            portable, target = files[0], spec
        else:
            raise FoldToolError(f"isolated open target must use FILE#TARGET: {spec!r}")
        if not target.strip():
            raise FoldToolError(f"isolated open target must name a section: {spec!r}")
        targets_by_file[portable].append(target.strip())

    sections = []
    remaining_source = MAX_SOURCE_BYTES
    for portable, names in targets_by_file.items():
        if view:
            source = view.bytes(portable)
        else:
            with (root / portable).open("rb") as stream:
                source = stream.read(remaining_source + 1)
        remaining_source -= len(source)
        if remaining_source < 0:
            raise FoldToolError("Workspace inputs exceed 8 MiB; select fewer or smaller files")
        try:
            text = source.decode("utf-8")
            spans = [_resolve_span_in_text(exe, root, portable, text, target) for target in dict.fromkeys(names)]
            if spans and Path(portable).suffix == ".py":
                # Keep the containing class header when an isolated view opens a method.
                headers = [(node.lineno, node.lineno) for node in ast.parse(text).body
                           if isinstance(node, ast.ClassDef) and node.end_lineno is not None
                           and any(node.lineno < first <= last <= node.end_lineno for first, last in spans)]
                spans.extend(headers)
                # What an edit may call is decided by the module's imports; they are a few lines and never private source.
                spans.extend((node.lineno, node.end_lineno) for node in ast.parse(text).body
                             if isinstance(node, (ast.Import, ast.ImportFrom)) and node.end_lineno is not None)
        except (UnicodeDecodeError, SyntaxError) as exc:
            raise FoldToolError(f"Cannot resolve isolated sections in {portable}: {exc}") from exc
        sections.append((portable, text, spans))

    def render(shown: list[list[tuple[int, int]]]) -> str:
        return "".join(row for (portable, text, _), spans in zip(sections, shown)
                       for row in _isolated_rows(portable, text, spans, len(files) > 1))

    # A section is shown whole or stays folded, never cut part-way: each is added, in file order, while the view still fits.
    shown: list[list[tuple[int, int]]] = [[] for _ in sections]
    rendered = render(shown)
    if len(rendered.encode("utf-8")) > budget:
        return "", True
    truncated = False
    for index, (_, _, spans) in enumerate(sections):
        for span in sorted(spans):
            trial = [list(kept) for kept in shown]
            trial[index].append(span)
            candidate = render(trial)
            if len(candidate.encode("utf-8")) > budget:
                truncated = True
                continue
            shown, rendered = trial, candidate
    return rendered, truncated


def _expand_wildcard_open_targets(
    exe: Path,
    root: Path,
    resolved_files: list[str],
    open_targets: list[str],
    view: _BatchView | None,
) -> list[str]:
    """Expand explicit `*#TARGET` open specs across all matching selected files."""
    if not any(spec.startswith("*#") for spec in open_targets):
        return list(open_targets)

    decoded: dict[str, str] = {}
    remaining = MAX_SOURCE_BYTES
    for portable in resolved_files:
        raw = view.bytes(portable) if view else (root / portable).read_bytes()
        remaining -= len(raw)
        if remaining < 0:
            raise FoldToolError("Workspace inputs exceed 8 MiB; select fewer or smaller files")
        try:
            decoded[portable] = raw.decode("utf-8")
        except UnicodeDecodeError as exc:
            raise FoldToolError(f"Cannot decode {portable} as UTF-8 for '*#' target match: {exc}") from exc

    expanded: list[str] = []
    seen_specs: set[str] = set()
    for spec in open_targets:
        if not spec.startswith("*#"):
            if spec not in seen_specs:
                seen_specs.add(spec)
                expanded.append(spec)
            continue
        target = spec[2:].strip()
        if not target:
            raise FoldToolError(f"wildcard open target must name a section: {spec!r}")
        matched = False
        for portable in resolved_files:
            try:
                _resolve_span_in_text(exe, root, portable, decoded[portable], target)
            except FoldToolError as exc:
                if "not found" in str(exc).lower():
                    continue
                raise
            concrete = f"{portable}#{target}"
            if concrete not in seen_specs:
                seen_specs.add(concrete)
                expanded.append(concrete)
            matched = True
        if not matched:
            raise FoldToolError(f"open target {spec!r} did not match any section in {resolved_files}")
    return expanded


def handle_fold(args: dict[str, Any], view: _BatchView | None = None) -> dict[str, Any]:
    root, root_defaulted = resolve_root_info(args.get("workspaceRoot"))
    files = args.get("files")
    dir_arg = args.get("dir")
    level = args.get("level", DEFAULT_LEVEL)
    budget = args.get("budget", DEFAULT_BUDGET)
    reveal = args.get("reveal")
    open_targets = args.get("open") or []
    isolated = args.get("isolated", False)
    actor = str(args.get("actor") or "").strip()

    if not isinstance(isolated, bool):
        raise FoldToolError("isolated must be a boolean")
    if isolated and (not files or dir_arg or not open_targets or reveal is not None):
        raise FoldToolError("isolated=true requires files and open targets, without dir or reveal")
    if isolated:
        level = DEFAULT_LEVEL  # an isolated view is a context view; refusing another level only costs the caller a request
    if files and dir_arg:
        raise FoldToolError("Provide either files or dir, not both")

    # Entrypoint launches call tools with {} (or workspaceRoot only) — return a helpful default view.
    # Reject non-empty calls with unknown/TitleCase keys (F12) instead of silently swallowing them.
    if not files and not dir_arg:
        extra_keys = sorted(k for k in args.keys() if k not in ("workspaceRoot", "level", "budget", "isolated"))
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
        claims = _claims_for(root, view=view)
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
        portable, size = view.resolve_file(f) if view else resolve_file(root, f, root_defaulted)
        total_bytes += len(view.bytes(portable)) if view else size
        if total_bytes > MAX_SOURCE_BYTES:
            raise FoldToolError("Workspace inputs exceed 8 MiB; select fewer or smaller files")
        if portable in seen:
            raise FoldToolError(f"files must resolve to distinct workspace paths: {portable}")
        seen.add(portable)
        resolved_files.append(portable)

    open_targets = _expand_wildcard_open_targets(exe, root, resolved_files, open_targets, view)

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
        rendered, truncated = _render_isolated_files(exe, root, root_defaulted, resolved_files, open_targets, budget, view)
        isolation = {"isolated": True, "truncated": truncated}
    else:
        rendered = view.fold(exe, cli_args, files=resolved_files) if view else run_cli(exe, root, cli_args)
        isolation = {}
    out_bytes = len(rendered.encode("utf-8"))
    approx_tok = out_bytes // 4
    targets_label = ", ".join(resolved_files)
    has_code_file = any(Path(p).suffix.lower() not in _DOC_SUFFIXES for p in resolved_files)
    if actor and open_targets and not isolation.get("truncated") and "(nothing is named " not in rendered:
        for spec in open_targets:
            if "#" in spec:
                spec_file, spec_target = spec.split("#", 1)
                if spec_file.strip() and spec_target.strip():
                    try:
                        p_file, _ = view.resolve_file(spec_file.strip()) if view else resolve_file(root, spec_file.strip(), root_defaulted)
                        if len(resolved_files) > 1 and has_code_file and Path(p_file).suffix.lower() in _DOC_SUFFIXES:
                            continue
                        _acquire_claim(root, p_file, spec_target.strip(), actor, view)
                    except FoldToolError:
                        pass
    claims = _claims_for(root, resolved_files, view)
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
            **isolation,
        },
    }


def handle_zoom(args: dict[str, Any], view: _BatchView | None = None) -> dict[str, Any]:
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
                }, view
            )["structuredContent"]["rendered"]
            hint = f"\nAvailable sections/symbols in {file_arg}:\n{outline.strip()}"
        except FoldToolError:
            pass
        raise FoldToolError(
            "Provide either target (symbol/heading) or reveal (FIRST-LAST line range)." + hint
        )

    portable, _ = view.resolve_file(file_arg) if view else resolve_file(root, file_arg, root_defaulted)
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

    result = handle_fold(fold_args, view)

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
                }, view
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
                holder, ttl = _acquire_claim(root, portable, str(target), actor, view)
                if holder is not None:
                    notice = f"# notice: {portable}#{target} currently claimed by '{holder}' (expires in {ttl}s)\n"
                    result["content"][0]["text"] = notice + result["content"][0]["text"]
                    result["structuredContent"]["claimedBy"] = holder
                else:
                    result["structuredContent"]["claimedBy"] = actor
    return result


def handle_grep(args: dict[str, Any]) -> dict[str, Any]:
    root, root_defaulted = resolve_root_info(args.get("workspaceRoot"))
    files = args.get("files")
    if files is not None and not (isinstance(files, list) and all(isinstance(f, str) for f in files)):
        raise FoldToolError("files must be an array of strings")
    result = _grep_workspace(root, args.get("pattern"), files=files, subdir=args.get("dir"), regex=bool(args.get("regex", False)),
                             max_matches=args.get("maxMatches", 30), defaulted=root_defaulted)
    return {"content": [{"type": "text", "text": result["rendered"]}], "structuredContent": {"mode": "grep", "workspaceRoot": str(root), **result}}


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


def _python_symbols(text: str):
    for node in ast.parse(text).body:
        if isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef)):
            yield node.name, node
            if isinstance(node, ast.ClassDef):
                for member in node.body:
                    if isinstance(member, (ast.FunctionDef, ast.AsyncFunctionDef)):
                        yield f"{node.name}.{member.name}", member


def _definition_lines(node: ast.FunctionDef | ast.AsyncFunctionDef | ast.ClassDef) -> tuple[int, int]:
    start = node.decorator_list[0].lineno if node.decorator_list else node.lineno
    return start, node.end_lineno or node.lineno


def _find_python_symbol_span(text: str, target: str) -> tuple[int, int]:
    symbols = list(_python_symbols(text))
    matches = [(name, node) for name, node in symbols if name == target]
    if not matches and "." not in target:
        matches = [(name, node) for name, node in symbols if name.endswith("." + target)]
    if not matches:
        available = ", ".join(name for name, _ in symbols)
        raise FoldToolError(f"Symbol {target!r} not found. Available Python symbols: {available or '(none)'}")
    if len(matches) != 1:
        raise FoldToolError(f"Ambiguous Python symbol {target!r}: {', '.join(name for name, _ in matches)}")
    _, node = matches[0]
    first, last = _definition_lines(node)
    lines = text.split("\n")
    if node.decorator_list and not lines[first - 1].lstrip(" \t").startswith("@"):
        raise FoldToolError(f"Cannot verify the first decorator line for Python symbol {target!r}")
    # CPython reports UTF-8 byte offsets. Preserve trailing comments on a shared closing line.
    if node.end_col_offset is None or lines[last - 1].encode("utf-8")[node.end_col_offset:].strip(b" \t\r"):
        raise FoldToolError(f"Cannot verify that Python symbol {target!r} occupies complete source lines")
    return first, last


def _enclosing_symbol_for_line(path: Path, text: str, lineno: int, cache: dict[str, Any]) -> str | None:
    key = str(path)
    if path.suffix == ".py":
        if key not in cache:
            try:
                spans = [(name, _definition_lines(node)) for name, node in _python_symbols(text)]
                cache[key] = sorted(spans, key=lambda kv: kv[1][1] - kv[1][0])
            except SyntaxError:
                cache[key] = []
        for sym, (s, e) in cache[key]:
            if s <= lineno <= e:
                return sym
        return None
    if path.suffix in (".md", ".markdown"):
        if key not in cache:
            headings: list[tuple[int, str]] = []
            for idx, ln in enumerate(_display_lines(text), 1):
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
            if name.startswith(".s0c-edit-"):
                continue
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


class _BatchView:
    """Keep the request's source and advisory metadata private until publication."""

    def __init__(self, root: Path, defaulted: bool) -> None:
        self.root = root
        self.defaulted = defaulted
        self.resolved_files: dict[str, str] = {}
        self.original: dict[str, bytes] = {}
        self.staged: dict[str, bytes] = {}
        self.scans: list[tuple[str | None, list[str] | None, list[str]]] = []
        self.claims: list[dict[str, Any]] | None = None
        self.claims_changed = False
        self.cursors: dict[str, Any] | None = None
        self.claim_calls: list[tuple[Any, float, Any]] = []
        self.cursor_calls: list[tuple[Any, float, Any]] = []
        self.cursors_changed = False

    def resolve_file(self, path: str) -> tuple[str, int]:
        portable, size = resolve_file(self.root, path, self.defaulted)
        if self.resolved_files.setdefault(path, portable) != portable:
            raise FoldToolError(f"{path} resolved to a different file during batch; retry")
        return portable, size

    def bytes(self, portable: str) -> bytes:
        if portable in self.staged:
            return self.staged[portable]
        if portable not in self.original:
            canonical, _ = self.resolve_file(portable)
            if canonical != portable:
                return self.bytes(canonical)
            self.original[portable] = (self.root / portable).read_bytes()
        return self.original[portable]

    def text(self, portable: str, errors: str = "strict") -> str:
        return self.bytes(portable).decode("utf-8", errors=errors)

    def scan(self, subdir: str | None = None, files: list[str] | None = None) -> list[str]:
        paths = _iter_workspace_files(self.root, subdir=subdir, files=files, defaulted=self.defaulted)
        self.scans.append((subdir, files, paths))
        return paths

    def fold(self, exe: Path, cli_args: list[str], *, files: list[str]) -> str:
        with tempfile.TemporaryDirectory(prefix="s0c-batch-fold-") as temp:
            shadow = Path(temp)
            for portable in files:
                path = shadow / portable
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(self.bytes(portable))
            args = cli_args.copy()
            args[args.index("--root") + 1] = str(shadow)
            return run_cli(exe, shadow, args)

    def claim_op(self, fn: Any) -> Any:
        if self.claims is None:
            self.claims = _claims_for(self.root)
        now = time.time()
        result, updated = fn(self.claims, now)
        self.claim_calls.append((fn, now, result))
        if updated is not None:
            self.claims = updated
            self.claims_changed = True
        return result

    def cursor_op(self, fn: Any) -> Any:
        if self.cursors is None:
            self.cursors = _cursor_op(self.root, lambda data, _now: (data, None), read_only=True)
        now = time.time()
        result, updated = fn(self.cursors, now)
        self.cursor_calls.append((fn, now, result))
        if updated is not None:
            self.cursors = updated
            self.cursors_changed = True
        return result

    def revalidate(self) -> None:
        for requested, expected in self.resolved_files.items():
            actual, _ = resolve_file(self.root, requested, self.defaulted)
            if actual != expected:
                raise FoldToolError(f"{requested} resolved to a different file during batch; retry")
        for subdir, files, expected in self.scans:
            current = _iter_workspace_files(self.root, subdir=subdir, files=files, defaulted=self.defaulted)
            if current != expected:
                raise FoldToolError("Workspace file list changed during batch; retry")
        for portable, original in self.original.items():
            canonical, _ = resolve_file(self.root, portable, self.defaulted)
            if canonical != portable or (self.root / portable).read_bytes() != original:
                raise FoldToolError(f"{portable} changed during batch; retry")

    def publish(self, replace_file: Any) -> list[str]:
        warnings = []
        source_published = False

        def replay(state: Any, calls: list[tuple[Any, float, Any]], label: str) -> Any:
            changes = None
            for fn, staged_at, expected in calls:
                result, updated = fn(state, staged_at)
                if result != expected:
                    raise FoldToolError(f"{label} changed during batch; retry")
                if updated is not None:
                    state = changes = updated
            return changes

        def with_cursors(data: dict[str, Any], _now: float) -> tuple[None, dict[str, Any] | None]:
            nonlocal source_published
            changes = replay(data, self.cursor_calls, "Last-put cursors")
            source_published = replace_file()
            return None, changes

        def with_claims(active: list[dict[str, Any]], _now: float) -> tuple[None, list[dict[str, Any]] | None]:
            changes = replay(active, self.claim_calls, "Section claims")
            try:
                if self.cursor_calls:
                    _cursor_op(self.root, with_cursors)
                else:
                    with_cursors({}, 0)
            except Exception as exc:
                if not source_published:
                    raise
                warnings.append(f"Worktree file committed, but last-put cursors could not be updated: {exc}")
            return None, changes

        try:
            if self.claim_calls:
                _claim_op(self.root, with_claims)
            else:
                with_claims([], 0)
        except Exception as exc:
            if not source_published:
                raise
            warnings.append(f"Worktree file committed, but section claims could not be updated: {exc}")
        return warnings


def _ls_workspace(root: Path, subdir: str | None = None, limit: int = 50, defaulted: bool = False, view: _BatchView | None = None) -> dict[str, Any]:
    if not isinstance(limit, int) or isinstance(limit, bool) or not (1 <= limit <= 200):
        raise FoldToolError("limit must be an integer between 1 and 200")
    files = view.scan(subdir=subdir) if view else _iter_workspace_files(root, subdir=subdir, defaulted=defaulted)
    claims = _claims_for(root, view=view)
    claims_by_file: dict[str, list[dict[str, Any]]] = {}
    for c in claims:
        claims_by_file.setdefault(str(c.get("file", "")), []).append(c)

    entries: list[dict[str, Any]] = []
    lines_out: list[str] = []
    for portable in files[:limit]:
        p = root / portable
        try:
            text = view.text(portable, errors="replace") if view else p.read_text(encoding="utf-8", errors="replace")
            n_lines = len(_lf_lines(text))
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


_REGEX_HINT = re.compile(r"\||\\[bdswBDSW.]|\^|\$|\.\*|\[[^\]]+\]|\(\?")


def _grep_workspace(
    root: Path,
    pattern: str,
    files: list[str] | None = None,
    subdir: str | None = None,
    regex: bool = False,
    max_matches: int = 30,
    defaulted: bool = False,
    view: _BatchView | None = None,
    _literal_only: bool = False,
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
    elif not _literal_only and _REGEX_HINT.search(pattern):
        # Callers often write alternation or anchors without regex=true; a literal search for that text finds nothing.
        literal = _grep_workspace(root, pattern, files, subdir, False, max_matches, defaulted, view, _literal_only=True)
        if literal["count"]:
            return literal
        try:
            as_regex = _grep_workspace(root, pattern, files, subdir, True, max_matches, defaulted, view)
        except FoldToolError:
            return literal
        if as_regex["count"]:
            as_regex["rendered"] = "(no literal match; matched as a regex)\n" + as_regex["rendered"]
            return as_regex
        return literal

    scan_files = view.scan(subdir, files) if view else _iter_workspace_files(root, subdir=subdir, files=files, defaulted=defaulted)
    matches: list[dict[str, Any]] = []
    lines_out: list[str] = []
    sym_cache: dict[str, Any] = {}
    truncated = False

    for portable in scan_files:
        p = root / portable
        try:
            text = view.text(portable) if view else p.read_text(encoding="utf-8")
        except (OSError, UnicodeDecodeError):
            continue
        for lineno, line_txt in enumerate(_display_lines(text), 1):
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
    view: _BatchView | None = None,
) -> dict[str, Any]:
    if not isinstance(before_lines, int) or isinstance(before_lines, bool) or before_lines < 0 or before_lines > 200:
        raise FoldToolError("beforeLines must be an integer between 0 and 200")
    if not isinstance(after_lines, int) or isinstance(after_lines, bool) or after_lines < 0 or after_lines > 200:
        raise FoldToolError("afterLines must be an integer between 0 and 200")

    anchor_src = "line"
    if isinstance(file_arg, str) and file_arg.strip():
        portable, _ = view.resolve_file(file_arg.strip()) if view else resolve_file(root, file_arg.strip(), defaulted)
    else:
        cursor = _get_last_put(root, actor, view=view)
        if not cursor:
            raise FoldToolError(f"No last_put cursor recorded for actor '{actor}'; pass file/line or edit first.")
        portable = str(cursor["file"])

    if line is None:
        cursor = _get_last_put(root, actor, portable, view)
        if not cursor:
            raise FoldToolError(f"No last_put cursor recorded for actor '{actor}' on {portable}; pass explicit line.")
        anchor = int(cursor["line"])
        anchor_src = "last_put"
    else:
        if not isinstance(line, int) or isinstance(line, bool) or line < 1:
            raise FoldToolError("line must be a positive integer")
        anchor = line

    text = view.text(portable, errors="replace") if view else (root / portable).read_text(encoding="utf-8", errors="replace")
    lines = _display_lines(text)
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


_LEADING_IDENTIFIER = re.compile(r"[`*_ ]*([A-Za-z_][\w.:/-]*)")


def _leading_identifier(name: str) -> str:
    match = _LEADING_IDENTIFIER.match(name)
    return match.group(1) if match else ""


def _find_cli_section_span(exe: Path, root: Path, portable: str, text: str, target: str) -> tuple[int, int]:
    if len(text.encode("utf-8")) > 256 * 1024:
        raise FoldToolError("Native section resolution accepts up to 256 KiB of source per file")
    request = {"path": portable, "text": text, "level": "line", "structure": True}
    response = run_cli(exe, root, ["fold", "--request"], request=json.dumps(request, ensure_ascii=False).encode("utf-8"))
    try:
        document = json.loads(response)
        structure = document["structure"]
        scopes = structure["scopes"]
        if document["path"] != portable or structure["partial"] or not isinstance(scopes, list):
            raise ValueError
        address = target.replace("::", "/") if structure["language"] in ("c", "cpp") else target
        matches = [scope for scope in scopes if scope["target"] == address]
        if not matches:
            matches = [scope for scope in scopes if scope["name"] == target or scope["target"].endswith("/" + address)]
        if not matches:
            # A heading may carry a signature or markup ("name(args)", "`name`"); accept its leading identifier.
            matches = [scope for scope in scopes if _leading_identifier(scope["name"]) == target]
        if not matches:
            raise FoldToolError(f"Target {target!r} not found in {portable}")
        if len(matches) != 1:
            names = ", ".join(scope["target"] for scope in matches)
            raise FoldToolError(f"Ambiguous target {target!r} in {portable}: {names}")
        chosen = matches[0]
        if chosen.get("wholeLines") is not True:
            raise FoldToolError(f"Cannot verify that {portable}#{target} occupies complete source lines")
        first, last = chosen["first"], chosen["last"]
        line_count = text.count("\n") + int(bool(text) and not text.endswith("\n"))
        if type(first) is not int or type(last) is not int or not 1 <= first <= last <= line_count:
            raise ValueError
        return first, last
    except (KeyError, TypeError, ValueError, AttributeError) as exc:
        raise FoldToolError(f"CLI returned incomplete or invalid section structure for {portable}") from exc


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
    current_text: str,
    target: str,
) -> tuple[int, int]:
    if Path(portable).suffix == ".py":
        if "\r" in current_text.replace("\r\n", ""):
            raise FoldToolError("Python section resolution requires LF or CRLF line endings")
        return _find_python_symbol_span(current_text, target)
    return _find_cli_section_span(exe, root, portable, current_text, target)


def _lf_lines(text: str) -> list[str]:
    parts = text.split("\n")
    return [part + "\n" for part in parts[:-1]] + ([parts[-1]] if parts[-1] else [])


def _display_lines(text: str) -> list[str]:
    return [line.removesuffix("\r\n") if line.endswith("\r\n") else line.removesuffix("\n") for line in _lf_lines(text)]


def _splice_lines(lines: list[str], start: int, stop: int, content: str, ensure_newline: bool) -> str:
    separator = "\r\n" if any(line.endswith("\r\n") for line in lines) and all(
        not line.endswith("\n") or line.endswith("\r\n") for line in lines
    ) else "\n"
    prefix = "".join(lines[:start])
    suffix = "".join(lines[stop:])
    if prefix and not prefix.endswith("\n"):
        prefix += separator
    if not content.endswith("\n") and (suffix or ensure_newline or (lines and lines[-1].endswith("\n"))):
        content += separator
    return prefix + content + suffix


_ESCAPED_TRIPLE = '\\"' * 3


def _recover_docstring(text: str, start: int, content: str, lines: list[str], stop: int, ensure_newline: bool) -> str:
    """Recover a pair of transport-escaped delimiters only on the reported Python docstring line."""
    try:
        ast.parse(text)
        return text
    except SyntaxError as exc:
        lineno = exc.lineno
    inserted = _lf_lines(content)
    if lineno is None or not start < lineno <= start + len(inserted):
        return text
    offset = lineno - start - 1
    line = inserted[offset]
    stripped = line.strip()
    if stripped.count(_ESCAPED_TRIPLE) != 2 or not (stripped.startswith(_ESCAPED_TRIPLE) and stripped.endswith(_ESCAPED_TRIPLE)):
        return text
    inserted[offset] = line.replace(_ESCAPED_TRIPLE, '"' * 3)
    candidate = _splice_lines(lines, start, stop, "".join(inserted), ensure_newline)
    try:
        tree = ast.parse(candidate)
    except SyntaxError:
        return text
    owners = (ast.Module, ast.ClassDef, ast.FunctionDef, ast.AsyncFunctionDef)
    for node in ast.walk(tree):
        if isinstance(node, owners) and ast.get_docstring(node, clean=False) is not None and node.body[0].lineno == lineno:
            return candidate
    return text


def _normalize_write(view: _BatchView, actor: str, raw_op: dict[str, Any]) -> dict[str, Any]:
    root, root_defaulted = view.root, view.defaulted
    if not isinstance(raw_op, dict):
        raise FoldToolError("Write op must be an object")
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
    portable, _ = view.resolve_file(file_arg.strip())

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
    return {
        "op": op_kind,
        "portable": portable,
        "target": target_str,
        "position": pos,
        "content": content,
        "keepClaim": keep_claim,
        "ensureNewline": ensure_nl,
        "actor": op_actor,
    }


def _stage_write(view: _BatchView, step: dict[str, Any]) -> dict[str, Any]:
    root = view.root
    portable = step["portable"]
    target = step["target"]
    if target:
        _assert_no_foreign_claim(root, portable, target, step["actor"], view)
    current = view.text(portable)
    lines = _lf_lines(current)
    content = step["content"]
    position = step["position"]

    if step["op"] == "edit" or position in ("before", "after"):
        first, last = _resolve_span_in_text(find_executable(), root, portable, current, target)

    if step["op"] == "edit":
        first_line = lines[first - 1]
        indent = first_line[:len(first_line) - len(first_line.lstrip(" \t"))]
        first_payload = next((line for line in _lf_lines(content) if line.strip()), "")
        if indent and first_payload and not first_payload[:1].isspace():
            content = "".join(indent + line if line.strip() else line for line in _lf_lines(textwrap.dedent(content)))
        start, stop = first - 1, last
        label = f"{first}-{last}"
    else:
        if position == "front":
            start = 0
        elif position == "back":
            start = len(lines)
        elif position == "before":
            start = first - 1
        else:
            start = last
        stop = start
        label = "0-0" if position == "front" else f"{start + 1}-{start + 1}"

    new_text = _splice_lines(lines, start, stop, content, step["ensureNewline"])
    if portable.endswith(".py") and _ESCAPED_TRIPLE in content:
        new_text = _recover_docstring(new_text, start, content, lines, stop, step["ensureNewline"])
    new_bytes = new_text.encode("utf-8")
    view.staged[portable] = new_bytes
    digest = hashlib.sha256(new_bytes).hexdigest()[:12]
    line_count = len(_lf_lines(content))
    receipt = {
        "op": step["op"], "file": portable, "target": target or position,
        "actor": step["actor"], "keepClaim": step["keepClaim"],
        "replacedLines": label, "anchorLine": start + 1, "newLineCount": line_count, "sha256": digest,
    }
    if new_text != current:
        _record_last_put(root, step["actor"], portable, target or position, start + 1, line_count, digest, view)
    if target and not step["keepClaim"]:
        _release_claim(root, portable, target, step["actor"], view)
    return receipt


def _lock_name(portable: str) -> str:
    """The lock file of one workspace path: readable, and by digest where the escaped path would pass a file system's name limit."""
    escaped = portable.replace("%", "%25").replace("/", "%2F")
    if len(escaped.encode("utf-8")) > 200:
        escaped = "sha256-" + hashlib.sha256(portable.encode("utf-8")).hexdigest()
    return f"{escaped}.lock"


@contextlib.contextmanager
def _write_locks(root: Path, files_needed: set[str]):
    lock_dir = root / ".sub0canvas-lock" / "files"
    if files_needed:
        lock_dir.mkdir(parents=True, exist_ok=True)

    with contextlib.ExitStack() as stack:
        for portable in sorted(files_needed):
            lock_path = lock_dir / _lock_name(portable)
            lfh = stack.enter_context(open(lock_path, "a+", encoding="utf-8"))
            stack.enter_context(_exclusive_file_lock(lfh))
        yield


def _publish_writes(view: _BatchView) -> list[str]:
    root = view.root
    changed = []
    for portable, data in sorted(view.staged.items()):
        if portable.endswith(".py"):
            try:
                ast.parse(data.decode("utf-8"))
            except SyntaxError as exc:
                raise FoldToolError(
                    f"SyntaxError in replacement for {portable} (line {exc.lineno}): {exc.msg}; file unchanged"
                ) from exc
        if data != view.original[portable]:
            changed.append(portable)

    if len(changed) > 1:
        raise FoldToolError("Batch would change multiple worktree files; submit a separate batch for each file")

    if not changed and not view.claims_changed and not view.cursors_changed:
        return []

    def replace_file() -> bool:
        view.revalidate()
        if not changed:
            return False
        os.replace(temp_path, target_path)
        return True

    if not changed:
        return view.publish(replace_file)
    portable = changed[0]
    target_path = root / portable
    fd, temp_path = tempfile.mkstemp(prefix=".s0c-edit-", dir=target_path.parent)
    try:
        with os.fdopen(fd, "wb") as output:
            output.write(view.staged[portable])
            output.flush()
            os.fsync(output.fileno())
        os.chmod(temp_path, stat.S_IMODE(target_path.stat().st_mode))
        return view.publish(replace_file)
    finally:
        with contextlib.suppress(OSError):
            os.unlink(temp_path)


def _apply_staged_writes(
    root: Path,
    root_defaulted: bool,
    actor: str,
    write_ops: list[dict[str, Any]],
    *,
    view: _BatchView | None = None,
    before_step: Any = None,
    after_staging: Any = None,
) -> tuple[list[dict[str, Any]], list[str]]:
    """Stage the request, then replace at most one raw-worktree file."""
    if view is None:
        view = _BatchView(root, root_defaulted)
    normalized = [_normalize_write(view, actor, op) for op in write_ops]
    files = {step["portable"] for step in normalized}
    receipts = []
    with _write_locks(root, files):
        for portable in files:
            view.bytes(portable)
        for index, step in enumerate(normalized):
            if before_step is not None:
                before_step(index, receipts)
            receipts.append(_stage_write(view, step))
        if after_staging is not None:
            after_staging(receipts)
        return receipts, _publish_writes(view)


def _eval_canvas_script(root: Path, root_defaulted: bool, actor: str, script: str, return_fold: bool) -> dict[str, Any]:
    from canvas_script import CanvasScriptError, evaluate_script

    view = _BatchView(root, root_defaulted)
    receipts: list[dict[str, Any]] = []
    logs: list[str] = []
    log_bytes = 0
    directory_folded = False

    def log(message: str) -> None:
        nonlocal log_bytes
        log_bytes += len(message.encode("utf-8")) + 1
        if log_bytes > MAX_OUTPUT_BYTES:
            raise FoldToolError("Script output exceeded 128 KiB")
        logs.append(message)

    def stage(op: dict[str, Any]) -> None:
        if directory_folded:
            raise FoldToolError("Scripts containing writes require explicit files for fold")
        step = _normalize_write(view, actor, op)
        receipt = _stage_write(view, step)
        receipts.append(receipt)
        log(f"[script {receipt['op']}] {receipt['file']}#{receipt['target']} "
            f"(lines {receipt['replacedLines']} -> {receipt['newLineCount']} lines, sha256={receipt['sha256']})")

    def _fn_ls(dir: str | None = None, limit: int = 50) -> list[dict[str, Any]]:
        res = _ls_workspace(root, subdir=dir, limit=limit, defaulted=root_defaulted, view=view)
        log(f"[ls {res['total']} files]\n{res['rendered']}")
        return list(res["entries"])

    def _fn_grep(
        pattern: str,
        files: list[str] | None = None,
        dir: str | None = None,
        regex: bool = False,
        maxMatches: int = 30,
    ) -> list[dict[str, Any]]:
        if regex:
            raise FoldToolError("Script grep accepts literal patterns only")
        res = _grep_workspace(root, pattern, files=files, subdir=dir, regex=False, max_matches=maxMatches, defaulted=root_defaulted, view=view)
        log(f"[grep {res['count']} hits]\n{res['rendered']}")
        return list(res["matches"])

    def _fn_fold(
        files: list[str] | None = None,
        dir: str | None = None,
        open: list[str] | None = None,
        level: str = DEFAULT_LEVEL,
        budget: int = DEFAULT_BUDGET,
        isolated: bool = False,
    ) -> str:
        nonlocal directory_folded
        if dir:
            if receipts:
                raise FoldToolError("Scripts containing writes require explicit files for fold")
            directory_folded = True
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
            }, view
        )
        log(res["content"][0]["text"].rstrip())
        return str(res["structuredContent"]["rendered"])

    def _fn_zoom(file: str, target: str | None = None, reveal: str | None = None, level: str = DEFAULT_LEVEL) -> str:
        res = handle_zoom({"workspaceRoot": str(root), "file": file, "target": target, "reveal": reveal, "level": level, "actor": actor}, view)
        log(res["content"][0]["text"].rstrip())
        return str(res["structuredContent"]["rendered"])

    def _fn_read_near(file: str | None = None, line: int | None = None, beforeLines: int = 10, afterLines: int = 10) -> str:
        res = _read_near(root, actor, file_arg=file, line=line, before_lines=beforeLines, after_lines=afterLines, defaulted=root_defaulted, view=view)
        log(res["rendered"])
        return str(res["rendered"])

    def _fn_edit(
        file: str,
        target: str,
        content: str | None = None,
        lines: list[str] | None = None,
        keepClaim: bool = False,
    ) -> dict[str, Any]:
        op = {"op": "edit", "file": file, "target": target, "content": content, "lines": lines, "keepClaim": keepClaim, "actor": actor}
        stage(op)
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
        stage(op)
        return {"staged": True, "op": "append", "file": file, "position": position}

    def _fn_print(*parts: Any) -> None:
        log(" ".join(str(p) for p in parts))

    operations = {
        "ls": _fn_ls, "grep": _fn_grep, "fold": _fn_fold, "zoom": _fn_zoom,
        "read_near": _fn_read_near, "edit": _fn_edit, "append": _fn_append, "print": _fn_print,
    }
    try:
        steps = evaluate_script(script, operations)
    except (CanvasScriptError, TypeError, ValueError, IndexError, KeyError, ArithmeticError) as exc:
        raise FoldToolError(f"Invalid canvas script: {exc}") from exc

    if return_fold and receipts:
        folded = handle_fold({"workspaceRoot": str(root), "files": sorted(view.staged), "level": "context"}, view)
        log("[post-edit fold]\n" + folded["content"][0]["text"].rstrip())

    # Script control flow discovers write targets dynamically. Lock the final set in a stable order
    # and verify every input observed by the script before publishing its one changed file.
    with _write_locks(root, set(view.staged)):
        warnings = _publish_writes(view)
    rendered = "\n".join(logs + warnings) if logs or warnings else "# script executed (0 ops staged)"
    return {
        "content": [{"type": "text", "text": rendered + "\n"}],
        "structuredContent": {
            "mode": "script", "workspaceRoot": str(root), "actor": actor,
            "writesApplied": len(receipts), "receipts": receipts, "stepsExecuted": steps, "warnings": warnings,
        },
    }


def handle_edit_section(args: dict[str, Any]) -> dict[str, Any]:
    root, root_defaulted = resolve_root_info(args.get("workspaceRoot"))
    actor = str(args.get("actor") or "agent").strip() or "agent"
    return_fold = bool(args.get("returnFold", False))
    edits_arg = args.get("edits")
    view = _BatchView(root, root_defaulted)
    rendered = ""
    fold_text = ""

    def render_final(receipts: list[dict[str, Any]]) -> None:
        nonlocal rendered, fold_text
        if return_fold:
            files = sorted({receipt["file"] for receipt in receipts})
            folded = handle_fold({"workspaceRoot": str(root), "files": files, "level": "context"}, view)
            rendered = folded["structuredContent"]["rendered"]
            fold_text = folded["content"][0]["text"]

    if edits_arg is not None:
        if not isinstance(edits_arg, list) or not edits_arg:
            raise FoldToolError("edits must be a non-empty array of {file, target, content|lines} objects")
        write_ops = [{"op": "edit", **dict(item)} if isinstance(item, dict) else item for item in edits_arg]
        receipts, warnings = _apply_staged_writes(root, root_defaulted, actor, write_ops, view=view, after_staging=render_final)
        touched_files = sorted(dict.fromkeys(r["file"] for r in receipts))
        header_lines = [
            f"# edited {r['file']}#{r['target']} (lines {r['replacedLines']} -> {r['newLineCount']} lines, sha256={r['sha256']}, actor={r['actor']})"
            for r in receipts
        ]
        text_body = "\n".join(header_lines + warnings) + "\n" + fold_text
        return {
            "content": [{"type": "text", "text": text_body}],
            "structuredContent": {
                "mode": "edit",
                "workspaceRoot": str(root),
                "files": touched_files,
                "edits": receipts,
                "warnings": warnings,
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
    receipts, warnings = _apply_staged_writes(root, root_defaulted, actor, [single_op], view=view, after_staging=render_final)
    rec = receipts[0]
    portable = rec["file"]
    head = (
        f"# edited {portable}#{rec['target']} (lines {rec['replacedLines']} -> "
        f"{rec['newLineCount']} lines, sha256={rec['sha256']}, actor={actor})\n"
    )
    if warnings:
        head += "\n".join(warnings) + "\n"
    text_body = head + fold_text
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
            "warnings": warnings,
            "rendered": rendered,
        },
    }


def handle_batch(args: dict[str, Any]) -> dict[str, Any]:
    """Execute ordered reads and stage edits before publishing one worktree file."""
    root, root_defaulted = resolve_root_info(args.get("workspaceRoot"))
    actor = str(args.get("actor") or "agent").strip() or "agent"
    ops_raw = args.get("ops")
    return_fold = bool(args.get("returnFold", False))

    if "script" in args:
        if "ops" in args:
            raise FoldToolError("Provide either ops or script to canvas_batch, not both")
        return _eval_canvas_script(root, root_defaulted, actor, args["script"], return_fold)

    if not isinstance(ops_raw, list) or not (1 <= len(ops_raw) <= 32):
        raise FoldToolError("canvas_batch requires ops (array of 1 to 32 operation objects)")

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
        if "workspaceRoot" in op and resolve_root(op["workspaceRoot"]) != root:
            raise FoldToolError(f"Batch op #{idx + 1} must use the batch workspaceRoot")
        op["workspaceRoot"] = str(root)
        op.setdefault("actor", actor)
        norm_ops.append(op)
        if kind in ("edit", "append"):
            write_ops.append(op)

    if write_ops and any(op["op"] == "fold" and op.get("dir") for op in norm_ops):
        raise FoldToolError("Batches containing writes require explicit files for fold")

    read_results: list[dict[str, Any]] = []
    text_chunks: list[str] = []
    view = _BatchView(root, root_defaulted)
    pending = iter(enumerate(norm_ops, 1))

    def render_read(step_num: int, op: dict[str, Any]) -> None:
        kind = op["op"]
        read_actor = str(op["actor"]).strip() or actor
        if kind == "fold":
            res = handle_fold(op, view)
            sc = res["structuredContent"]
            read_results.append({"step": step_num, "op": "fold", "bytes": sc.get("bytes"), "activeClaims": sc.get("activeClaims", [])})
            text_chunks.append(f"[{step_num} fold]\n" + res["content"][0]["text"].rstrip())
        elif kind == "zoom":
            res = handle_zoom(op, view)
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
                view=view,
            )
            read_results.append({"step": step_num, "op": "grep", "count": res["count"], "matches": res["matches"]})
            text_chunks.append(f"[{step_num} grep {res['count']} hits]\n" + res["rendered"])
        elif kind == "ls":
            res = _ls_workspace(
                root,
                subdir=op.get("dir"),
                limit=int(op.get("limit", 50)),
                defaulted=root_defaulted,
                view=view,
            )
            read_results.append({"step": step_num, "op": "ls", "total": res["total"], "entries": res["entries"]})
            text_chunks.append(f"[{step_num} ls {res['total']} files]\n" + res["rendered"])
        elif kind == "read_near":
            res = _read_near(
                root,
                read_actor,
                file_arg=op.get("file"),
                line=op.get("line"),
                before_lines=int(op.get("beforeLines", 10)),
                after_lines=int(op.get("afterLines", 10)),
                defaulted=root_defaulted,
                view=view,
            )
            read_results.append({"step": step_num, "op": "read_near", **{k: v for k, v in res.items() if k != "rendered"}})
            text_chunks.append(f"[{step_num} read_near]\n" + res["rendered"])

    step_numbers: list[int] = []

    def render_write(step_number: int, receipt: dict[str, Any]) -> None:
        kind = receipt["op"]
        read_results.append({"step": step_number, **receipt})
        text_chunks.append(
            f"[{step_number} {kind}] {receipt['file']}#{receipt['target']} "
            f"(lines {receipt['replacedLines']} -> {receipt['newLineCount']} lines, sha256={receipt['sha256']})"
        )

    def before_step(index: int, receipts: list[dict[str, Any]]) -> None:
        if index:
            render_write(step_numbers[-1], receipts[-1])
        for step_number, op in pending:
            if op["op"] in ("edit", "append"):
                step_numbers.append(step_number)
                break
            render_read(step_number, op)

    def after_staging(receipts: list[dict[str, Any]]) -> None:
        if receipts:
            render_write(step_numbers[-1], receipts[-1])
        for step_number, op in pending:
            render_read(step_number, op)
        if return_fold and receipts:
            touched = sorted({receipt["file"] for receipt in receipts})
            folded = handle_fold({"workspaceRoot": str(root), "files": touched, "level": "context"}, view)
            text_chunks.append("[post-edit fold]\n" + folded["content"][0]["text"].rstrip())

    receipts, warnings = _apply_staged_writes(
        root, root_defaulted, actor, write_ops, view=view, before_step=before_step, after_staging=after_staging
    )
    text_chunks.extend(warnings)

    return {
        "content": [{"type": "text", "text": "\n".join(text_chunks) + "\n"}],
        "structuredContent": {
            "mode": "batch",
            "workspaceRoot": str(root),
            "actor": actor,
            "opCount": len(norm_ops),
            "writesApplied": len(receipts),
            "warnings": warnings,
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
    "destructiveHint": True,
    "idempotentHint": False,
    "openWorldHint": False,
}
CLAIM_ANNOTATIONS = {**EDIT_ANNOTATIONS, "destructiveHint": False}

TOOLS = [
    {
        "name": "canvas_fold",
        "title": "Sub0Canvas Fold",
        "description": (
            _prompt_section("canvas_fold", "description")
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "workspaceRoot": {"type": "string", "description": _prompt_section("canvas_fold", "param:workspaceRoot")},
                "files": {"type": "array", "minItems": 1, "maxItems": MAX_FILES, "items": {"type": "string"}, "description": _prompt_section("canvas_fold", "param:files")},
                "dir": {"type": "string", "description": _prompt_section("canvas_fold", "param:dir")},
                "level": {"type": "string", "enum": list(LEVELS), "default": DEFAULT_LEVEL, "description": _prompt_section("canvas_fold", "param:level")},
                "budget": {"type": "integer", "minimum": 0, "maximum": MAX_BUDGET_BYTES, "default": DEFAULT_BUDGET, "description": _prompt_section("canvas_fold", "param:budget")},
                "reveal": {"type": "string", "pattern": RANGE_RE.pattern, "description": _prompt_section("canvas_fold", "param:reveal")},
                "open": {"type": "array", "items": {"type": "string"}, "description": _prompt_section("canvas_fold", "param:open")},
                "isolated": {"type": "boolean", "default": False, "description": _prompt_section("canvas_fold", "param:isolated")},
                "actor": {"type": "string", "description": _prompt_section("canvas_fold", "param:actor")},
            },
            "additionalProperties": False,
        },
        "annotations": CLAIM_ANNOTATIONS,  # actor/open can create or refresh claims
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
        "description": _prompt_section("canvas_zoom", "description"),
        "inputSchema": {
            "type": "object",
            "properties": {
                "workspaceRoot": {"type": "string", "description": _prompt_section("canvas_zoom", "param:workspaceRoot")},
                "file": {"type": "string", "description": _prompt_section("canvas_zoom", "param:file")},
                "target": {"type": "string", "description": _prompt_section("canvas_zoom", "param:target")},
                "reveal": {"type": "string", "pattern": RANGE_RE.pattern, "description": _prompt_section("canvas_zoom", "param:reveal")},
                "level": {"type": "string", "enum": list(ZOOM_LEVELS), "default": DEFAULT_LEVEL},
                "budget": {"type": "integer", "minimum": 0, "maximum": MAX_BUDGET_BYTES, "default": DEFAULT_BUDGET},
                "actor": {"type": "string", "description": _prompt_section("canvas_zoom", "param:actor")},
            },
            "required": ["file"],
            "anyOf": [{"required": ["target"]}, {"required": ["reveal"]}],
            "additionalProperties": False,
        },
        "annotations": CLAIM_ANNOTATIONS,  # actor/target can create or refresh a claim
        "_meta": {"ui": {"resourceUri": APP_URI}},
    },
    {
        "name": "canvas_grep",
        "title": "Sub0Canvas Grep",
        "description": _prompt_section("canvas_grep", "description"),
        "inputSchema": {
            "type": "object",
            "properties": {
                "workspaceRoot": {"type": "string", "description": _prompt_section("canvas_grep", "param:workspaceRoot")},
                "pattern": {"type": "string", "description": _prompt_section("canvas_grep", "param:pattern")},
                "regex": {"type": "boolean", "default": False, "description": _prompt_section("canvas_grep", "param:regex")},
                "files": {"type": "array", "items": {"type": "string"}, "description": _prompt_section("canvas_grep", "param:files")},
                "dir": {"type": "string", "description": _prompt_section("canvas_grep", "param:dir")},
                "maxMatches": {"type": "integer", "minimum": 1, "maximum": 200, "default": 30},
            },
            "required": ["pattern"],
            "additionalProperties": False,
        },
        "annotations": READ_ONLY_ANNOTATIONS,
    },
    {
        "name": "canvas_info",
        "title": "Sub0Canvas Info",
        "description": _prompt_section("canvas_info", "description"),
        "inputSchema": {
            "type": "object",
            "properties": {"workspaceRoot": {"type": "string", "description": _prompt_section("canvas_info", "param:workspaceRoot")}},
            "additionalProperties": False,
        },
        "annotations": READ_ONLY_ANNOTATIONS,
    },
    {
        "name": "canvas_edit_section",
        "title": "Sub0Canvas Edit Section",
        "description": _prompt_section("canvas_edit_section", "description"),
        "inputSchema": {
            "type": "object",
            "properties": {
                "workspaceRoot": {"type": "string", "description": _prompt_section("canvas_edit_section", "param:workspaceRoot")},
                "file": {"type": "string", "description": _prompt_section("canvas_edit_section", "param:file")},
                "target": {"type": "string", "description": _prompt_section("canvas_edit_section", "param:target")},
                "content": {"type": "string", "description": _prompt_section("canvas_edit_section", "param:content")},
                "lines": {"type": "array", "items": {"type": "string"}, "minItems": 1, "description": _prompt_section("canvas_edit_section", "param:lines")},
                "actor": {"type": "string", "description": _prompt_section("canvas_edit_section", "param:actor")},
                "keepClaim": {"type": "boolean", "default": False, "description": _prompt_section("canvas_edit_section", "param:keepClaim")},
                "returnFold": {"type": "boolean", "default": False, "description": _prompt_section("canvas_edit_section", "param:returnFold")},
                "edits": {"type": "array", "items": {"type": "object"}, "description": _prompt_section("canvas_edit_section", "param:edits")},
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
            _prompt_section("canvas_batch", "description")
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "workspaceRoot": {"type": "string", "description": _prompt_section("canvas_batch", "param:workspaceRoot")},
                "actor": {"type": "string", "description": _prompt_section("canvas_batch", "param:actor")},
                "returnFold": {"type": "boolean", "default": False, "description": _prompt_section("canvas_batch", "param:returnFold")},
                "script": {"type": "string", "description": _prompt_section("canvas_batch", "param:script")},
                "ops": {
                    "type": "array",
                    "minItems": 1,
                    "maxItems": 32,
                    "items": {
                        "type": "object",
                        "properties": {"op": {"type": "string", "enum": ["fold", "zoom", "grep", "ls", "read_near", "edit", "append"]}},
                        "required": ["op"],
                    },
                    "description": _prompt_section("canvas_batch", "param:ops"),
                },
            },
            "oneOf": [{"required": ["ops"]}, {"required": ["script"]}],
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
    <input id="file" placeholder="file or dir (e.g. docs/CLI.md)" style="flex:1;min-width:200px" />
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
    appInfo: { name: "Sub0Canvas", version: "0.6.4" },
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
    "Isolated": "isolated",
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
    "Script": "script",
    "Pattern": "pattern",
    "Position": "position",
    "EnsureNewline": "ensureNewline",
    "BeforeLines": "beforeLines",
    "AfterLines": "afterLines",
    "Regex": "regex",
    "MaxMatches": "maxMatches",
    "Limit": "limit",
    "Line": "line",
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


def compact_tool_result(result: dict[str, Any], *, mode: str = "1") -> dict[str, Any]:
    """Remove duplicate rendered text (mode='1') or all structuredContent (mode='text')."""
    content = result.get("content", [])
    has_text = isinstance(content, list) and any(
        isinstance(item, dict) and item.get("type") == "text" and isinstance(item.get("text"), str)
        for item in content
    )
    if mode == "text":
        return {key: value for key, value in result.items() if key != "structuredContent"} if has_text else result
    structured = result.get("structuredContent")
    rendered = structured.get("rendered") if isinstance(structured, dict) else None
    if isinstance(rendered, str) and any(
        isinstance(item, dict) and item.get("type") == "text" and rendered in item.get("text", "")
        for item in content
    ):
        return {
            **result,
            "structuredContent": {key: value for key, value in structured.items() if key != "rendered"},
        }
    return result


TOOL_SETS = {
    "core": ("canvas_fold", "canvas_edit_section"),
    "default": ("canvas_fold", "canvas_zoom", "canvas_edit_section", "canvas_grep"),
    "all": tuple(t["name"] for t in TOOLS),
}


def enabled_tools() -> list[dict[str, Any]]:
    """Tools offered to the model, selected by SUB0CANVAS_MCP_TOOLS (core, default, all, or a comma list).

    Every offered schema is resent with each model request, so a smaller set is a direct token saving for tasks that
    only fold and edit; calls to a tool that is not offered still work.
    """
    choice = os.environ.get("SUB0CANVAS_MCP_TOOLS", "").strip().lower() or "default"
    names = TOOL_SETS.get(choice) or tuple(part.strip() for part in choice.split(","))
    return [tool for tool in TOOLS if tool["name"] in names]


# Clients that read only the text of a tool result: structuredContent is pure overhead for them.
TEXT_ONLY_CLIENTS = ("claude-code", "codex")
_CLIENT_COMPACT = [""]
_SESSION_ACTOR = [""]


def dispatch(msg: dict[str, Any]) -> dict[str, Any] | None:
    method = msg.get("method")
    req_id = msg.get("id")
    params = msg.get("params") or {}

    if method == "notifications/initialized":
        return None

    def ok(result: Any) -> dict[str, Any]:
        compact_mode = os.environ.get("SUB0CANVAS_MCP_COMPACT_RESPONSES", "").strip().lower() or _CLIENT_COMPACT[0]
        if method == "tools/call" and compact_mode in ("1", "text"):
            result = compact_tool_result(result, mode=compact_mode)
        return {"jsonrpc": "2.0", "id": req_id, "result": result}

    def err(code: int, message: str) -> dict[str, Any]:
        return {"jsonrpc": "2.0", "id": req_id, "error": {"code": code, "message": message}}

    if method == "initialize":
        requested = params.get("protocolVersion") if isinstance(params, dict) else None
        if not isinstance(requested, str) or not requested.strip():
            return err(-32602, "initialize requires a nonempty protocolVersion string")
        client = str(((params.get("clientInfo") or {}) if isinstance(params, dict) else {}).get("name") or "").lower()
        _CLIENT_COMPACT[0] = "text" if client.startswith(TEXT_ONLY_CLIENTS) else ""
        return ok(
            {
                "protocolVersion": PROTOCOL_VERSION,
                "capabilities": {"tools": {}, "resources": {}},
                "serverInfo": {"name": SERVER_NAME, "version": SERVER_VERSION},
                "instructions": SERVER_INSTRUCTIONS,
            }
        )
    if method == "ping":
        return ok({})
    if method == "tools/list":
        return ok({"tools": enabled_tools()})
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
        if isinstance(arguments, dict) and name in ("canvas_fold", "canvas_zoom", "canvas_edit_section", "canvas_batch"):
            # One server process serves one client session, so an omitted actor is the session's last named actor;
            # without this a worker's own claim blocks its own edit.
            if str(arguments.get("actor") or "").strip():
                _SESSION_ACTOR[0] = str(arguments["actor"]).strip()
            elif _SESSION_ACTOR[0]:
                arguments = {**arguments, "actor": _SESSION_ACTOR[0]}
        try:
            if name == "canvas_fold":
                return ok(handle_fold(arguments))
            if name == "canvas_zoom":
                return ok(handle_zoom(arguments))
            if name == "canvas_grep":
                return ok(handle_grep(arguments))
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
