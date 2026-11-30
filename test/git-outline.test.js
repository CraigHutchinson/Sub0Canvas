const test = require('node:test');
const assert = require('node:assert/strict');
const { existsSync } = require('node:fs');
const { spawn, execFileSync } = require('node:child_process');
const { once } = require('node:events');
const { join } = require('node:path');

const root = join(__dirname, '..');
const exe = process.env.SUB0CANVAS_EXE || join(root, 'build', 'default', 'sub0canvas');
const native = process.env.SUB0CANVAS_NATIVE_READER || join(root, 'build', 'default', 'native_block_reader');

async function startServer(t) {
    const server = spawn(process.execPath, ['tools/serve.mjs', '0'], {
        cwd: root, env: { ...process.env, PORT: '0', SUB0CANVAS_EXE: exe },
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
    return /http:\/\/127\.0\.0\.1:\d+/.exec(output.toString())[0];
}

test('live Git outlines have matching JSON and native frames for a pinned scope', {
    skip: (!existsSync(exe) || !existsSync(native)) && 'build the native CLI and reader',
}, async (t) => {
    const origin = await startServer(t);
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
    skip: !existsSync(exe) && 'build the native CLI',
}, async (t) => {
    const origin = await startServer(t);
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
