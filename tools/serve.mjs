#!/usr/bin/env node
// A zero-dependency server for the viewer, for browsers or tools that will not run scripts from file://, and the bridge to `sub0canvas serve`.
// Usage: node tools/serve.mjs [port]  (0 picks a free port)
//
// It listens on loopback and prints the link to open. The link carries this run's token, which every route below and every built file takes
// (tools/guard.mjs); without it the server sends only the viewer's own files.
//
//   /<file>                         the viewer's files, and built output under out/{wasm,mirror,k0} with the token
//   /outline?repo=NAME&paths=a,b[&rev=REV][&history=N][&format=json|native]
//                                   a pinned Git outline projected to JSON or a native block frame, for the Wasm experiment (docs/GIT_SOURCE.md)
//   /rpc                            POST one request to `sub0canvas serve` (tools/rpc.mjs): browsing a repository at a commit (index.html?repo=NAME), folding, and the events of the sources named on the command line (index.html?live=1, ?archive=1)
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
import { catalogDirectory, savedViewRoutes } from './saved-views.mjs';
import { foldLabRoutes } from './fold-lab.mjs';
import { rpcRoute } from './rpc.mjs';
import { repositories } from './repos.mjs';
import { createGuard, dataRoute, fileOf } from './guard.mjs';

const root = join(dirname(fileURLToPath(import.meta.url)), '..');
// `serve.mjs [PORT] [--as ACTOR] [--doc NAME] [--archive DIR] [--live ROOT [--source-scope SCOPE] [--feeds DIR]]`: the options are `sub0canvas serve`'s.
const first = process.argv[2];
const portGiven = first !== undefined && !first.startsWith('--');
const port = Number(process.env.PORT ?? (portGiven ? first : 8765));
const events = process.argv.slice(portGiven ? 3 : 2);
if (events.length % 2 || events.some((value, i) => i % 2 === 0 && !['--as', '--doc', '--archive', '--live', '--source-scope', '--feeds'].includes(value))) {
    console.error('usage: node tools/serve.mjs [PORT] [--as person/<name>|agent/<name>] [--doc NAME] [--archive DIR] [--live ROOT [--source-scope SCOPE] [--feeds DIR]]');
    process.exit(2);
}
const types = { '.html': 'text/html', '.js': 'text/javascript', '.mjs': 'text/javascript', '.wasm': 'application/wasm', '.css': 'text/css', '.json': 'application/json', '.png': 'image/png', '.svg': 'image/svg+xml' };

function executable() {
    const candidates = [process.env.SUB0CANVAS_EXE, join(root, 'build', 'default', 'sub0canvas.exe'), join(root, 'build', 'default', 'sub0canvas')];
    return candidates.find((p) => p && existsSync(p));
}

function sendText(res, status, text) {
    res.writeHead(status, { 'content-type': 'text/plain; charset=utf-8', 'cache-control': 'no-store' }).end(text);
}

/** What `/outline` asks of a request, or the reason it is refused. */
function pinnedScope(q) {
    const repo = repositoryPath(q.get('repo') ?? 'self');
    const revision = q.get('rev') || 'HEAD';
    const paths = scopedPaths(q.get('paths'));
    if (!repo) return { refused: `unknown repo; known: ${Object.keys(repositories()).join(', ')}` };
    if (!validRevision(revision)) return { refused: 'invalid revision' };
    if (!paths) return { refused: 'paths= takes 1 to 32 scoped, repository-relative paths: never the whole repository' };
    return { repo, revision, paths };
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

const rpc = rpcRoute(executable, [...events, '--views', catalogDirectory(root)]);
const foldLab = foldLabRoutes(root, executable);
const savedViews = savedViewRoutes(root, executable);
const guard = createGuard();

function refuse(res, status, code, message) {
    json(res, status, { ok: false, error: { code, field: '', message } });
}

async function route(req, url, res) {
    if (url.pathname === '/fold-lab/views' || url.pathname === '/fold-lab/views/events') { await savedViews(req, url, res); return; }
    if (url.pathname.startsWith('/fold-lab/')) { await foldLab(req, url, res); return; }
    if (url.pathname === '/rpc') { await rpc(req, res); return; }
    if (url.pathname === '/outline') { await outline(req, url, res); return; }
    // Names only: a repository's location never leaves the server (tools/repos.mjs).
    if (url.pathname === '/repos') { json(res, 200, { ok: true, repos: Object.keys(repositories()).sort() }); return; }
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
