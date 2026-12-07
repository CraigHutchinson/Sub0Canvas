const test = require('node:test');
const assert = require('node:assert/strict');
const { execFileSync } = require('node:child_process');
const { join } = require('node:path');
const { builtTool, startCanvasServer } = require('./support.js');

const root = join(__dirname, '..');
const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');
const native = builtTool('native_block_reader', 'SUB0CANVAS_NATIVE_READER');

test('live Git outlines have matching JSON and native frames for a pinned scope', {
    skip: (!exe || !native) && 'build the native CLI and reader',
}, async (t) => {
    const origin = await startCanvasServer(t, exe);
    const revision = execFileSync('git', ['rev-parse', 'HEAD'], { cwd: root, encoding: 'utf8' }).trim();
    const query = new URLSearchParams({ repo: 'self', rev: revision, paths: 'app', history: '4' });
    const [json, binary] = await Promise.all([
        fetch(origin + '/outline?' + query),
        fetch(origin + '/outline?' + query + '&format=native'),
    ]);
    assert.equal(json.status, 200);
    assert.equal(binary.status, 200);
    assert.equal(json.headers.get('content-type'), 'application/json');
    assert.equal(binary.headers.get('content-type'), 'application/octet-stream');
    const bytes = Buffer.from(await binary.arrayBuffer());
    assert.equal(Number(binary.headers.get('content-length')), bytes.length);
    assert.match(binary.headers.get('server-timing'), /^git-outline;dur=\d+(\.\d+)?$/);
    const parsed = await json.json();
    assert.equal(parsed.requested, revision);
    assert.ok(parsed.blocks.length > 0 && parsed.blocks.every((row) => row.path.startsWith('app/')));
    assert.deepEqual(parsed, JSON.parse(execFileSync(native, [], { input: bytes })));
    for (const query of ['', 'paths=.', 'paths=../app', 'paths=/app', 'paths=app&history=201', 'paths=app&format=xml',
        'paths=app&repo=constructor', 'paths=app&rev=%00']) {
        assert.equal((await fetch(origin + '/outline?' + query)).status, 400);
    }
    assert.equal((await fetch(origin + '/outline?paths=app', { method: 'POST' })).status, 405);
    assert.equal((await fetch(origin + '/outline?paths=app&rev=not-a-real-revision')).status, 422);
});

test('Git browsing pins a revision and returns identical folder and file pages across installed adapters', {
    skip: !exe && 'build the native CLI',
}, async (t) => {
    const origin = await startCanvasServer(t, exe);
    const head = execFileSync('git', ['rev-parse', 'HEAD'], { cwd: root, encoding: 'utf8' }).trim();
    const sessionURL = (backend) => origin + '/browse/session?' + new URLSearchParams({ rev: head, backend });
    const read = async (id, op, path, cursor = 0) => {
        const answer = await fetch(origin + '/browse/read?' + new URLSearchParams({ id, op, path, cursor }));
        return answer.json();
    };
    let reference;
    for (const backend of ['cli', 'libgit2']) {
        const response = await fetch(sessionURL(backend), { method: 'POST' });
        const session = await response.json();
        if (backend === 'libgit2' && response.status === 422) {
            assert.match(session.error, /unavailable/);
            continue;
        }
        assert.equal(response.status, 201);
        assert.equal(session.backend, backend);
        assert.equal(session.revision, head);
        const id = session.id;
        const root = await read(id, 'tree', '');
        assert.ok(root.ok && root.entries.some((item) => item.name === 'app' && item.folder));
        const folder = await read(id, 'tree', 'app');
        const file = await read(id, 'file', 'app/history.cpp');
        assert.ok(folder.ok && folder.entries.some((item) => item.name === 'history.cpp' && !item.folder));
        assert.ok(file.ok && file.status === 'text' && file.blocks.length > 0);
        assert.equal((await read(id, 'tree', 'app', 999999)).ok, false);
        assert.equal((await read(id, 'file', '../outside')).ok, false);
        const stats = await read(id, 'stats', '');
        assert.equal(stats.oidReads, 1);
        assert.equal(stats.pathReads, 0);
        if (backend === 'cli') reference = { root, folder, file };
        else {
            assert.deepEqual({ root, folder, file }, { root: reference.root, folder: reference.folder, file: reference.file });
            assert.equal(stats.gitCommands, 0);
        }
        assert.equal((await fetch(origin + '/browse/session?' + new URLSearchParams({ id }), { method: 'DELETE' })).status, 200);
        assert.equal((await read(id, 'tree', '')).ok, false);
    }
});

test('the routes that start a process refuse another origin and unscoped repository requests', {
    skip: !exe && 'build the native CLI',
}, async (t) => {
    const origin = await startCanvasServer(t, exe);
    const cross = { origin: 'https://elsewhere.example' };
    for (const [url, method] of [['/browse/session', 'POST'], ['/outline?paths=app', 'GET'], ['/snapshot?paths=app', 'GET'], ['/fold-lab/run', 'POST']])
        assert.equal((await fetch(origin + url, { method, headers: cross })).status, 403, url);
    const own = await fetch(origin + '/browse/session', { method: 'POST', headers: { origin } });
    assert.equal(own.status, 201);
    await fetch(origin + '/browse/session?id=' + (await own.json()).id, { method: 'DELETE' });
    for (const query of ['paths=app&repo=constructor', 'paths=/app', 'paths=app/../..', 'paths=app&rev=%00', 'paths=', ''])
        assert.equal((await fetch(origin + '/snapshot?' + query)).status, 400, query);
});
