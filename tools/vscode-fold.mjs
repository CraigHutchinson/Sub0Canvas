import { spawn } from "node:child_process";
import { access, realpath } from "node:fs/promises";
import { isAbsolute, relative, resolve, sep, win32 } from "node:path";

const kMaxFilePathLength = 1024;
const kMaxFiles = 16;
const kMaxBudgetBytes = 64 * 1024;
const kMaxOutputBytes = 128 * 1024;
const kTimeoutMs = 30_000;

export class FoldToolError extends Error {}

function isWithin(root, candidate) {
    const fromRoot = relative(root, candidate);
    return fromRoot !== "" && fromRoot !== ".." && !fromRoot.startsWith(`..${sep}`) && !isAbsolute(fromRoot);
}

export async function resolveWorkspaceFile(workspaceRoot, file) {
    if (typeof file !== "string" || file.length === 0 || file.length > kMaxFilePathLength ||
        file.includes("\0") || isAbsolute(file) || win32.isAbsolute(file)) {
        throw new FoldToolError("file must be a non-empty workspace-relative path");
    }

    let root;
    let candidate;
    try {
        root = await realpath(workspaceRoot);
        candidate = await realpath(resolve(root, file));
    } catch (error) {
        throw new FoldToolError(`Cannot resolve the workspace file: ${error.message}`);
    }
    if (!isWithin(root, candidate)) {
        throw new FoldToolError("file must resolve to a file inside the workspace");
    }
    return { root, file: relative(root, candidate) };
}

function runFold(executable, root, args) {
    return new Promise((resolveResult, rejectResult) => {
        const child = spawn(executable, args, {
            cwd: root,
            windowsHide: true,
            stdio: ["ignore", "pipe", "pipe"],
        });
        const stdout = [];
        const stderr = [];
        let outputBytes = 0;
        let errorBytes = 0;
        let outputExceeded = false;
        let timedOut = false;
        const timeout = setTimeout(() => {
            timedOut = true;
            child.kill();
        }, kTimeoutMs);

        child.stdout.on("data", (chunk) => {
            outputBytes += chunk.length;
            if (outputBytes > kMaxOutputBytes) {
                outputExceeded = true;
                child.kill();
            } else {
                stdout.push(chunk);
            }
        });
        child.stderr.on("data", (chunk) => {
            if (errorBytes < 4096) {
                const kept = chunk.subarray(0, 4096 - errorBytes);
                stderr.push(kept);
                errorBytes += kept.length;
            }
        });
        child.on("error", (error) => {
            clearTimeout(timeout);
            rejectResult(new FoldToolError(`Cannot start the Sub0Canvas CLI: ${error.message}`));
        });
        child.on("close", (code) => {
            clearTimeout(timeout);
            if (outputExceeded) {
                rejectResult(new FoldToolError("Fold output exceeded 128 KiB; choose a lower detail level or budget"));
            } else if (timedOut) {
                rejectResult(new FoldToolError("Sub0Canvas fold exceeded its 30-second time limit"));
            } else if (code !== 0) {
                const details = Buffer.concat(stderr).toString("utf8").trim();
                rejectResult(new FoldToolError(details || `Sub0Canvas fold exited with code ${code}`));
            } else {
                resolveResult(Buffer.concat(stdout).toString("utf8").trimEnd());
            }
        });
    });
}

export async function foldWorkspaceFiles({ workspaceRoot, files, level = "context", budget = 16_000, reveal }) {
    if (!Array.isArray(files) || files.length === 0 || files.length > kMaxFiles) {
        throw new FoldToolError("files must contain between 1 and 16 workspace-relative paths");
    }
    if (!["line", "names", "context", "declarations", "full"].includes(level)) {
        throw new FoldToolError("level must be line, names, context, declarations, or full");
    }
    if (!Number.isInteger(budget) || budget < 0 || budget > kMaxBudgetBytes) {
        throw new FoldToolError("budget must be an integer from 0 to 65536 bytes");
    }
    if (reveal !== undefined) {
        const range = typeof reveal === "string" ? /^(\d{1,7})-(\d{1,7})$/.exec(reveal) : null;
        if (!range || Number(range[1]) > Number(range[2])) {
            throw new FoldToolError("reveal must be an ordered source line range such as 12-24");
        }
    }

    const resolvedFiles = [];
    for (const file of files) {
        const resolvedFile = await resolveWorkspaceFile(workspaceRoot, file);
        if (resolvedFiles.some((existing) => existing.file === resolvedFile.file)) {
            throw new FoldToolError("files must resolve to distinct workspace paths");
        }
        resolvedFiles.push(resolvedFile);
    }
    const root = resolvedFiles[0].root;
    const executableName = process.platform === "win32" ? "sub0canvas.exe" : "sub0canvas";
    const executable = resolve(root, "build", "default", executableName);
    try {
        await access(executable);
    } catch (error) {
        if (error.code === "ENOENT") {
            throw new FoldToolError("Sub0Canvas CLI is not built at build/default; build the sub0canvas_app target first");
        }
        throw new FoldToolError(`Cannot access the Sub0Canvas CLI: ${error.message}`);
    }

    const args = [
        "fold", resolvedFiles[0].file, level,
        "--root", root,
        "--workspace-budget", String(budget),
        "--format", "ranges",
        "--line-numbers", "all",
    ];
    if (reveal !== undefined) args.push("--reveal", reveal);
    for (const resolvedFile of resolvedFiles.slice(1)) args.push("--file", resolvedFile.file);
    return runFold(executable, root, args);
}
