const test = require('node:test');
const assert = require('node:assert/strict');
const { execFileSync, spawnSync } = require('node:child_process');
const { join } = require('node:path');
const { readTree, builtTool, startCanvasServer } = require('./support.js');
const manifest = require('../fixtures/fold-lab/capabilities.json');

const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');
const samples = readTree(join(__dirname, '../fixtures/fold-lab/sample'));

function request(origin, body) {
    return fetch(origin + '/fold-lab/run', {
        method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify(body),
    });
}

test('folding lab capabilities cover the entire worked project', () => {
    assert.deepEqual(Object.keys(samples).sort(), [...manifest.files].sort());
    assert.ok(manifest.files.includes(manifest.initialFile));
    const keys = new Set(manifest.controls.map(({ key }) => key));
    for (const { levelControl } of manifest.actions) {
        if (levelControl) assert.ok(keys.has(levelControl));
    }
});

test('folding lab scenarios exercise the shared CLI tool and each configured API mode', {
    skip: !exe && 'build the native CLI',
}, async (t) => {
    const origin = await startCanvasServer(t, exe);
    assert.equal((await fetch(origin + '/fold-lab.html')).status, 200);
    const response = await fetch(origin + '/fold-lab/capabilities');
    assert.equal(response.status, 200);
    const { choices, scenarios } = await response.json();
    const modes = choices.modes.filter((mode) => mode.available).map((mode) => mode.value);
    assert.ok(modes.includes('cli'));
    for (const { label, request: input, expect } of scenarios) {
        const direct = JSON.parse(execFileSync(exe, ['fold', '--request'], {
            input: JSON.stringify({ ...input, text: samples[input.path] }),
        }));
        assert.ok(direct.rows.some((row) => row.kind === expect.kind &&
            (expect.line === undefined || row.line === expect.line) && row.text.includes(expect.contains)), label);
        assert.equal(direct.path, input.path);
        assert.ok(direct.rendered.includes(expect.contains), label);
        for (const mode of modes) {
            const answer = await request(origin, { ...input, mode });
            assert.equal(answer.status, 200, mode + ' · ' + label);
            assert.deepEqual(await answer.json(), direct);
        }
    }
    const [scenario] = scenarios;
    const input = { ...scenario.request, mode: 'cli' };
    assert.equal((await request(origin, { ...input, path: '../capabilities.json' })).status, 400);
    assert.equal((await request(origin, { ...input, mode: 'constructor' })).status, 400);
    assert.equal((await request(origin, { ...input, budget: -1 })).status, 422);
    assert.equal((await request(origin, { ...input, level: 'unknown' })).status, 422);
    assert.equal((await request(origin, { ...input, padding: 'x'.repeat(33 * 1024) })).status, 400);
    assert.equal((await fetch(origin + '/fold-lab/run', { method: 'POST', body: '{}' })).status, 415);

    const detail = await request(origin, { ...input, level: 'line',
        requests: [{ target: '', kind: 'detail', level: 'full' }] });
    const detailed = await detail.json();
    assert.equal(detail.status, 200);
    assert.ok(detailed.rows.some((row) => row.kind === 'source' && row.text.includes('numbered =')));

    const invalid = spawnSync(exe, ['fold', '--request'], { input: '{', encoding: 'utf8' });
    assert.notEqual(invalid.status, 0);
    assert.match(invalid.stderr, /Expected a folding request object/);
});

test('opening the 2–5 row keeps the other sections folded', { skip: !exe && 'build the native CLI' }, async (t) => {
    const origin = await startCanvasServer(t, exe);
    const input = { mode: 'cli', path: 'src/routes.py', level: 'signatures' };
    const view = async (body) => (await request(origin, body)).json();
    const initial = await view(input);
    const row = initial.rows.find((row) => row.kind === 'fold' && row.first === 2 && row.last === 5);
    assert.equal(row.target, input.path);
    const open = await view({ ...input, requests: [{ kind: 'expand', target: row.first + '-' + row.last }] });
    assert.ok(open.rows.some((row) => row.kind === 'source' && row.line === 2));
    assert.deepEqual(open.rows.filter((row) => row.kind === 'fold'), initial.rows.filter((fold) => fold.kind === 'fold' && fold !== row));
    assert.deepEqual(await view({ ...input, requests: [] }), initial);
});

test('adjacent blank lines use one display row without changing source or fold coordinates', async () => {
    const { compactBlankRows } = await import('../src/fold-lab-rows.mjs');
    const source = (line, text = '') => ({ kind: 'source', line, text });
    const folded = { kind: 'fold', first: 6, last: 10, target: 'example' };
    const rows = [source(1), source(2, 'hello'), source(3, '\t '), source(4), source(5, 'world'),
        folded, source(11), source(15), source(16, 'other scope')];
    const compact = compactBlankRows(rows);
    assert.deepEqual(compact.map(({ row, first, last }) => [row.line ?? row.first, first, last]),
        [[2, 1, 4], [5, 5, 5], [6, 6, 11], [16, 15, 16]]);
    assert.deepEqual(compact[2].row, { kind: 'fold', first: 6, last: 10, target: 'example' });
    assert.equal(rows.length, 9);
    assert.deepEqual(compactBlankRows([source(1), source(2)]).map(({ first, last }) => [first, last]), [[1, 2]]);
});
