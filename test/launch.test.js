'use strict';
// How the tools start the local server (tools/launch.mjs): the link is read across chunks, and a server that ends is an error, not a wait.

const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const test = require('node:test');

test('a link is read only when it is whole, however the output is cut', async () => {
    const { linkIn } = await import('../tools/launch.mjs');
    const line = 'sub0canvas on http://127.0.0.1:4321/index.html#token=ab-c_9\n';
    for (let end = 0; end < line.length; ++end) assert.equal(linkIn(line.slice(0, end)), undefined);
    assert.deepEqual(linkIn(line), { port: '4321', token: 'ab-c_9' });
});

test('the server is started, and one that ends or says nothing is refused', async (t) => {
    const { startServer } = await import('../tools/launch.mjs');
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'sub0canvas-launch-'));
    t.after(() => fs.rmSync(dir, { recursive: true, force: true }));
    const script = (name, text) => { const file = path.join(dir, name); fs.writeFileSync(file, text); return file; };
    await assert.rejects(startServer({ script: script('ends.js', 'process.exit(3);') }), /exited \(3\)/);
    await assert.rejects(startServer({ script: script('silent.js', 'setInterval(() => {}, 1000);'), ms: 300 }), /printed no link in 0\.3 s/);
    const server = await startServer();
    t.after(server.stop);
    assert.equal((await fetch('http://127.0.0.1:' + server.port + '/index.html')).status, 200);
});
