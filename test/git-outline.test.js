const test = require('node:test');
const assert = require('node:assert/strict');
const { existsSync } = require('node:fs');
const { spawn, execFileSync } = require('node:child_process');
const { once } = require('node:events');
const { join } = require('node:path');

const root = join(__dirname, '..');
const exe = process.env.SUB0CANVAS_EXE || join(root, 'build', 'default', 'sub0canvas');
const native = process.env.SUB0CANVAS_NATIVE_READER || join(root, 'build', 'default', 'native_block_reader');

test('live Git outlines have matching JSON and native frames for a pinned scope', {
    skip: (!existsSync(exe) || !existsSync(native)) && 'build the native CLI and reader',
}, async (t) => {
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
    const origin = /http:\/\/127\.0\.0\.1:\d+/.exec(output.toString())[0];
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
