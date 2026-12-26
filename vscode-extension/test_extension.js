"use strict";

const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const { test } = require("node:test");
const vm = require("node:vm");
const manifest = require("./package.json");

function activate({ supportsMcp, bundled }) {
    const server = path.join(__dirname, "bin", "sub0canvas_mcp.py");
    const commands = [];
    const providers = new Map();
    let configured = " /path with spaces/sub0canvas ";
    let configurationChanged;
    const vscode = { commands: { registerCommand(id) { commands.push(id); } } };
    vscode.workspace = {
        getConfiguration: () => ({ get: () => configured }),
        onDidChangeConfiguration(listener) { configurationChanged = listener; },
    };
    if (supportsMcp) {
        vscode.EventEmitter = class {
            event = listener => { this.listener = listener; };
            fire() { this.listener?.(); }
        };
        vscode.lm = { registerMcpServerDefinitionProvider: (id, provider) => providers.set(id, provider) };
        vscode.McpStdioServerDefinition = class {
            constructor(label, command, args, env) {
                Object.assign(this, { label, command, args, env });
            }
        };
    }
    const module = { exports: {} };
    vm.runInNewContext(fs.readFileSync(path.join(__dirname, "extension.js"), "utf8"), {
        module, process,
        require: id => {
            if (id === "vscode") return vscode;
            if (id === "node:fs") return { existsSync: file => bundled && file === server };
            return require(id);
        },
    });
    module.exports.activate({ subscriptions: [], asAbsolutePath: file => path.join(__dirname, file) });
    assert.deepEqual(commands.sort(), manifest.contributes.commands.map(command => command.command).sort());
    return {
        server, providers,
        changeSetting(key, value) {
            configured = value;
            configurationChanged({ affectsConfiguration: setting => setting === key });
        },
    };
}

test("bundled server launches through the declared MCP provider", () => {
    const { server, providers } = activate({ supportsMcp: true, bundled: true });
    const [{ id, label }] = manifest.contributes.mcpServerDefinitionProviders;
    assert.ok(manifest.activationEvents.includes(`onMcpCollection:${id}`));
    const [definition] = providers.get(id).provideMcpServerDefinitions();
    assert.equal(definition.label, label);
    assert.equal(definition.command, process.platform === "win32" ? "python" : "python3");
    assert.equal(definition.args[0], server);
    assert.equal(definition.env.SUB0CANVAS_EXE, "/path with spaces/sub0canvas");
});

test("editor commands register without an MCP API or bundled runtime", () => {
    assert.equal(activate({ supportsMcp: false, bundled: true }).providers.size, 0);
    assert.equal(activate({ supportsMcp: true, bundled: false }).providers.size, 0);
});

test("executable changes refresh MCP definitions", () => {
    const { providers, changeSetting } = activate({ supportsMcp: true, bundled: true });
    const provider = providers.get("sub0canvas.canvas");
    let updates = 0;
    provider.onDidChangeMcpServerDefinitions(() => { updates += 1; });
    changeSetting("sub0canvas.defaultLevel", "context");
    assert.equal(updates, 0);
    changeSetting("sub0canvas.executablePath", "/other/sub0canvas");
    assert.equal(updates, 1);
    assert.equal(provider.provideMcpServerDefinitions()[0].env.SUB0CANVAS_EXE, "/other/sub0canvas");
    changeSetting("sub0canvas.executablePath", "");
    assert.equal(updates, 2);
    assert.equal(provider.provideMcpServerDefinitions()[0].env.SUB0CANVAS_EXE, undefined);
});

test("the command is never a bare name, which Windows would look for in the workspace first", () => {
    const resolveWith = (PATH, present) => {
        const module = { exports: {} };
        vm.runInNewContext(fs.readFileSync(path.join(__dirname, "extension.js"), "utf8"), {
            module, process: { env: { PATH }, platform: "linux" },
            require: id => id === "vscode" ? { workspace: { getConfiguration: () => ({ get: () => "" }) } }
                : id === "node:fs" ? { existsSync: file => file === present } : require(id),
        });
        return module.exports.resolveExecutable();
    };
    const tools = path.resolve("tools");
    assert.equal(resolveWith(["", ".", tools].join(path.delimiter), path.join(tools, "sub0canvas")), path.join(tools, "sub0canvas"));
    assert.throws(() => resolveWith(["", "."].join(path.delimiter), "sub0canvas"), /^Error: sub0canvas is not on PATH/);
});
