import { spawn } from 'node:child_process';

export function json(res, status, data) {
    res.writeHead(status, { 'content-type': 'application/json', 'cache-control': 'no-store' }).end(JSON.stringify(data));
}

export async function readRequest(req) {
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

export function invoke(command, args, request, res) {
    return new Promise((resolve, reject) => {
        const { SUB0CANVAS_SDK_PATH } = process.env;
        const env = { ...process.env, PYTHONDONTWRITEBYTECODE: '1' };
        if (SUB0CANVAS_SDK_PATH) env.PYTHONPATH = SUB0CANVAS_SDK_PATH;
        const child = spawn(command, args, { windowsHide: true, env });
        const chunks = [];
        let bytes = 0;
        let error = '';
        const stop = () => child.kill();
        const timeout = setTimeout(() => { error = 'Canvas tool timed out'; stop(); }, 10_000);
        res.once('close', stop);
        child.stdin.on('error', () => {});
        child.stderr.on('data', (chunk) => {
            if (error.length < 2048) error += chunk.toString().slice(0, 2048 - error.length);
        });
        child.stdout.on('data', (chunk) => {
            bytes += chunk.length;
            if (bytes > 4 * 1024 * 1024) { error = 'Canvas tool response exceeds 4 MiB'; stop(); }
            else chunks.push(chunk);
        });
        child.on('error', (failure) => { error = failure.message; });
        child.on('close', (code) => {
            clearTimeout(timeout);
            res.off('close', stop);
            if (code !== 0) { reject(new Error(error.trim() || 'Canvas tool failed')); return; }
            try { resolve(JSON.parse(Buffer.concat(chunks))); } catch (failure) { reject(failure); }
        });
        child.stdin.end(JSON.stringify(request));
    });
}
