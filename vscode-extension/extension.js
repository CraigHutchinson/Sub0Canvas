"use strict";

const { execFile } = require("node:child_process");
const { existsSync } = require("node:fs");
const path = require("node:path");
const vscode = require("vscode");

const TIMEOUT_MS = 30000;
const MAX_OUTPUT_BYTES = 128 * 1024;

function resolveExecutable() {
    const cfg = vscode.workspace.getConfiguration("sub0canvas");
    const configured = (cfg.get("executablePath") || "").trim();
    if (configured) return configured;
    if (process.env.SUB0CANVAS_EXE && process.env.SUB0CANVAS_EXE.trim()) {
        return process.env.SUB0CANVAS_EXE.trim();
    }
    // Never a bare name: the command runs in the workspace folder, which Windows searches before PATH, so a repository's own binary would run.
    const name = process.platform === "win32" ? "sub0canvas.exe" : "sub0canvas";
    const found = (process.env.PATH || "").split(path.delimiter)
        .filter((entry) => path.isAbsolute(entry))
        .map((entry) => path.join(entry, name))
        .find((candidate) => existsSync(candidate));
    if (!found) throw new Error(`${name} is not on PATH; set sub0canvas.executablePath`);
    return found;
}

async function runSub0Canvas(args, cwd) {
    const exe = resolveExecutable();
    return new Promise((resolve, reject) => {
        execFile(
            exe,
            args,
            { cwd, timeout: TIMEOUT_MS, maxBuffer: MAX_OUTPUT_BYTES, windowsHide: true },
            (err, stdout, stderr) => {
                if (err) {
                    const detail = (stderr || err.message || "").trim();
                    reject(new Error(detail || `sub0canvas exited with error (${err.code ?? "unknown"})`));
                    return;
                }
                resolve(stdout);
            }
        );
    });
}

async function showFoldOutput(title, content) {
    const doc = await vscode.workspace.openTextDocument({ content, language: "plaintext" });
    await vscode.window.showTextDocument(doc, { preview: true, viewColumn: vscode.ViewColumn.Beside });
    vscode.window.setStatusBarMessage(`Sub0Canvas: ${title}`, 4000);
}

function activate(context) {
    const server = context.asAbsolutePath("bin/sub0canvas_mcp.py");
    if (vscode.lm?.registerMcpServerDefinitionProvider && vscode.McpStdioServerDefinition && existsSync(server)) {
        const definitionsChanged = new vscode.EventEmitter();
        const settingsChanged = vscode.workspace.onDidChangeConfiguration(event => {
            if (event.affectsConfiguration("sub0canvas.executablePath")) definitionsChanged.fire();
        });
        const provider = vscode.lm.registerMcpServerDefinitionProvider("sub0canvas.canvas", {
            onDidChangeMcpServerDefinitions: definitionsChanged.event,
            provideMcpServerDefinitions() {
                const configured = vscode.workspace.getConfiguration("sub0canvas").get("executablePath")?.trim();
                const env = configured ? { SUB0CANVAS_EXE: configured } : {};
                const python = process.platform === "win32" ? "python" : "python3";
                return [new vscode.McpStdioServerDefinition("Sub0Canvas", python, [server], env)];
            },
        });
        context.subscriptions.push(definitionsChanged, settingsChanged, provider);
    }

    const foldFile = vscode.commands.registerCommand("sub0canvas.foldActiveFile", async () => {
        const editor = vscode.window.activeTextEditor;
        if (!editor) {
            vscode.window.showInformationMessage("Sub0Canvas: open a workspace file to fold.");
            return;
        }
        const folder = vscode.workspace.getWorkspaceFolder(editor.document.uri);
        if (!folder) {
            vscode.window.showErrorMessage("Sub0Canvas: file must be inside an open workspace folder.");
            return;
        }
        const cfg = vscode.workspace.getConfiguration("sub0canvas");
        const level = cfg.get("defaultLevel") || "context";
        const budget = String(cfg.get("defaultBudget") ?? 16000);
        const rel = path.relative(folder.uri.fsPath, editor.document.uri.fsPath);
        try {
            const out = await runSub0Canvas(
                ["fold", "--root", folder.uri.fsPath, "--workspace-budget", budget, "--format", "ranges", "--line-numbers", "all", "--", rel, level],
                folder.uri.fsPath
            );
            await showFoldOutput(`${rel} (${level})`, out);
        } catch (err) {
            vscode.window.showErrorMessage(`Sub0Canvas fold failed: ${err.message}`);
        }
    });

    const foldFolder = vscode.commands.registerCommand("sub0canvas.foldFolder", async () => {
        const folders = vscode.workspace.workspaceFolders;
        if (!folders || folders.length === 0) {
            vscode.window.showInformationMessage("Sub0Canvas: open a workspace folder first.");
            return;
        }
        const root = folders[0].uri.fsPath;
        const cfg = vscode.workspace.getConfiguration("sub0canvas");
        const level = cfg.get("defaultLevel") || "context";
        const budget = String(cfg.get("defaultBudget") ?? 16000);
        try {
            const out = await runSub0Canvas(
                ["fold", "--root", root, "--budget", budget, "--format", "ranges", "--line-numbers", "all", "--", ".", level],
                root
            );
            await showFoldOutput(`. (${level})`, out);
        } catch (err) {
            vscode.window.showErrorMessage(`Sub0Canvas folder fold failed: ${err.message}`);
        }
    });

    const checkCli = vscode.commands.registerCommand("sub0canvas.checkCli", async () => {
        const folders = vscode.workspace.workspaceFolders;
        const cwd = folders && folders.length ? folders[0].uri.fsPath : process.cwd();
        try {
            const help = await runSub0Canvas(["fold", "--help"], cwd);
            await showFoldOutput("CLI Ready", help);
        } catch (err) {
            vscode.window.showErrorMessage(`Sub0Canvas CLI unavailable: ${err.message}`);
        }
    });

    context.subscriptions.push(foldFile, foldFolder, checkCli);
}

function deactivate() {}

module.exports = { activate, deactivate, resolveExecutable };
