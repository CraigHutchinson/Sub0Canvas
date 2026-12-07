import { spawn } from "node:child_process";
import { access, realpath, stat } from "node:fs/promises";
import { isAbsolute, relative, resolve, sep, win32 } from "node:path";
import { fileURLToPath } from "node:url";

const kMaxFilePathLength = 1024;
const kMaxFiles = 16;
const kMaxSourceBytes = 8 * 1024 * 1024;
const kDefaultLevel = "context";
const kDefaultBudget = 16_000;
const kLevels = ["line", "names", "context", "declarations", "full"];
const kRangePattern = "^[0-9]{1,7}-[0-9]{1,7}$";
const kMaxBudgetBytes = 64 * 1024;
const kMaxOutputBytes = 128 * 1024;
const kTimeoutMs = 30_000;

export const foldWorkspaceParameters = {
    type: "object",
    properties: {
        files: {
            type: "array",
            minItems: 1,
            maxItems: kMaxFiles,
            items: { type: "string" },
            description: "Workspace-relative source files in display order, up to 8 MiB total.",
        },
        level: {
            type: "string", enum: kLevels, default: kDefaultLevel,
            description: "Context shows signatures and headings.",
        },
        budget: {
            type: "integer", minimum: 0, maximum: kMaxBudgetBytes, default: kDefaultBudget,
            description: "Rendered source byte budget. A minimal fold can exceed a very small budget and reports its size.",
        },
        reveal: {
            type: "string", pattern: kRangePattern,
            description: "Positive line range in the first file, for example 12-24.",
        },
    },
    required: ["files"],
    additionalProperties: false,
};

export class FoldToolError extends Error {}

function isWithin(root, candidate) {
    const fromRoot = relative(root, candidate);
    return fromRoot !== "" && fromRoot !== ".." && !fromRoot.startsWith(`..${sep}`) && !isAbsolute(fromRoot);
}

async function resolveFile(root, file) {
    if (typeof file !== "string" || file.length === 0 || file.length > kMaxFilePathLength ||
        file.includes("\0") || isAbsolute(file) || win32.parse(file).root || file.split(/[\\/]/).includes("..")) {
        throw new FoldToolError("file must be a non-empty workspace-relative path");
    }

    let candidate;
    try {
        candidate = await realpath(resolve(root, file));
    } catch (error) {
        throw new FoldToolError(`Cannot resolve the workspace file (${error.code ?? "unknown error"}): ${file}`);
    }
    if (!isWithin(root, candidate)) {
        throw new FoldToolError("file must resolve to a file inside the workspace");
    }
    let details;
    try {
        details = await stat(candidate);
    } catch (error) {
        throw new FoldToolError(`Cannot inspect the workspace file (${error.code ?? "unknown error"}): ${file}`);
    }
    if (!details.isFile()) throw new FoldToolError("file must be a regular file");
    return { root, file: relative(root, candidate), bytes: details.size };
}

async function resolveRoot(workspaceRoot) {
    try {
        return await realpath(workspaceRoot);
    } catch (error) {
        throw new FoldToolError(`Cannot resolve the workspace root (${error.code ?? "unknown error"})`);
    }
}

export async function resolveWorkspaceFile(workspaceRoot, file) {
    return resolveFile(await resolveRoot(workspaceRoot), file);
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
                resolveResult(Buffer.concat(stdout).toString("utf8"));
            }
        });
    });
}

export async function foldWorkspaceFiles({ workspaceRoot, files, level = kDefaultLevel, budget = kDefaultBudget, reveal }) {
    if (!Array.isArray(files) || files.length === 0 || files.length > kMaxFiles) {
        throw new FoldToolError("files must contain between 1 and 16 workspace-relative paths");
    }
    if (!kLevels.includes(level)) {
        throw new FoldToolError("level must be line, names, context, declarations, or full");
    }
    if (!Number.isInteger(budget) || budget < 0 || budget > kMaxBudgetBytes) {
        throw new FoldToolError("budget must be an integer from 0 to 65536 bytes");
    }
    if (reveal !== undefined) {
        const range = typeof reveal === "string" && new RegExp(kRangePattern).test(reveal) ? reveal.split("-").map(Number) : null;
        if (!range || range[0] < 1 || range[0] > range[1]) {
            throw new FoldToolError("reveal must be an ordered positive source line range such as 12-24");
        }
    }

    const root = await resolveRoot(workspaceRoot);
    const resolvedFiles = [];
    let sourceBytes = 0;
    for (const file of files) {
        const resolvedFile = await resolveFile(root, file);
        sourceBytes += resolvedFile.bytes;
        if (sourceBytes > kMaxSourceBytes) throw new FoldToolError("Workspace inputs exceed 8 MiB; select fewer or smaller files");
        if (resolvedFiles.some((existing) => existing.file === resolvedFile.file)) {
            throw new FoldToolError("files must resolve to distinct workspace paths");
        }
        resolvedFiles.push(resolvedFile);
    }
    const executableName = process.platform === "win32" ? "sub0canvas.exe" : "sub0canvas";
    const executable = process.env.SUB0CANVAS_EXE
        ? resolve(process.env.SUB0CANVAS_EXE)
        : resolve(fileURLToPath(new URL("..", import.meta.url)), "build", "default", executableName);   // this checkout's build, not the workspace's
    try {
        await access(executable);
    } catch (error) {
        if (error.code === "ENOENT") {
            throw new FoldToolError("Sub0Canvas CLI is unavailable; build the sub0canvas_app target and set SUB0CANVAS_EXE for an external build");
        }
        throw new FoldToolError(`Cannot access the Sub0Canvas CLI: ${error.message}`);
    }

    const args = [
        "fold",
        "--root", root,
        "--workspace-budget", String(budget),
        "--format", "ranges",
        "--line-numbers", "all",
    ];
    if (reveal !== undefined) args.push("--reveal", reveal);
    for (const resolvedFile of resolvedFiles.slice(1)) args.push("--file", resolvedFile.file);
    args.push("--", resolvedFiles[0].file, level);
    return runFold(executable, root, args);
}
