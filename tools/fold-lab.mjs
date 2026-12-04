import { spawn } from 'node:child_process';
import { readFile } from 'node:fs/promises';
import { join } from 'node:path';

const sdkCommand = 'import sys; from sub0canvas import fold_json; sys.stdout.buffer.write(fold_json(sys.stdin.buffer.read().decode("utf-8")).encode("utf-8"))';

function json(res, status, data) {
    res.writeHead(status, { 'content-type': 'application/json', 'cache-control': 'no-store' }).end(JSON.stringify(data));
}

async function readRequest(req) {
    const chunks = [];
    let size = 0;
    for await (const chunk of req.iterator({ destroyOnReturn: false })) {
        size += chunk.length;
        if (size > 32 * 1024) {
            req.resume();
            throw new Error('Request exceeds 32 KiB');
        }
        chunks.push(chunk);
    }
    const body = JSON.parse(Buffer.concat(chunks));
    if (!body || typeof body !== 'object' || Array.isArray(body)) throw new Error('Expected a request object');
    return body;
}

function invoke(command, args, request, res) {
    return new Promise((resolve, reject) => {
        const { SUB0CANVAS_SDK_PATH } = process.env;
        const env = { ...process.env, PYTHONDONTWRITEBYTECODE: '1' };
        if (SUB0CANVAS_SDK_PATH) env.PYTHONPATH = SUB0CANVAS_SDK_PATH;
        const child = spawn(command, args, { windowsHide: true, env });
        const chunks = [];
        let bytes = 0;
        let error = '';
        const stop = () => child.kill();
        const timeout = setTimeout(() => { error = 'Folding action timed out'; stop(); }, 10_000);
        res.once('close', stop);
        child.stdin.on('error', () => {});
        child.stderr.on('data', (chunk) => {
            if (error.length < 2048) error += chunk.toString().slice(0, 2048 - error.length);
        });
        child.stdout.on('data', (chunk) => {
            bytes += chunk.length;
            if (bytes > 4 * 1024 * 1024) { error = 'Folding response exceeds 4 MiB'; stop(); }
            else chunks.push(chunk);
        });
        child.on('error', (failure) => { error = failure.message; });
        child.on('close', (code) => {
            clearTimeout(timeout);
            res.off('close', stop);
            if (code !== 0) { reject(new Error(error.trim() || 'Folding action failed')); return; }
            try { resolve(JSON.parse(Buffer.concat(chunks))); } catch (failure) { reject(failure); }
        });
        child.stdin.end(JSON.stringify(request));
    });
}

export function foldLabRoutes(root, executable) {
    const directory = join(root, 'fixtures', 'fold-lab');
    return async function foldLab(req, url, res) {
        try {
            const manifest = JSON.parse(await readFile(join(directory, 'capabilities.json'), 'utf8'));
            const modes = {
                cli: { command: executable(), args: ['fold', '--request'] },
                python: { command: process.env.SUB0CANVAS_SDK_PYTHON, args: ['-c', sdkCommand] },
            };
            if (url.pathname === '/fold-lab/capabilities') {
                if (req.method !== 'GET') return json(res, 405, { error: 'Use GET for capabilities' });
                manifest.choices.modes = manifest.choices.modes.map((mode) => ({
                    ...mode, available: Boolean(modes[mode.value].command),
                }));
                return json(res, 200, manifest);
            }
            if (url.pathname !== '/fold-lab/run') return json(res, 404, { error: 'Unknown lab endpoint' });
            if (req.method !== 'POST') return json(res, 405, { error: 'Use POST to run a folding action' });
            if (req.headers['content-type']?.split(';')[0].trim() !== 'application/json')
                return json(res, 415, { error: 'Expected application/json' });

            let input;
            try { input = await readRequest(req); } catch (error) { return json(res, 400, { error: error.message }); }
            const { path, mode, level, requests, budget } = input;
            if (!manifest.files.includes(path)) return json(res, 400, { error: 'Select a file from the worked project' });
            if (typeof mode !== 'string' || !Object.hasOwn(modes, mode)) return json(res, 400, { error: 'Unknown API mode' });
            const { command, args } = modes[mode];
            if (!command) return json(res, 503, { error: 'This API mode needs a local build' });
            const text = await readFile(join(directory, 'sample', path), 'utf8');
            try { return json(res, 200, await invoke(command, args, { path, text, level, requests, budget }, res)); }
            catch (error) { if (!res.destroyed) return json(res, 422, { error: error.message }); }
        } catch {
            if (!res.headersSent && !res.destroyed) json(res, 500, { error: 'Could not load the folding lab sample' });
        }
    };
}
