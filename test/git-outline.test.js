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
    const post = (body) => fetch(origin + '/rpc', { method: 'POST', body });
    const ask = async (request) => (await post(JSON.stringify(request))).json();
    const { session } = await ask({ schema: 'session-1', op: 'open' });
    let reference;
    for (const backend of ['cli', 'libgit2']) {
        const opened = await ask({ schema: 'session-1', op: 'view.open', session, repo: 'self', pin: head, backend });
        if (backend === 'libgit2' && !opened.ok) {
            assert.equal(opened.error.code, 'not-available');
            continue;
        }
        assert.equal(opened.info.backend, backend);
        assert.equal(opened.info.revisionId, head);
        const read = (op, members = {}) => ask({ schema: 'query-1', op, session, view: opened.view, ...members });
        const root = await read('tree', { path: '' });
        assert.ok(root.ok && root.entries.some((item) => item.name === 'app' && item.kind === 'folder'));
        const folder = await read('tree', { path: 'app' });
        const file = await read('file', { path: 'app/history.cpp' });
        const blocks = await read('blocks', { path: 'app/history.cpp' });
        const listed = folder.entries.find((item) => item.name === 'history.cpp');
        assert.equal(listed.textId, file.textId);
        assert.equal(file.next, null);
        assert.ok(blocks.ok && blocks.textId === file.textId && blocks.entries.length > 0);
        assert.equal((await read('tree', { path: 'app', cursor: '999999' })).error.code, 'bad-cursor');
        assert.equal((await read('file', { path: '../outside' })).error.code, 'bad-request');
        const { stats } = await read('info');
        assert.equal(stats.oidReads, 1);
        assert.equal(stats.pathReads, 0);
        const answers = { root, folder, file, blocks };
        if (backend === 'cli') reference = answers;
        else {
            assert.deepEqual(answers, reference);
            assert.equal(stats.gitCommands, 0);
        }
        assert.equal((await ask({ schema: 'session-1', op: 'view.close', session, view: opened.view })).ok, true);
        assert.equal((await read('tree', { path: '' })).error.field, 'view');
    }
    // A request spread over lines is one request; one past the limit is refused before it is read.
    const spread = await (await post('{\n"schema":"session-1",\r\n"op":"open","id":7}')).json();
    assert.equal(spread.id, 7);
    assert.equal((await post(' '.repeat(2 * 1024 * 1024 + 1))).status, 413);
    assert.equal((await fetch(origin + '/rpc')).status, 405);
});

test('the routes that start a process refuse another origin and unscoped repository requests', {
    skip: !exe && 'build the native CLI',
}, async (t) => {
    const origin = await startCanvasServer(t, exe);
    const cross = { origin: 'https://elsewhere.example' };
    for (const [url, method] of [['/rpc', 'POST'], ['/outline?paths=app', 'GET'], ['/snapshot?paths=app', 'GET'], ['/fold-lab/run', 'POST']])
        assert.equal((await fetch(origin + url, { method, headers: cross })).status, 403, url);
    // A browser sends no Origin on a plain cross-site GET (an image, a link), but it says where the request comes from.
    for (const site of ['cross-site', 'same-site'])
        assert.equal((await fetch(origin + '/snapshot?paths=app', { headers: { 'sec-fetch-site': site } })).status, 403, site);
    assert.equal((await fetch(origin + '/snapshot?paths=', { headers: { 'sec-fetch-site': 'same-origin' } })).status, 400);
    const own = await fetch(origin + '/rpc', { method: 'POST', headers: { origin }, body: '{"schema":"session-1","op":"open"}' });
    assert.equal((await own.json()).ok, true);
    for (const query of ['paths=app&repo=constructor', 'paths=/app', 'paths=app/../..', 'paths=app&rev=%00', 'paths=', ''])
        assert.equal((await fetch(origin + '/snapshot?' + query)).status, 400, query);
});

test('the server folds one posted file', { skip: !exe && 'build the native CLI' }, async (t) => {
    const origin = await startCanvasServer(t, exe);
    const fold = async (request) => (await fetch(origin + '/rpc', { method: 'POST', body: JSON.stringify({ schema: 'session-1', op: 'fold', request }) })).json();
    const folded = await fold({ path: 'a.cpp', text: 'int add(int a)\n{\n  int b = a;\n  b += 1;\n  return b;\n}\n', level: 'declarations' });
    assert.ok(folded.result.rows.some((row) => row.kind === 'fold' && row.target === 'add'));
    assert.equal((await fold({ path: 'a.cpp' })).error.code, 'bad-request');
});
