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

test('root-owned source gaps have an exact range, distinct from the file scope', { skip: !exe && 'build the native CLI' }, () => {
    const path = 'src/routes.py';
    const text = samples[path].replace('from pathlib import Path', 'project_version = 1');
    const view = (requests) => JSON.parse(execFileSync(exe, ['fold', '--request'], {
        input: JSON.stringify({ path, text, level: 'signatures', structure: true, requests }),
    }));
    const initial = view([]);
    const row = initial.rows.find((row) => row.kind === 'fold' && row.first === 2 && row.last === 5);
    assert.equal(row.target, path);
    assert.equal(row.role, 'file-content');
    const open = view([{ kind: 'expand', target: row.first + '-' + row.last }]);
    assert.ok(open.rows.some((row) => row.kind === 'source' && row.line === 3));
    assert.deepEqual(open.rows.filter((row) => row.kind === 'fold'), initial.rows.filter((fold) => fold.kind === 'fold' && fold !== row));
    assert.deepEqual(view([]), initial);
});

test('the Route outline exposes imports and class members with planner addresses', { skip: !exe && 'build the native CLI' }, async (t) => {
    const origin = await startCanvasServer(t, exe);
    const input = { mode: 'cli', path: 'src/routes.py', level: 'signatures', structure: true };
    const view = async (body) => (await request(origin, body)).json();
    const initial = await view(input);
    assert.match(initial.structure.provider, /^treesitter-python@/);
    assert.deepEqual(initial.structure.scopes.filter(({ parent }) => parent === undefined).map(({ name }) => name),
        ['#docstring', '#imports', 'Route', 'read_route']);
    assert.ok(initial.rows.some((row) => row.kind === 'source' && row.line === 3 && row.text.includes('from pathlib')));
    const index = initial.structure.scopes.findIndex((scope) => scope.target === 'Route');
    const members = initial.structure.scopes.filter((scope) => scope.parent === index);
    assert.deepEqual(members.map(({ name }) => name), ['__init__', 'itinerary', 'reverse']);
    const detailed = await view({ ...input, requests: [{ kind: 'detail', target: 'Route' }] });
    assert.ok(detailed.rows.some((row) => row.kind === 'source' && row.line === 11 && row.text.includes('def itinerary')));
    const { combineSignatureRows } = await import('../src/fold-lab-rows.mjs');
    const compact = combineSignatureRows(detailed.rows, detailed.structure.scopes);
    const itinerary = compact.find((row) => row.kind === 'fold' && row.target === members[1].target);
    assert.equal(itinerary.displayFirst, 11);
    assert.equal(itinerary.first, 12);
    assert.match(itinerary.signature, /def itinerary/);
    const read = compact.find((row) => row.target === 'read_route');
    assert.equal(read.displayFirst, 23);
    assert.equal(read.first, 24);
    assert.match(read.signature, /def read_route/);
    if (process.env.SUB0CANVAS_SDK_PYTHON) {
        assert.deepEqual(await view({ ...input, mode: 'python' }), initial);
    }
    const cmake = await view({ ...input, path: 'cmake/Routes.cmake' });
    assert.match(cmake.structure.provider, /^treesitter-cmake@/);
    assert.ok(cmake.structure.scopes.some((scope) => scope.name === 'add_route_tests'));
    const markdown = await view({ ...input, path: 'README.md' });
    assert.ok(markdown.structure.scopes.some((scope) => scope.name.includes('Run the tests')));
});

test('adjacent blank lines use one display row without changing source or fold coordinates', async () => {
    const { compactBlankRows } = await import('../src/fold-lab-rows.mjs');
    const source = (line, text = '') => ({ kind: 'source', line, text });
    const folded = { kind: 'fold', first: 6, last: 10, target: 'example' };
    const rows = [source(1), source(2, 'hello'), { kind: 'fold', first: 3, last: 4, blank: true }, source(5, 'world'),
        folded, source(11), source(15), source(16, 'other scope')];
    const compact = compactBlankRows(rows);
    assert.deepEqual(compact.map(({ row, first, last }) => [row.line ?? row.first, first, last]),
        [[2, 1, 4], [5, 5, 5], [6, 6, 11], [16, 15, 16]]);
    assert.deepEqual(compact[2].row, { kind: 'fold', first: 6, last: 10, target: 'example' });
    assert.equal(rows.length, 8);
    assert.deepEqual(compactBlankRows([source(1), source(2)]).map(({ first, last }) => [first, last]), [[1, 2]]);
});

test('short body threshold and ordered one-line summaries apply to named scopes', { skip: !exe && 'build the native CLI' }, async (t) => {
    const origin = await startCanvasServer(t, exe);
    const input = { mode: 'cli', path: 'src/routes.py', level: 'signatures', structure: true };
    const evaluate = async (fields) => (await request(origin, { ...input, ...fields })).json();
    const more = { kind: 'detail', target: 'Route' };
    const detailed = await evaluate({ requests: [more] });
    const init = detailed.structure.scopes.find((scope) => scope.name === '__init__');
    assert.ok(detailed.rows.some((row) => row.kind === 'fold' && row.target === init.target && row.first === 8 && row.last === 9));
    const opened = await evaluate({ autoExpandBodyLines: 2, requests: [more] });
    assert.equal(opened.rows.some((row) => row.kind === 'fold' && row.target === init.target), false);
    assert.ok(opened.rows.some((row) => row.kind === 'source' && row.line === 8));
    assert.ok(opened.rows.some((row) => row.kind === 'fold' && row.first === 18 && row.last === 20));

    const collapseRequest = { autoExpandBodyLines: 2, requests: [more, { kind: 'expand', target: '12-15' },
        { kind: 'summary', target: 'Route', level: 'line' }] };
    const collapsed = await evaluate(collapseRequest);
    assert.ok(collapsed.rows.some((row) => row.kind === 'fold' && row.target === 'Route' && row.first === 6 && row.last === 20 && row.level === 'line'));
    assert.equal(collapsed.rows.some((row) => row.kind === 'source' && row.line >= 6 && row.line <= 20), false);
    assert.ok(collapsed.rows.some((row) => row.kind === 'fold' && row.target === 'read_route' && row.first === 24));

    const oneMethod = { kind: 'summary', target: init.target };
    const fromFull = await evaluate({ level: 'full', autoExpandBodyLines: 2, requests: [oneMethod] });
    assert.deepEqual(fromFull.rows.filter((row) => row.kind === 'fold').map(({ first, last }) => [first, last]), [[7, 9]]);
    const expandedAgain = await evaluate({ level: 'full', requests: [oneMethod, { kind: 'expand', target: '' }] });
    assert.ok(expandedAgain.rows.every((row) => row.kind === 'source'));
    assert.equal((await request(origin, { ...input, autoExpandBodyLines: -1 })).status, 422);
    if (process.env.SUB0CANVAS_SDK_PYTHON) {
        assert.deepEqual(await evaluate({ mode: 'python', autoExpandBodyLines: 2, requests: [more] }), opened);
        assert.deepEqual(await evaluate({ ...collapseRequest, mode: 'python' }), collapsed);
    }
});

test('root Unfold shows context while Full unfold opens descendants recursively', { skip: !exe && 'build the native CLI' }, async (t) => {
    const origin = await startCanvasServer(t, exe);
    const input = { mode: 'cli', path: 'src/routes.py', level: 'line', structure: true };
    const view = async (requests, budget) => (await request(origin, { ...input, requests, budget })).json();
    const unfold = { kind: 'detail', target: '' };
    const context = await view([unfold], 1);
    assert.ok(context.rows.some((row) => row.kind === 'source' && row.line === 3));
    assert.ok(context.rows.some((row) => row.kind === 'fold' && row.target === 'Route' && row.first === 6 && row.last === 20));
    assert.ok(context.rows.some((row) => row.kind === 'fold' && row.target === 'read_route' && row.first === 24));
    const more = await view([unfold, unfold, unfold]);
    assert.ok(more.rows.some((row) => row.kind === 'fold' && row.first === 12));
    assert.ok(more.rows.some((row) => row.kind === 'notice' && row.text.includes('unfold a child')));

    const full = { kind: 'expand', target: '' };
    assert.ok((await view([unfold, full], 65536)).rows.every((row) => row.kind === 'source'));
    for (const whole of [full, { kind: 'summary', target: '', level: 'full' }]) {
        assert.ok((await view([unfold, whole], 1)).rows.some((row) => row.kind === 'notice' && row.text.includes('budget')));
    }
});

test('folding back the file restores its previous summary after unfolding descendants', { skip: !exe && 'build the native CLI' }, async (t) => {
    const { foldBackActions, foldBackFileActions } = await import('../src/fold-lab-actions.mjs');
    const origin = await startCanvasServer(t, exe);
    const path = 'src/routes.py';
    const input = { mode: 'cli', path, level: 'line', structure: true };
    const view = async (applied) => (await request(origin, { ...input, requests: applied.map(({ action }) => action) })).json();
    const action = (target, first, last) => ({ action: { kind: 'detail', target }, range: { first, last } });
    const initial = await view([]);
    const itinerary = initial.structure.scopes.find(({ name }) => name === 'itinerary');
    const opened = [action(path, 1, 26), action('Route', 6, 20), action(itinerary.target, 11, 15), action('read_route', 23, 26)];
    assert.ok((await view(opened)).rows.some((row) => row.kind === 'source' && row.line === 12));
    const classClosed = foldBackActions(opened, 1, path);
    assert.deepEqual(classClosed, [opened[0], opened[3]]);
    const rows = (await view(classClosed)).rows;
    assert.ok(rows.some((row) => row.kind === 'fold' && row.target === 'Route'));
    assert.ok(rows.some((row) => row.kind === 'source' && row.line === 24));
    assert.deepEqual(await view(foldBackActions(opened, 0, path)), initial);
    assert.deepEqual(foldBackActions([opened[3], ...opened], 1, path), [opened[3]]);
    assert.deepEqual(foldBackActions([{ action: { kind: 'expand', target: '' } }, ...opened.slice(1)], 0, path), []);
    assert.deepEqual(foldBackFileActions(opened.slice(1), path), []);
    const summary = { action: { kind: 'summary', target: path, level: 'signatures' } };
    assert.deepEqual(foldBackFileActions([summary, ...opened.slice(1)], path), [summary]);
});
