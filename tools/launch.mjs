// How a tool finds the built command and starts the local server (tools/serve.mjs).
import { spawn } from 'node:child_process';
import { existsSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = join(dirname(fileURLToPath(import.meta.url)), '..');

/** The built `sub0canvas`: SUB0CANVAS_EXE, then the default build directory; undefined when neither is there. */
export function builtExecutable(env = process.env) {
    return [env.SUB0CANVAS_EXE, join(root, 'build', 'default', 'sub0canvas.exe'), join(root, 'build', 'default', 'sub0canvas')].find((file) => file && existsSync(file));
}

/** The port and token in what a server printed so far, or undefined while the link is not whole. */
export function linkIn(output) {
    const found = /:(\d+)\/\S*#token=([\w-]+)\s/.exec(output);
    return found ? { port: found[1], token: found[2] } : undefined;
}

/** Starts the server on a free port: `{port, token, stop}` once it has printed its link. Rejects when it cannot start, ends first or takes longer than `ms`. */
export function startServer({ stderr = 'ignore', ms = 20000, script = join(root, 'tools', 'serve.mjs') } = {}) {
    const child = spawn(process.execPath, [script, '0'], { env: { ...process.env, PORT: '0' }, stdio: ['ignore', 'pipe', stderr], windowsHide: true });
    return new Promise((resolve, reject) => {
        let settled = false;
        const failed = (why) => {
            if (settled) return;
            settled = true;
            clearTimeout(timer);
            child.kill();
            reject(new Error(why));
        };
        const timer = setTimeout(() => failed(`tools/serve.mjs printed no link in ${ms / 1000} s`), ms);
        let output = '';
        child.stdout.on('data', (chunk) => {
            if (settled) return;
            const link = linkIn(output += chunk);
            if (!link) return;
            settled = true;
            clearTimeout(timer);
            resolve({ ...link, stop: () => child.kill() });
        });
        child.on('error', (error) => failed(`tools/serve.mjs failed to start: ${error.message}`));
        child.on('exit', (code) => failed(`tools/serve.mjs exited (${code})`));
    });
}
