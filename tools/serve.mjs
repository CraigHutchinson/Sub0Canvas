#!/usr/bin/env node
// A zero-dependency server for the viewer, for browsers or tools that will not run scripts from file://, and a snapshot backend.
// Usage: node tools/serve.mjs [port]  (0 picks a free port)
//
//   /<file>                         the viewer's files (never .git/)
//   /snapshot?repo=NAME&paths=a,b[&rev=REV][&history=N][&max-files=N]
//                                   a bundle made from a local git repository by `sub0canvas snapshot` (app/), streamed: nothing is written to
//                                   disk. Open it with index.html?bundle=<that URL, encoded>.
//   /outline?repo=NAME&paths=a,b[&rev=REV][&history=N][&format=json|native]
//                                   the same pinned Git outline projected to JSON or a native block frame.
//   /snapshot/repos                 the repository names a snapshot may read
//
// Repositories are named, never given by path in a request: `self` is this one; others come from SUB0CANVAS_REPOS ("name=path;name=path") or from
// <git common dir>/sub0canvas/repos.json ({"name": "path"}), which is local to this clone and never tracked, so a private repository's location never
// enters this public tree.
import { createServer } from 'node:http';
import { readFile } from 'node:fs/promises';
import { existsSync } from 'node:fs';
import { join, normalize, extname, dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { spawn } from 'node:child_process';
import { savedViewRoutes } from './saved-views.mjs';
import { foldLabRoutes } from './fold-lab.mjs';
import { browseRoutes } from './browse.mjs';
import { eventProviderRoute } from './event-provider.mjs';
import { repositories } from './repos.mjs';

const root = join(dirname(fileURLToPath(import.meta.url)), '..');
const port = Number(process.env.PORT ?? process.argv[2] ?? 8765);
const types = { '.html': 'text/html', '.js': 'text/javascript', '.mjs': 'text/javascript', '.wasm': 'application/wasm', '.css': 'text/css', '.json': 'application/json', '.png': 'image/png', '.svg': 'image/svg+xml' };

function executable() {
    const candidates = [process.env.SUB0CANVAS_EXE, join(root, 'build', 'default', 'sub0canvas.exe'), join(root, 'build', 'default', 'sub0canvas')];
    return candidates.find((p) => p && existsSync(p));
}

function snapshot(url, res) {
    const repos = repositories();
    if (url.pathname === '/snapshot/repos') { res.writeHead(200, { 'content-type': 'application/json', 'cache-control': 'no-store' }).end(JSON.stringify(Object.keys(repos))); return; }
    const q = url.searchParams;
    const repo = repos[q.get('repo') ?? 'self'];
    const paths = (q.get('paths') ?? '').split(',').map((p) => p.trim()).filter(Boolean);
    const exe = executable();
    const bad = !repo ? `unknown repo; known: ${Object.keys(repos).join(', ')}` : !paths.length ? 'paths= is required: a snapshot is scoped, never the whole repository'
        : paths.some((p) => p.includes('..')) ? 'a path may not climb out of the repository' : !exe ? 'sub0canvas is not built: cmake --build --preset default' : '';
    if (bad) { res.writeHead(400, { 'content-type': 'text/plain; charset=utf-8' }).end(bad); return; }
    const args = ['snapshot', '--repo', repo, '--rev', q.get('rev') || 'HEAD', '--history', String(Number(q.get('history')) || 8)];
    if (q.get('max-files')) args.push('--max-files', String(Number(q.get('max-files')) || 150));
    const child = spawn(exe, [...args, '--', ...paths], { windowsHide: true });   // no shell: arguments reach the executable as they are
    let started = false, err = '';
    child.stderr.on('data', (d) => { err += d; });
    child.stdout.on('data', (d) => {
        if (!started) { started = true; res.writeHead(200, { 'content-type': 'application/json', 'cache-control': 'no-store' }); }
        res.write(d);
    });
    child.on('close', (code) => {
        console.log(err.trim());
        if (!started) res.writeHead(code === 0 ? 200 : 500, { 'content-type': 'text/plain; charset=utf-8' }).end(err || `sub0canvas exited ${code}`);
        else res.end();
    });
    res.on('close', () => { if (child.exitCode === null) child.kill(); });
}

function sendText(res, status, text) {
    res.writeHead(status, { 'content-type': 'text/plain; charset=utf-8', 'cache-control': 'no-store' }).end(text);
}

function outline(req, url, res) {
    if (req.method !== 'GET') return sendText(res, 405, 'outline requires GET');
    const q = url.searchParams, repos = repositories(), name = q.get('repo') ?? 'self';
    if (!Object.hasOwn(repos, name) || typeof repos[name] !== 'string') return sendText(res, 400, 'unknown outline repository');
    const revision = q.get('rev') || 'HEAD';
    if (revision.length > 1024 || /[\u0000-\u001f]/.test(revision)) return sendText(res, 400, 'invalid outline revision');
    const paths = (q.get('paths') ?? '').split(',').map((p) => p.trim());
    if (paths.length > 32 || paths.some((p) => !p || p.length > 1024 || /[:\\\u0000-\u001f]/.test(p)
        || p.startsWith('/') || p.split('/').some((part) => part === '.' || part === '..')))
        return sendText(res, 400, 'give 1 to 32 scoped, repository-relative paths');
    const history = q.get('history') ?? '8';
    if (!/^[1-9]\d{0,2}$/.test(history) || Number(history) > 200) return sendText(res, 400, 'history must be between 1 and 200');
    const format = q.get('format') ?? 'json';
    if (format !== 'json' && format !== 'native') return sendText(res, 400, 'format must be json or native');
    const exe = executable();
    if (!exe) return sendText(res, 503, 'sub0canvas is not built');
    const argv = ['history', '--repo', repos[name], '--rev', revision, '--max', history,
        format === 'native' ? '--blocks-native' : '--blocks-json', '--', ...paths];
    const started = performance.now();
    const child = spawn(exe, argv, { stdio: ['ignore', 'pipe', 'ignore'], windowsHide: true });
    const chunks = [];
    let bytes = 0;
    const abort = (status, message) => {
        child.kill();
        if (!res.writableEnded && !res.destroyed) sendText(res, status, message);
    };
    const timeout = setTimeout(() => abort(504, 'outline timed out'), 30_000);
    child.stdout.on('data', (chunk) => {
        if (res.writableEnded || res.destroyed) return;
        bytes += chunk.length;
        if (bytes > 64 * 1024 * 1024) abort(413, 'outline exceeds the response limit');
        else chunks.push(chunk);
    });
    child.on('error', () => abort(503, 'could not start the outline producer'));
    child.on('close', (code) => {
        clearTimeout(timeout);
        if (res.writableEnded || res.destroyed) return;
        if (code !== 0 || bytes === 0) return sendText(res, 422, 'could not read this Git outline');
        res.writeHead(200, { 'content-type': format === 'native' ? 'application/octet-stream' : 'application/json',
            'content-length': bytes, 'cache-control': 'no-store', 'server-timing': 'git-outline;dur=' + (performance.now() - started).toFixed(2) });
        for (const chunk of chunks) res.write(chunk);
        res.end();
    });
    res.on('close', () => {
        clearTimeout(timeout);
        if (child.exitCode === null && child.signalCode === null) child.kill();
    });
}

const browse = browseRoutes(repositories, executable);
const foldLab = foldLabRoutes(root, executable);
const savedViews = savedViewRoutes(root, executable);
const archiveProvider = eventProviderRoute(process.env.SUB0CANVAS_ARCHIVE ? [process.env.SUB0CANVAS_ARCHIVE] : null, executable);
const liveSnapshot = process.env.SUB0CANVAS_LIVE_SNAPSHOT;
const liveFeeds = process.env.SUB0CANVAS_LIVE_FEEDS;
const liveSourceScope = process.env.SUB0CANVAS_LIVE_SOURCE_SCOPE;
const liveProvider = eventProviderRoute(process.env.SUB0CANVAS_SCOPE_ROOT
    ? ['--live', process.env.SUB0CANVAS_SCOPE_ROOT, ...(liveSnapshot ? ['--snapshot', liveSnapshot] : []),
        ...(liveFeeds ? ['--feeds', liveFeeds] : []),
        ...(liveSourceScope ? ['--source-scope', liveSourceScope] : [])] : null, executable);

createServer(async (req, res) => {
    const url = new URL(req.url, 'http://x');
    // A page on another site can make the browser send requests here; checking Host stops DNS rebinding from reading what this server answers.
    if (!/^(127\.0\.0\.1|localhost)(:\d+)?$/.test(req.headers.host ?? '')) { res.writeHead(403).end(); return; }
    if (url.pathname === '/fold-lab/views' || url.pathname === '/fold-lab/views/events') { await savedViews(req, url, res); return; }
    if (url.pathname.startsWith('/fold-lab/')) { await foldLab(req, url, res); return; }
    if (url.pathname === '/event-provider/archive') { await archiveProvider(req, res); return; }
    if (url.pathname === '/event-provider/live') { await liveProvider(req, res); return; }
    if (url.pathname.startsWith('/browse/')) { await browse(req, url, res); return; }
    if (url.pathname === '/outline') { outline(req, url, res); return; }
    if (url.pathname === '/snapshot' || url.pathname === '/snapshot/repos') { snapshot(url, res); return; }
    const rel = normalize(decodeURIComponent(url.pathname)).replace(/^[\\/]+/, '') || 'index.html';
    if (rel.startsWith('..') || /^\.git([\\/]|$)/.test(rel)) { res.writeHead(403).end(); return; }
    try {
        const body = await readFile(join(root, rel));
        res.writeHead(200, { 'content-type': types[extname(rel)] ?? 'text/plain; charset=utf-8', 'cache-control': 'no-store' }).end(body);
    } catch {
        res.writeHead(404).end('not found');
    }
}).listen(port, '127.0.0.1', function () { console.log(`sub0canvas on http://127.0.0.1:${this.address().port}/`); });
