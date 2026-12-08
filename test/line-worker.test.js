// The pairing of requests with a native worker's answers (tools/line-worker.mjs), against a worker written here.
const test = require('node:test');
const assert = require('node:assert/strict');

const load = () => import('../tools/line-worker.mjs');

// Reads `count` lines, then answers them last first, each as the line it was sent.
const reversing = (count, tagged) => `
const lines = [];
require('node:readline').createInterface({ input: process.stdin }).on('line', (line) => {
    if (lines.push(line) < ${count}) return;
    for (let i = lines.length; i > 0; --i) console.log(${tagged} ? i + ' ' + lines[i - 1] : lines[i - 1]);
});`;

test('a tagged worker may answer in any order', async () => {
    const { createLineWorker } = await load();
    const worker = createLineWorker(process.execPath, ['-e', reversing(3, true)], { name: 'fake', tagged: true });
    try {
        assert.deepEqual(await Promise.all(['a b', 'c', 'd e f'].map((line) => worker.sendLine(line))), ['a b', 'c', 'd e f']);
    } finally { worker.close(); }
});

test('an untagged worker answers in order', async () => {
    const { createLineWorker } = await load();
    const worker = createLineWorker(process.execPath, ['-e', reversing(1, false)], { name: 'fake' });
    try {
        assert.equal(await worker.sendLine('{"a":1}'), '{"a":1}');
    } finally { worker.close(); }
});

test('an answer to no request ends a tagged worker', async () => {
    const { createLineWorker } = await load();
    const script = "process.stdin.once('data', () => console.log('7 nobody asked'));";
    let ended = false;
    const worker = createLineWorker(process.execPath, ['-e', script], { name: 'fake', tagged: true, onClose: () => { ended = true; } });
    await assert.rejects(worker.sendLine('x'), /answered no request/);
    assert.ok(ended);
    await assert.rejects(worker.sendLine('y'), /unavailable/);
});
