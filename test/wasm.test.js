const test = require('node:test');
const assert = require('node:assert/strict');
const { existsSync } = require('node:fs');
const { execFileSync } = require('node:child_process');
const { join } = require('node:path');

const root = join(__dirname, '..');
const exe = process.env.SUB0CANVAS_EXE || join(root, 'build', 'default', 'sub0canvas');
const native = process.env.SUB0CANVAS_NATIVE_READER || join(root, 'build', 'default', 'native_block_reader');
const hasWasm = existsSync(join(root, 'out', 'wasm', 'reader.wasm')) && existsSync(join(root, 'out', 'wasm', 'reader.mjs'));
const hasFixtures = hasWasm && existsSync(exe) && existsSync(native);

test('outline loading bounds the frame and keeps its JSON fallback on the viewer origin', async () => {
    const { fallbackURL, readFrameResponse, sameOriginURL } = await import('../wasm/outline.mjs');
    const page = 'http://127.0.0.1/wasm/outline.html?bundle=%2Fsnapshot.json';
    assert.equal(fallbackURL(page).href, 'http://127.0.0.1/index.html?bundle=http%3A%2F%2F127.0.0.1%2Fsnapshot.json');
    assert.throws(() => sameOriginURL('https://example.invalid/frame', page), /this origin/);
    await assert.rejects(() => readFrameResponse(new Response(null, { status: 404 })), /could not load/);
    assert.deepEqual(await readFrameResponse(new Response(new Uint8Array([1, 2, 3]))), new Uint8Array([1, 2, 3]));
    const { MAX_FRAME } = await import('../wasm/reader.mjs');
    const chunk = new Uint8Array(MAX_FRAME / 2);
    let canceled = false;
    const oversized = new ReadableStream({ pull: (controller) => controller.enqueue(chunk), cancel: () => { canceled = true; } });
    await assert.rejects(() => readFrameResponse(new Response(oversized)), /too large/);
    assert.equal(canceled, true);
});

test('JSON outline validates its projection before exposing row windows', async () => {
    const { openJSON } = await import('../wasm/json.mjs');
    const row = { id: 'b1', path: 'src/café.cpp', name: 'test', signature: 'int test()', first: 1, last: 2 };
    const projection = { requested: 'a', indexed: 'a', ordinal: 0, historyCut: false, unknown: [], blocks: [row] };
    const encode = (value) => Buffer.from(JSON.stringify(value));
    const table = openJSON(encode(projection));
    assert.equal(table.count, 1);
    assert.deepEqual(table.window(0, 1), [row]);
    assert.deepEqual(table.window(1, 0), []);
    assert.throws(() => table.window(1, 1), RangeError);
    assert.throws(() => openJSON(encode({ ...projection, blocks: [{ ...row, last: 0 }] })), /invalid JSON block row/);
    assert.throws(() => openJSON(encode({ ...projection, unknown: [null] })), /invalid JSON block object/);
});

test('Wasm validates Git frames and agrees with native and JavaScript across row windows', { skip: !hasFixtures && 'build the SDK module and native CLI/reader' }, async () => {
    const { createReader, WINDOW } = await import('../wasm/reader.mjs');
    const { openReference } = await import('../wasm/reference.mjs');
    const { openJSON } = await import('../wasm/json.mjs');
    const { gitFrame, makeFrames } = await import('../wasm/fixtures.mjs');
    const { one, large } = makeFrames(exe);
    const repoFrame = gitFrame(exe, root, 'app');
    const reader = await createReader();
    try {
        for (const [bytes, expected] of [[one, 1], [large, 4800], [repoFrame, null]]) {
            const json = execFileSync(native, [], { input: bytes, maxBuffer: 16 * 1024 * 1024 });
            const rows = JSON.parse(json).blocks;
            const jsonTable = openJSON(json);
            assert.equal(jsonTable.count, rows.length);
            if (expected !== null) {
                assert.equal(rows.length, expected);
                assert.match(rows[0].path, /café\.cpp$/);
            }
            const reference = openReference(bytes);
            reader.copy(bytes);
            assert.equal(reference.count, rows.length);
            assert.equal(reader.validate(), rows.length);
            for (let first = 0; first < rows.length; first += WINDOW) {
                const count = Math.min(rows.length - first, WINDOW);
                assert.deepEqual(reader.window(first, count), rows.slice(first, first + count));
                assert.deepEqual(reference.window(first, count), rows.slice(first, first + count));
                assert.deepEqual(jsonTable.window(first, count), rows.slice(first, first + count));
            }
            assert.deepEqual(reader.window(rows.length, 0), []);
            assert.throws(() => reader.window(rows.length, 1), RangeError);
        }
        const changed = Buffer.from(one);
        changed[24] ^= 1;
        for (const bad of [changed, one.subarray(0, one.length - 1)]) {
            assert.throws(() => openReference(bad), /invalid native block table/);
            reader.copy(bad);
            assert.throws(() => reader.validate(), /invalid native block table/);
            assert.throws(() => reader.window(0, 1), RangeError);
        }
        // Expand the valid arena to force memory growth and verify that replacement uses fresh memory views.
        const grown = new Uint8Array(32 * 1024 * 1024);
        grown.set(one);
        const header = new DataView(grown.buffer);
        header.setUint32(16, grown.length - 32, true);
        header.setUint32(64, header.getUint32(64, true) + grown.length - one.length, true);
        const before = reader.memoryBytes();
        reader.copy(grown);
        assert.ok(reader.memoryBytes() > before);
        assert.equal(reader.validate(), 1);
        assert.deepEqual(reader.window(0, 1), openReference(one).window(0, 1));
    } finally {
        reader.release();
    }
    assert.throws(() => reader.window(0, 1), RangeError);
});
