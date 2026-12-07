#!/usr/bin/env node
// A zero-dependency server for the viewer, for browsers or tools that will not run scripts from file://, and a snapshot backend.
// Usage: node tools/serve.mjs [port]  (0 picks a free port)
//
// It listens on loopback and prints the link to open. The link carries this run's token, which every route below and every built file takes
// (tools/guard.mjs); without it the server sends only the viewer's own files.
//
//   /<file>                         the viewer's files, and built output under out/{wasm,mirror,k0} with the token
//   /snapshot?repo=NAME&paths=a,b[&rev=REV][&history=N][&max-files=N][&worktree=1]
//                                   a bundle made from a local git repository by `sub0canvas snapshot` (app/): nothing is written to disk.
//                                   Open it with index.html?bundle=<that URL, encoded>.
//   /outline?repo=NAME&paths=a,b[&rev=REV][&history=N][&format=json|native]
//                                   the same pinned Git outline projected to JSON or a native block frame.
//   /snapshot/repos                 the repository names a snapshot may read
//   /browse/session, /browse/read   a revision-pinned, read-only Git browse session (tools/browse.mjs); index.html?repo=NAME reads one
//   /fold                           POST one file's text, folded by `sub0canvas fold --request`: reads and writes no files
//   /event-provider/archive, /live  the native event provider, over SUB0CANVAS_ARCHIVE or SUB0CANVAS_SCOPE_ROOT (tools/event-provider.mjs)
//   /fold-lab/...                   the folding lab and its saved views (tools/fold-lab.mjs, tools/saved-views.mjs)
//
// Repositories are named, never given by path in a request: `self` is this one; others come from SUB0CANVAS_REPOS ("name=path;name=path") or from
// <git common dir>/sub0canvas/repos.json ({"name": "path"}), which is local to this clone and never tracked, so a private repository's location never
// enters this public tree.
import { createServer } from 'node:http';
import { readFile } from 'node:fs/promises';
import { existsSync } from 'node:fs';
import { join, extname, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';
import { json, invoke, ownOrigin, readBody, repositoryPath, run, scopedPaths, validRevision } from './local-json.mjs';
import { savedViewRoutes } from './saved-views.mjs';
import { foldLabRoutes } from './fold-lab.mjs';
import { browseRoutes } from './browse.mjs';
import { eventProviderRoute } from './event-provider.mjs';
import { repositories } from './repos.mjs';
import { createGuard, dataRoute, fileOf } from './guard.mjs';

const root = join(dirname(fileURLToPath(import.meta.url)), '..');
const port = Number(process.env.PORT ?? process.argv[2] ?? 8765);
const types = { '.html': 'text/html', '.js': 'text/javascript', '.mjs': 'text/javascript', '.wasm': 'application/wasm', '.css': 'text/css', '.json': 'application/json', '.png': 'image/png', '.svg': 'image/svg+xml' };

function executable() {
    const candidates = [process.env.SUB0CANVAS_EXE, join(root, 'build', 'default', 'sub0canvas.exe'), join(root, 'build', 'default', 'sub0canvas')];
    return candidates.find((p) => p && existsSync(p));
}

function sendText(res, status, text) {
    res.writeHead(status, { 'content-type': 'text/plain; charset=utf-8', 'cache-control': 'no-store' }).end(text);
}

/** What `/snapshot` and `/outline` ask of a request, or the reason it is refused. */
function pinnedScope(q) {
    const repo = repositoryPath(q.get('repo') ?? 'self');
    const revision = q.get('rev') || 'HEAD';
    const paths = scopedPaths(q.get('paths'));
    if (!repo) return { refused: `unknown repo; known: ${Object.keys(repositories()).join(', ')}` };
    if (!validRevision(revision)) return { refused: 'invalid revision' };
    if (!paths) return { refused: 'paths= takes 1 to 32 scoped, repository-relative paths: never the whole repository' };
    return { repo, revision, paths };
}

async function snapshot(url, res) {
    if (url.pathname === '/snapshot/repos') return json(res, 200, Object.keys(repositories()));
    const q = url.searchParams, scope = pinnedScope(q);
    if (scope.refused) return sendText(res, 400, scope.refused);
    const exe = executable();
    if (!exe) return sendText(res, 503, 'sub0canvas is not built: cmake --build --preset default');
    const args = ['snapshot', '--repo', scope.repo, '--rev', scope.revision, '--history', String(Number(q.get('history')) || 8)];
    if (q.get('max-files')) args.push('--max-files', String(Number(q.get('max-files')) || 150));
    if (q.get('worktree') === '1') args.push('--worktree');
    const result = await run(exe, [...args, '--', ...scope.paths], res, { timeoutMs: 120_000, maxBytes: 256 * 1024 * 1024 });
    console.log(result.stderr);
    if (res.destroyed) return;
    if (result.limit === 'time') return sendText(res, 504, 'snapshot timed out');
    if (result.limit === 'size') return sendText(res, 413, 'snapshot exceeds the response limit: narrow the paths or the history');
    if (result.code !== 0) return sendText(res, 500, result.stderr || `sub0canvas exited ${result.code}`);
    res.writeHead(200, { 'content-type': 'application/json', 'cache-control': 'no-store' }).end(result.stdout);
}

async function outline(req, url, res) {
    if (req.method !== 'GET') return sendText(res, 405, 'outline requires GET');
    const q = url.searchParams, scope = pinnedScope(q);
    if (scope.refused) return sendText(res, 400, scope.refused);
    const history = q.get('history') ?? '8';
    if (!/^[1-9]\d{0,2}$/.test(history) || Number(history) > 200) return sendText(res, 400, 'history must be between 1 and 200');
    const format = q.get('format') ?? 'json';
    if (format !== 'json' && format !== 'native') return sendText(res, 400, 'format must be json or native');
    const exe = executable();
    if (!exe) return sendText(res, 503, 'sub0canvas is not built');
    const argv = ['history', '--repo', scope.repo, '--rev', scope.revision, '--max', history,
        format === 'native' ? '--blocks-native' : '--blocks-json', '--', ...scope.paths];
    const started = performance.now();
    const result = await run(exe, argv, res, { timeoutMs: 30_000, maxBytes: 64 * 1024 * 1024 });
    if (res.destroyed) return;
    if (result.limit === 'time') return sendText(res, 504, 'outline timed out');
    if (result.limit === 'size') return sendText(res, 413, 'outline exceeds the response limit');
    if (result.limit === 'start') return sendText(res, 503, 'could not start the outline producer');
    if (result.code !== 0 || result.stdout.length === 0) return sendText(res, 422, 'could not read this Git outline');
    res.writeHead(200, { 'content-type': format === 'native' ? 'application/octet-stream' : 'application/json',
        'content-length': result.stdout.length, 'cache-control': 'no-store',
        'server-timing': 'git-outline;dur=' + (performance.now() - started).toFixed(2) }).end(result.stdout);
}

async function fold(req, res) {
    if (req.method !== 'POST') return sendText(res, 405, 'fold requires POST');
    const exe = executable();
    if (!exe) return json(res, 503, { error: 'sub0canvas is not built' });
    let request;
    try {
        request = JSON.parse(await readBody(req, 1024 * 1024));
    } catch (error) { return json(res, 400, { error: error.message }); }
    try {
        json(res, 200, await invoke(exe, ['fold', '--request'], request, res));
    } catch (error) { if (!res.destroyed) json(res, 422, { error: error.message }); }
}

const browse = browseRoutes(executable);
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

const guard = createGuard();

function refuse(res, status, code, message) {
    json(res, status, { ok: false, error: { code, field: '', message } });
}

async function route(req, url, res) {
    if (url.pathname === '/fold-lab/views' || url.pathname === '/fold-lab/views/events') { await savedViews(req, url, res); return; }
    if (url.pathname.startsWith('/fold-lab/')) { await foldLab(req, url, res); return; }
    if (url.pathname === '/event-provider/archive') { await archiveProvider(req, res); return; }
    if (url.pathname === '/event-provider/live') { await liveProvider(req, res); return; }
    if (url.pathname.startsWith('/browse/')) { await browse(req, url, res); return; }
    if (url.pathname === '/fold') { await fold(req, res); return; }
    if (url.pathname === '/outline') { await outline(req, url, res); return; }
    if (url.pathname === '/snapshot' || url.pathname === '/snapshot/repos') { await snapshot(url, res); return; }
    sendText(res, 404, 'not found');
}

async function file(req, rel, res) {
    if (!rel || (req.method !== 'GET' && req.method !== 'HEAD') || !guard.mayRead(req, rel)) return sendText(res, 404, 'not found');
    try {
        const body = await readFile(join(root, rel));
        res.writeHead(200, { 'content-type': types[extname(rel)] ?? 'text/plain; charset=utf-8' }).end(body);
    } catch {
        sendText(res, 404, 'not found');
    }
}

const server = createServer(async (req, res) => {
    // The path as the request spells it: `new URL` would resolve `..` before it could be refused.
    const [raw] = req.url.split('?', 1);
    const rel = fileOf(raw);
    guard.headers(res, rel);
    if (!guard.ownHost(req, server.address().port)) return refuse(res, 403, 'not-authorized', 'This server answers its own address only.');
    const url = URL.parse(req.url, 'http://x');
    if (!url || !dataRoute.test(url.pathname)) return file(req, rel, res);
    if (!ownOrigin(req)) return refuse(res, 403, 'not-authorized', 'This server answers its own pages only.');
    if (!guard.authorized(req)) return refuse(res, 401, 'not-authorized', 'Open the link the server printed when it started.');
    await route(req, url, res);
});
server.listen(port, '127.0.0.1', () => console.log(`sub0canvas on http://127.0.0.1:${server.address().port}/index.html#token=${guard.token}`));
