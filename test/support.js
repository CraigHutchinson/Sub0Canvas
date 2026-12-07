// Shared by the node tests (CommonJS; the name does not match *.test.js, so the runner does not load it as a test).
const { spawn } = require('node:child_process');
const { once } = require('node:events');
const fs = require('node:fs');
const path = require('node:path');

/** Every file under `dir`, recursively, as { path, text } with `path` relative to `dir` ('/'-separated, behind `prefix` when given), in directory order. */
function readEntries(dir, prefix = '') {
    const out = [];
    for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
        const rel = prefix ? `${prefix}/${e.name}` : e.name;
        if (e.isDirectory()) out.push(...readEntries(path.join(dir, e.name), rel));
        else out.push({ path: rel, text: fs.readFileSync(path.join(dir, e.name), 'utf8') });
    }
    return out;
}

/** The same walk as an object path -> text. */
function readTree(dir) {
    return Object.fromEntries(readEntries(dir).map((e) => [e.path, e.text]));
}

/** A built tool: the path `variable` names (CTest sets it), else the default build's, with or without `.exe`. Undefined when it is not built. */
function builtTool(name, variable) {
    const dir = path.join(__dirname, '..', 'build', 'default');
    return [process.env[variable], path.join(dir, `${name}.exe`), path.join(dir, name)].find((p) => p && fs.existsSync(p));
}

async function startCanvasServer(t, exe, events = [], env = {}) {
    const server = spawn(process.execPath, ['tools/serve.mjs', '0', ...events], {
        cwd: path.join(__dirname, '..'), env: { ...process.env, PORT: '0', SUB0CANVAS_EXE: exe, ...env },
        stdio: ['ignore', 'pipe', 'inherit'],
    });
    t.after(async () => {
        if (server.exitCode === null && server.signalCode === null) {
            const closed = once(server, 'close');
            server.kill();
            await closed;
        }
    });
    const [output] = await once(server.stdout, 'data', { signal: AbortSignal.timeout(5000) });
    const [, origin, token] = /(http:\/\/127\.0\.0\.1:\d+)\/index\.html#token=([\w-]+)/.exec(output.toString());
    authorize(origin, token);
    return origin;
}

// A test is a client that holds the link: its requests to a server it started carry that server's token, as the pages' do.
const tokens = new Map();
function authorize(origin, token) {
    if (!tokens.size) {
        const send = globalThis.fetch;
        globalThis.fetch = (input, init = {}) => {
            const held = tokens.get(new URL(input).origin);
            if (!held) return send(input, init);
            const headers = new Headers(init.headers);
            headers.set('x-sub0canvas-token', held);
            return send(input, { ...init, headers });
        };
    }
    tokens.set(origin, token);
}

module.exports = { readEntries, readTree, builtTool, startCanvasServer };
