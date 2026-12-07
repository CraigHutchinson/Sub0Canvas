// What the local server's routes share: JSON replies, bounded request bodies, validation of what names a repository, and one bounded process run.
import { spawn } from 'node:child_process';
import { repositories } from './repos.mjs';

export function json(res, status, data) {
    res.writeHead(status, { 'content-type': 'application/json', 'cache-control': 'no-store' }).end(JSON.stringify(data));
}

/**
 * False when a page of another origin sent the request. A browser says where a request comes from (`Sec-Fetch-Site`, `none` for an address the person
 * typed), also on the plain GETs that carry no Origin; a request with neither header comes from no page (a tool).
 */
export function ownOrigin(req) {
    const { origin, host, 'sec-fetch-site': site } = req.headers;
    if (site && site !== 'same-origin' && site !== 'none') return false;
    return !origin || origin === `http://${host}`;
}

/** The path of a named repository, or undefined. Requests name repositories, never give a path. */
export function repositoryPath(alias) {
    const repos = repositories();
    return Object.hasOwn(repos, alias) && typeof repos[alias] === 'string' && !repos[alias].includes('\0') ? repos[alias] : undefined;
}

export const validRevision = (revision) => Boolean(revision) && revision.length <= 1024 && !/[\u0000-\u001f]/.test(revision);

/** The comma-separated pathspecs of a request: 1 to 32 repository-relative paths, or null. */
export function scopedPaths(list) {
    const paths = (list ?? '').split(',').map((p) => p.trim());
    const bad = (p) => !p || p.length > 1024 || /[:\\\u0000-\u001f]/.test(p) || p.startsWith('/') || p.split('/').some((part) => part === '.' || part === '..');
    return paths.length > 32 || paths.some(bad) ? null : paths;
}

/** A request's body as text, or an error once it passes `limit` bytes (the rest is drained, so the refusal can still be answered). */
export async function readBody(req, limit) {
    const chunks = [];
    let size = 0;
    for await (const chunk of req.iterator({ destroyOnReturn: false })) {
        size += chunk.length;
        if (size > limit) {
            req.resume();
            throw new Error(`Request exceeds ${limit / 1024} KiB`);
        }
        chunks.push(chunk);
    }
    return Buffer.concat(chunks).toString();
}

export async function readRequest(req) {
    const body = JSON.parse(await readBody(req, 32 * 1024));
    if (!body || typeof body !== 'object' || Array.isArray(body)) throw new Error('Expected a request object');
    return body;
}

/**
 * Runs a tool and collects its output within a time and size limit; the child dies with the response. Resolves with
 * `{ code, stdout, stderr, limit }`, where `limit` is '' or the one that was hit ('time', 'size', or 'start' when it could not run).
 */
export function run(command, args, res, { input = '', timeoutMs, maxBytes, env }) {
    return new Promise((resolve) => {
        const child = spawn(command, args, { windowsHide: true, env });   // no shell: arguments reach the executable as they are
        const chunks = [];
        let bytes = 0, stderr = '', limit = '';
        const stop = (why) => { limit ||= why; child.kill(); };
        const closed = () => child.kill();
        const timeout = setTimeout(() => stop('time'), timeoutMs);
        res.once('close', closed);
        child.stdin.on('error', () => {});
        child.stderr.on('data', (chunk) => { if (stderr.length < 2048) stderr += chunk.toString().slice(0, 2048 - stderr.length); });
        child.stdout.on('data', (chunk) => {
            bytes += chunk.length;
            if (bytes > maxBytes) stop('size');
            else chunks.push(chunk);
        });
        child.on('error', (failure) => { limit ||= 'start'; stderr = failure.message; });
        child.on('close', (code) => {
            clearTimeout(timeout);
            res.off('close', closed);
            resolve({ code, stdout: Buffer.concat(chunks), stderr: stderr.trim(), limit });
        });
        child.stdin.end(input);
    });
}

/** A JSON-in, JSON-out Canvas tool call. */
export async function invoke(command, args, request, res) {
    const { SUB0CANVAS_SDK_PATH } = process.env;
    const env = { ...process.env, PYTHONDONTWRITEBYTECODE: '1', ...(SUB0CANVAS_SDK_PATH ? { PYTHONPATH: SUB0CANVAS_SDK_PATH } : {}) };
    const result = await run(command, args, res, { input: JSON.stringify(request), timeoutMs: 10_000, maxBytes: 4 * 1024 * 1024, env });
    if (result.limit === 'time') throw new Error('Canvas tool timed out');
    if (result.limit === 'size') throw new Error('Canvas tool response exceeds 4 MiB');
    if (result.code !== 0) throw new Error(result.stderr || 'Canvas tool failed');
    return JSON.parse(result.stdout);
}
