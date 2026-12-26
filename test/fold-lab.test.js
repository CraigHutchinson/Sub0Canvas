const test = require('node:test');
const assert = require('node:assert/strict');
const { execFileSync, spawnSync } = require('node:child_process');
const path = require('node:path');
const fs = require('node:fs');
const os = require('node:os');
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

test('the raw folding request reproduces the canvas output', { skip: !exe && 'build the native CLI' }, async (t) => {
    const origin = await startCanvasServer(t, exe);
    const { choices } = await (await fetch(origin + '/fold-lab/capabilities')).json();
    const input = { path: 'src/routes.py', level: 'signatures', budget: 65536, structure: true,
        textFormat: 'ranges', lineNumbers: 'nonWhitespace',
        requests: [{ target: 'src/routes.py#Route/*', fold: 'full' }] };
    const direct = { ...input, text: samples[input.path] };
    const expected = JSON.parse(execFileSync(exe, ['fold', '--request'], { input: JSON.stringify(direct) }));
    for (const { value: mode } of choices.modes.filter(({ available }) => available)) {
        const response = await request(origin, { ...input, mode, inspect: true, autoExpandBodyLines: 0 });
        assert.equal(response.status, 200);
        const { result, invocation } = await response.json();
        assert.equal(invocation.command, mode === 'cli' ? 'sub0canvas fold --request < request.json' :
            'sub0canvas.fold_json(request_json)');
        assert.deepEqual(invocation.request, direct);
        assert.deepEqual(result, expected);
        assert.match(result.rendered, /^6-20\| class Route/m);
        assert.doesNotMatch(result.rendered, /^ +2\|/m);
        const positive = await request(origin, { ...input, mode, inspect: true, autoExpandBodyLines: 2 });
        assert.equal((await positive.json()).invocation.request.autoExpandBodyLines, 2);
    }
});

test('the budget caps initial full views, local expansions, and selected spans', { skip: !exe && 'build the native CLI' }, async (t) => {
    const path = 'src/routes.py';
    const input = { path, text: samples[path], level: 'full', structure: true, textFormat: 'ranges', lineNumbers: 'all' };
    const direct = (fields) => JSON.parse(execFileSync(exe, ['fold', '--request'], {
        input: JSON.stringify({ ...input, ...fields }),
    }));
    const origin = await startCanvasServer(t, exe);
    const { choices } = await (await fetch(origin + '/fold-lab/capabilities')).json();
    for (const budget of [0, 1]) {
        const minimal = direct({ budget });
        assert.equal(minimal.structure.level, 'line');
        assert.deepEqual(minimal.rows.filter((row) => row.kind !== 'notice').map(({ kind, first, last }) => [kind, first, last]),
            [['fold', 1, 26]]);
        assert.ok(minimal.rows.some((row) => row.kind === 'notice' && row.text.includes('budget')));
        const { text, ...fields } = input;
        for (const { value: mode } of choices.modes.filter(({ available }) => available))
            assert.deepEqual(await (await request(origin, { ...fields, budget, mode })).json(), minimal);
    }
    const reveals = { level: 'context', requests: [{ target: path + '#Route/**', fold: 'full' }, { reveal: '22-26' }] };
    const within = (view, budget) => {
        const text = view.rendered.split('\n').filter((line) => line && !line.startsWith('(')).join('\n') + '\n';
        assert.ok(Buffer.byteLength(text) <= budget, text);
    };
    for (const budget of [125, 320]) {
        within(direct({ budget }), budget);
        within(direct({ ...reveals, budget }), budget);
    }
    const selection = [{ first: 3, last: 3, level: 'full' }, { first: 11, last: 13, level: 'full' }];
    const restricted = direct({ selection, budget: 1 });
    assert.deepEqual(restricted.rows.filter((row) => row.kind !== 'notice').map(({ kind, first, last }) => [kind, first, last]),
        [['fold', 3, 3], ['fold', 11, 13]]);
    const justOneLine = direct({ selection: selection.slice(0, 1), budget: 32 });
    assert.deepEqual(justOneLine.rows, [{ kind: 'source', line: 3, text: 'from pathlib import Path' }]);
    within(justOneLine, 32);
});

test('budget reclamation preserves the requested body in file and saved projections', { skip: !exe && 'build the native CLI' }, async (t) => {
    const origin = await startCanvasServer(t, exe);
    const path = 'src/routes.py';
    const input = { path, level: 'full', budget: 310, textFormat: 'ranges', budgetAudit: true,
        requests: [{ target: path + '#Route/itinerary', fold: 'full' }] };
    const { choices } = await (await fetch(origin + '/fold-lab/capabilities')).json();
    const check = (view) => {
        assert.ok(view.rows.some(({ kind, line }) => kind === 'source' && line === 12));
        assert.ok(view.rows.some(({ kind, first, last }) => kind === 'fold' && (last < 11 || first > 15)));
        assert.ok(view.budgetAudit.finalBytes <= input.budget);
        assert.ok(view.budgetAudit.reductions.every(({ requestOrder }) => requestOrder === 0));
        assert.equal(view.budgetAudit.reductions.reduce((bytes, change) => bytes - change.bytesBefore + change.bytesAfter,
            view.budgetAudit.requestedBytes), view.budgetAudit.finalBytes);
    };
    for (const { value: mode } of choices.modes.filter(({ available }) => available))
        check(await (await request(origin, { ...input, mode })).json());
    const projected = JSON.parse(execFileSync(exe, ['fold', '--request'], { input: JSON.stringify({
        ...input, text: samples[path], selection: [{ first: 1, last: 5, level: 'full' }, { first: 8, last: 22, level: 'full' }],
    }) }));
    check(projected);
    assert.ok(projected.rows.every((row) => row.kind !== 'fold' || row.last <= 5 || row.first >= 8));
});

test('terminal words and compact interchange produce the same view', { skip: !exe && 'build the native CLI' }, async (t) => {
    const { foldActionInput, foldTerminalCommand } = require('../src/fold-model.js');
    const path = 'src/routes.py';
    const file = 'fixtures/fold-lab/sample/' + path;
    const origin = await startCanvasServer(t, exe);
    const { choices } = await (await fetch(origin + '/fold-lab/capabilities')).json();
    const input = { path, level: 'context', budget: 65536, textFormat: 'ranges', lineNumbers: 'folds', autoExpandBodyLines: 2 };
    const children = foldActionInput(path, { kind: 'setFoldLevel', target: 'Route', level: 'names', scope: 'children' });
    const reveal = foldActionInput(path, { kind: 'revealSourceRange', target: '12-13' });
    const requests = [children, reveal];
    assert.deepEqual(requests, [{ target: path + '#Route/*', fold: 'names' }, { reveal: '12-13' }]);
    assert.equal(foldTerminalCommand({ ...input, requests }), 'sub0canvas fold ' + path +
        " context --root fixtures/fold-lab/sample --fold '" + path + "#Route/*' names --reveal 12-13 --format ranges --line-numbers folds --budget 65536 --short-bodies 2");
    const cli = (args) => execFileSync(exe, ['fold', file, ...args], { encoding: 'utf8' }).replaceAll('\r\n', '\n');
    assert.equal(cli(['context']), cli([]));
    const terminal = cli(['context', '--fold', file + '#Route/*', 'names', '--reveal', '12-13',
        '--format', 'ranges', '--line-numbers', 'folds', '--budget', '65536', '--short-bodies', '2']);
    for (const { value: mode } of choices.modes.filter(({ available }) => available)) {
        const replay = await request(origin, { ...input, mode, requests });
        assert.equal(replay.status, 200, mode);
        assert.equal((await replay.json()).rendered, terminal, mode);
        const render = async (requests) => (await request(origin, { ...input, mode, structure: true, requests })).json();
        const base = await render([]);
        const line = await render([{ target: path, fold: 'line' }]);
        const rooted = execFileSync(exe, ['fold', path, 'context', '--root', 'fixtures/fold-lab/sample', '--fold', path, 'line',
            '--format', 'ranges', '--line-numbers', 'folds', '--short-bodies', '2'], { encoding: 'utf8' }).replaceAll('\r\n', '\n');
        assert.equal(rooted, line.rendered);
        const direct = await render([{ target: path + '#*', fold: 'line' }]);
        assert.equal(direct.structure.level, base.structure.level);
        assert.equal(direct.structure.scopes.find(({ name }) => name === 'Route').level, 'line');
        const recursive = await render([{ target: path + '#**', fold: 'full' }]);
        assert.equal(recursive.structure.level, 'full');
        assert.ok(recursive.structure.scopes.every(({ level }) => level === 'full'));
        assert.deepEqual(recursive, await render([{ kind: 'setFoldLevel', target: path, scope: 'subtree', level: 'full' }]));
        assert.equal((await request(origin, { ...input, mode,
            requests: [{ ...children, scope: 'target' }] })).status, 422);
    }
});

test('raw line numbers vary without changing the folded rows', { skip: !exe && 'build the native CLI' }, () => {
    const path = 'src/routes.py';
    const render = (fields) => JSON.parse(execFileSync(exe, ['fold', '--request'], {
        input: JSON.stringify({ path, text: samples[path], level: 'signatures', ...fields }),
    }));
    const original = render({});
    const all = render({ textFormat: 'ranges', lineNumbers: 'all' });
    const folds = render({ textFormat: 'ranges', lineNumbers: 'folds' });
    assert.deepEqual(all.rows, original.rows);
    assert.deepEqual(folds.rows, original.rows);
    assert.match(original.rendered, /\.\.\. \(15 lines folded: 6-20;/);
    assert.match(all.rendered, /^ +2\| $/m);
    assert.match(folds.rendered, /^from pathlib import Path$/m);
    assert.match(folds.rendered, /^6-20\| class Route/m);
    assert.doesNotMatch(folds.rendered, /^ +[0-9]+\|/m);
    const revealed = render({ requests: [{ kind: 'revealSourceRange', target: '8-9' }] });
    assert.ok(revealed.rows.some((row) => row.kind === 'source' && row.line === 8));
    const invalid = render({ requests: [{ kind: 'revealSourceRange', target: 'Route' }] });
    assert.match(invalid.rendered, /expected a source range/);
    assert.deepEqual(invalid.rows.slice(0, -1), original.rows);
});

test('compact replay drops cancelled settings and preserves hidden child choices', { skip: !exe && 'build the native CLI' }, async (t) => {
    const { compactFoldRequests } = require('../src/fold-model.js');
    const origin = await startCanvasServer(t, exe);
    const path = 'src/routes.py';
    const view = async (requests) => (await request(origin, { path, mode: 'cli', level: 'signatures', structure: true, requests })).json();
    const base = await view([]);
    const member = base.structure.scopes.find(({ name }) => name === '__init__').target;
    const set = (target, level, scope = 'target') => ({ kind: 'setFoldLevel', target, level, scope });
    const roundTrip = [set(path, 'full'), set(path, 'signatures')];
    const compact = async (requests, projected) => {
        const expected = await view(requests);
        return compactFoldRequests(requests, path, async (candidate) =>
            JSON.stringify(await view(candidate)) === JSON.stringify(expected), { projected });
    };
    assert.deepEqual(await compact(roundTrip), []);
    const finalChild = set(member, 'full');
    const collapsed = set('Route', 'line');
    const history = [set('Route', 'declarations'), set(member, 'line'), finalChild, collapsed];
    assert.deepEqual(await compact(history), [finalChild, collapsed]);
    assert.deepEqual(await compact(history, true), [finalChild, collapsed]);
    const refused = [set(path, 'line'), set(path, 'full')];
    const low = async (requests) => (await request(origin, {
        path, mode: 'cli', level: 'signatures', budget: 1, structure: true, requests,
    })).json();
    const expected = JSON.stringify(await low(refused));
    assert.deepEqual(await compactFoldRequests(refused, path, async (candidate) =>
        JSON.stringify(await low(candidate)) === expected), [refused[1]]);
});

test('root-owned source gaps have an exact range, distinct from the file scope', { skip: !exe && 'build the native CLI' }, () => {
    const path = 'src/routes.py';
    const text = samples[path].replace('from pathlib import Path', 'assert Path');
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
    const { combineSignatureRows } = require('../src/fold-model.js');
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
    const { compactBlankRows } = require('../src/fold-model.js');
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
    const context = await view([unfold], 65536);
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
    const { foldBackActions, foldBackFileActions } = require('../src/fold-model.js');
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

test('signed adjustments follow logical levels across Python, CMake and Markdown', { skip: !exe && 'build the native CLI' }, async (t) => {
    const origin = await startCanvasServer(t, exe);
    for (const path of ['src/routes.py', 'cmake/Routes.cmake', 'README.md']) {
        const apply = async (requests, budget) => (await request(origin, {
            mode: 'cli', path, level: 'line', structure: true, requests, budget,
        })).json();
        const root = (steps) => ({ kind: 'adjust', target: '', steps });
        const names = await apply([root(1)]);
        assert.ok(names.rows.some((row) => row.target === path && row.first === 1 && row.level === 'names'), path);
        const signatures = await apply([root(2)]);
        assert.ok(signatures.rows.some((row) => row.kind === 'source' || (row.kind === 'fold' && row.target !== path)), path);
        assert.deepEqual((await apply([root(2), root(-1)])).rows, names.rows, path);
        const full = await apply([root(4)]);
        assert.ok(full.rows.every((row) => row.kind === 'source'), path);
        assert.ok((await apply([root(4)], 1)).rows.some((row) => row.kind === 'notice' && row.text.includes('budget')), path);
        assert.ok((await apply([root(-4)])).rows.some((row) => row.level === 'line'), path);
    }
    const range = await request(origin, { mode: 'cli', path: 'src/routes.py', level: 'line',
        requests: [{ kind: 'adjust', target: '12-15', steps: -1 }] });
    assert.ok((await range.json()).rows.some((row) => row.kind === 'notice' && row.text.includes('named scope')));
});

test('Markdown local prose and child headings have separate detail, even at a coextensive root', { skip: !exe && 'build the native CLI' }, async () => {
    const path = 'one.md';
    const text = '# Guide\nIntro paragraph.\nAnother introduction.\n\n## Examples\nExample one.\nExample two.\nExample three.\n';
    const view = (requests, selection) => JSON.parse(execFileSync(exe, ['fold', '--request'], {
        input: JSON.stringify({ path, text, level: 'line', structure: true, requests, selection }),
    }));
    const outline = view([]).structure;
    const [guide, examples] = outline.scopes;
    assert.equal(guide.first, 1);
    assert.equal(guide.last, outline.lines);
    assert.equal(examples.parent, 0);
    const declarations = { kind: 'summary', target: path, level: 'declarations' };
    const child = { kind: 'summary', target: guide.target, level: 'line' };
    const raised = view([declarations]);
    assert.ok(raised.rows.some((row) => row.kind === 'source' && row.text === 'Intro paragraph.'));
    assert.ok(raised.rows.some((row) => row.kind === 'fold' && row.target === examples.target));
    assert.ok(view([declarations, child, { kind: 'adjust', target: path, steps: -2 }]).rows.some(
        (row) => row.kind === 'fold' && row.target === path && row.level === 'names'));
    const mixed = [{ first: 1, last: 4, level: 'line' }, { first: 5, last: outline.lines, level: 'signatures' }];
    assert.ok(view([{ kind: 'adjust', target: guide.target, steps: 1 }], mixed).rows.some(
        (row) => row.kind === 'notice' && row.text.includes('mixed-detail')));
    assert.equal(view([{ kind: 'adjust', target: guide.target, steps: 1, fromLevel: 'line' }], mixed).rows.some(
        (row) => row.kind === 'notice'), false);

    const { foldBackActions } = require('../src/fold-model.js');
    const range = { first: 1, last: outline.lines };
    const parent = { action: { target: 'parent' }, range, parents: [] };
    const nested = { action: { target: 'nested' }, range, parents: ['parent'] };
    assert.deepEqual(foldBackActions([nested, parent], 0, path), [parent]);
    assert.deepEqual(foldBackActions([parent, nested], 0, path), []);
});

test('application scope preserves hidden child levels and adjusts them from one baseline', { skip: !exe && 'build the native CLI' }, async (t) => {
    const origin = await startCanvasServer(t, exe);
    const path = 'src/routes.py';
    const evaluate = async (requests, mode = 'cli', budget) => (await request(origin, {
        mode, path, level: 'signatures', structure: true, requests, budget,
    })).json();
    const base = await evaluate([]);
    const init = base.structure.scopes.find(({ name }) => name === '__init__');
    const itinerary = base.structure.scopes.find(({ name }) => name === 'itinerary');
    const reverse = base.structure.scopes.find(({ name }) => name === 'reverse');
    const set = (target, level, apply = 'target') => ({ kind: 'summary', target, level, apply });
    const edits = [set('Route', 'line'), set(init.target, 'names'), set(itinerary.target, 'declarations'),
        { kind: 'adjust', target: 'Route', steps: 1, apply: 'children' }];
    const level = (result, target) => result.structure.scopes.find((scope) => scope.target === target).level;
    const hidden = await evaluate(edits);
    assert.equal(level(hidden, 'Route'), 'line');
    assert.equal(level(hidden, init.target), 'signatures');
    assert.equal(level(hidden, itinerary.target), 'full');
    const result = (view, target) => view.structure.scopes.find((scope) => scope.target === target).levelResult;
    assert.deepEqual(result(hidden, itinerary.target), { requested: 'full', outcome: 'hiddenByAncestor' });
    assert.ok(hidden.rows.some((row) => row.kind === 'fold' && row.target === 'Route'));
    assert.equal(hidden.rows.some((row) => row.kind === 'source' && row.line === 12), false);
    const opened = await evaluate([...edits, set('Route', 'signatures')]);
    assert.ok(opened.rows.some((row) => row.kind === 'fold' && row.target === init.target));
    assert.ok(opened.rows.some((row) => row.kind === 'source' && row.line === 12));
    assert.equal(level(opened, itinerary.target), 'full');
    assert.deepEqual(result(opened, itinerary.target), { requested: 'full', effective: 'full', outcome: 'applied' });
    const subtree = await evaluate([...edits, set('Route', 'full', 'subtree')]);
    for (const target of ['Route', init.target, itinerary.target, reverse.target]) assert.equal(level(subtree, target), 'full');
    assert.ok(subtree.rows.some((row) => row.kind === 'fold' && row.target === 'read_route'));
    const refused = await evaluate([set('', 'full', 'subtree')], 'cli', 1);
    assert.deepEqual(refused.rows.filter((row) => row.kind !== 'notice').map(({ first, last, level }) => [first, last, level]),
        [[1, base.structure.lines, 'line']]);
    assert.ok(refused.rows.some((row) => row.kind === 'notice' && row.text.includes('budget')));
    assert.deepEqual(refused.structure.levelResult, { requested: 'full', effective: 'line', outcome: 'budgetRefused' });
    const reduced = await evaluate([set('Route', 'full', 'subtree')], 'cli', 1);
    assert.deepEqual(result(reduced, 'Route'), { requested: 'full', effective: 'line', outcome: 'budgetReduced' });
    if (process.env.SUB0CANVAS_SDK_PYTHON) assert.deepEqual(await evaluate(edits, 'python'), hidden);
});

test('level drag samples signed steps on independent level and application axes', async () => {
    const { levelDrag } = require('../src/fold-model.js');
    assert.equal(levelDrag(2, 1, 12, -14, 5, 3), undefined);
    assert.deepEqual(levelDrag(1, 0, 60, 30, 5, 3), { level: 3, apply: 1 });
    assert.deepEqual(levelDrag(2, 1, -32, 200, 5, 3), { level: 1, apply: 2 });
    assert.deepEqual(levelDrag(4, 0, 400, -400, 5, 3), { level: 4, apply: 0 });
});

test('a root on the fold request folds a project, a folder or a file as the anchor', { skip: !exe && 'build the native CLI' }, () => {
    const body = (name) => `int ${name}(int a)\n{\n    one();\n    two();\n    three();\n    return a;\n}\n`;
    const documents = ['src/core/math.cpp', 'src/core/vec.cpp', 'src/net/http.cpp', 'src/ui/button.cpp', 'README.md']
        .map((path) => ({ path, text: path.endsWith('.md') ? '# project\n' : body(path.replace(/\W/g, '_')) }));
    const fold = (fields) => JSON.parse(execFileSync(exe, ['fold', '--request'], { input: JSON.stringify({ documents, ...fields }) }));
    const project = fold({ root: '', level: 'names', requests: [{ target: 'src/core/', fold: 'declarations' }, { target: 'src/net/http.cpp', fold: 'full' }] });
    assert.equal(project.files, 5);
    assert.equal(project.read, 3, 'only the shown files are read');
    assert.ok(project.rows.some((row) => row.kind === 'tree' && row.text === 'src/ui/  1 file'), 'a closed folder is one row');
    assert.ok(project.rows.some((row) => row.kind === 'source' && row.path === 'src/net/http.cpp' && row.text.includes('three();')));
    assert.ok(!project.rows.some((row) => row.kind === 'source' && row.path === 'src/core/math.cpp' && row.text.includes('three();')));
    assert.equal(fold({ root: 'src/core/', level: 'signatures' }).rows[0].text, 'src/core/  2 files');
    const single = fold({ root: 'src/net/http.cpp', level: 'signatures' });
    assert.equal(single.rows[0].text, '=== src/net/http.cpp worktree ===');
    assert.equal(single.files, 1);
    assert.equal(spawnSync(exe, ['fold', '--request'], { input: JSON.stringify({ root: '', documents, level: 'nope' }), encoding: 'utf8' }).status !== 0, true);
});

test('the root view model: a request from levels, rows classified for drawing, levels folded back and read from a link', () => {
    const Fold = require('../src/fold-model.js');
    assert.deepEqual(Fold.rootRequest({ root: '', base: '', sets: [] }), { root: '', level: 'names', requests: [] });
    assert.deepEqual(Fold.rootRequest({ root: 'a', base: 'declarations', sets: [{ target: 'a/x.js', fold: 'full' }], budget: 4096 }),
        { root: 'a/', level: 'declarations', requests: [{ target: 'a/', fold: 'declarations', apply: 'subtree' }, { target: 'a/x.js', fold: 'full' }], budget: 4096 });

    const answer = { rows: [
        { path: './', kind: 'tree', role: 'folder', text: './  3 files' }, { path: 'a/', kind: 'tree', role: 'folder', text: 'a/  1 file' }, { path: 'a/x.js', kind: 'tree', role: 'openFile', text: '=== a/x.js worktree ===' },
        { path: 'a/x.js', kind: 'source', line: 1, text: 'x' }, { path: 'a/x.js', kind: 'fold', first: 2, last: 4, target: 'f', text: 'f', level: 'names' },
        { path: 'c/', kind: 'tree', role: 'folder', text: 'c/  2 files' }, { path: 'c/', kind: 'tree', role: 'run', text: '... 2 files: p .. q (c/)' },
        { path: 'b.js', kind: 'tree', role: 'openFile', text: '=== b.js worktree ===' }, { path: 'b.js', kind: 'notice', role: 'unavailable', text: '(source unavailable for b.js)' },
        { path: 'z.js', kind: 'tree', role: 'file', text: 'z.js' }] };
    const entries = Fold.rootEntries(answer);
    assert.deepEqual(entries.map((e) => [e.kind, e.path, e.depth, e.open]),
        [['folder', './', 0, true], ['folder', 'a/', 1, true], ['file', 'a/x.js', 2, true], ['source', 'a/x.js', 2, undefined], ['fold', 'a/x.js', 2, undefined],
            ['folder', 'c/', 1, true], ['run', 'c/', 1, undefined], ['file', 'b.js', 1, true], ['unread', 'b.js', 1, undefined], ['file', 'z.js', 1, false]]);
    assert.equal(Fold.rootEntries({ rows: [{ path: 'a/', kind: 'tree', role: 'folder', text: 'a/  1 file' }, { path: 'b.js', kind: 'tree', role: 'file', text: 'b.js' }] })[0].open, false, 'a folder with nothing under it is closed');

    // A later level on the same target replaces the earlier; folding a folder or file back takes what was set inside it away; Auto removes the setting.
    let sets = [];
    sets = Fold.setRootLevel(sets, { target: 'src/a.js', fold: 'declarations' });
    sets = Fold.setRootLevel(sets, { reveal: 'src/a.js#2-3' });
    sets = Fold.setRootLevel(sets, { target: 'src/a.js#f', fold: 'full' });
    sets = Fold.setRootLevel(sets, { target: 'lib/', fold: 'names', apply: 'subtree' });
    assert.equal(sets.length, 4);
    assert.deepEqual(Fold.setRootLevel(sets, { target: 'src/a.js', fold: 'line' }), [{ target: 'lib/', fold: 'names', apply: 'subtree' }, { target: 'src/a.js', fold: 'line' }]);
    assert.deepEqual(Fold.setRootLevel(sets, { target: 'src/', fold: 'line' }), [{ target: 'lib/', fold: 'names', apply: 'subtree' }, { target: 'src/', fold: 'line' }]);
    assert.deepEqual(Fold.setRootLevel(sets, { target: 'lib/', fold: '' }).length, 3);
    assert.deepEqual(Fold.setRootLevel(sets, { target: './', fold: 'line', apply: 'subtree' }), [{ target: './', fold: 'line', apply: 'subtree' }]);
    assert.deepEqual(Fold.setRootLevel(sets, { target: './', fold: '' }), []);
    assert.equal(Fold.setRootLevel(sets, { target: './', fold: 'names', apply: 'subtree' }).length, 5);
    assert.equal(Fold.setRootLevel(Array.from({ length: 70 }, (_, i) => ({ target: `f${i}.js`, fold: 'names' })), { target: 'g.js', fold: 'names' }).length, 64);

    assert.deepEqual(Fold.parseRootSets(JSON.stringify([{ target: 'a/', fold: 'names', apply: 'subtree' }, { reveal: 'a.js#1-2' }, { target: 'a', fold: 'huge' }, { reveal: 'nohash' }, 7, { target: 'b', fold: 'full', apply: 'all' }])),
        [{ target: 'a/', fold: 'names', apply: 'subtree' }, { reveal: 'a.js#1-2' }]);
    assert.deepEqual(Fold.parseRootSets('not json'), []);
    assert.deepEqual(Fold.parseRootSets('{"a":1}'), []);
    assert.ok(Fold.validFolder('src/core') && !Fold.validFolder('../x') && !Fold.validFolder('/x') && !Fold.validFolder('a//b') && !Fold.validFolder('a/') && !Fold.validFolder(''));
});

test('the view model classifies what the real tool answers by role, not by text', { skip: !exe && 'build the native CLI' }, () => {
    const Fold = require('../src/fold-model.js');
    // A name that starts like a notice, a run of files and a folder that is not there.
    const documents = [{ path: '(draft).js', text: 'x();\n' }, { path: 'core/a.js', text: 'function a() {\n    return 1;\n}\n' },
        ...Array.from({ length: 6 }, (_, i) => ({ path: `many/f${i}.txt`, text: '' }))];
    const requests = [{ target: '(draft).js', fold: 'line' }, { target: 'core/', fold: 'declarations' }, { target: 'many/f0.txt', fold: 'line' }, { target: 'gone/', fold: 'names' }];
    const answer = JSON.parse(execFileSync(exe, ['fold', '--request'], { input: JSON.stringify({ root: '', level: 'names', documents, requests }) }));
    const entries = Fold.rootEntries(answer);
    const of = (path) => entries.filter((entry) => entry.path === path).map((entry) => entry.kind);
    assert.equal(answer.read, 1, 'only the shown file');
    assert.deepEqual(of('(draft).js'), ['file']);
    assert.deepEqual(of('core/'), ['folder']);
    assert.deepEqual(of('many/'), ['folder', 'run']);
    assert.deepEqual(of('gone/'), ['notice']);
});

// The terminal is the product and the viewer draws it (docs/DECISIONS.md section 14): for the same repository and settings, the text the server hands the
// viewer is byte for byte what the command prints.
test('the server folds a repository into exactly the text the terminal prints', { skip: !exe && 'build the native CLI' }, async (t) => {
    await import('../tools/git-env.mjs');   // no repository is inherited from a hook
    const repo = fs.mkdtempSync(path.join(os.tmpdir(), 's0c-fold-'));
    t.after(() => fs.rmSync(repo, { recursive: true, force: true }));
    const write = (name, text) => { fs.mkdirSync(path.dirname(path.join(repo, name)), { recursive: true }); fs.writeFileSync(path.join(repo, name), text); };
    const git = (...args) => execFileSync('git', ['-C', repo, '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', ...args]);
    write('src/a.js', 'function a() {\n    one();\n    return 1;\n}\n');
    write('src/blob.bin', 'x\0y');
    write('docs/guide.md', '# Guide\n\ntext\n');
    git('init', '-q');
    git('add', '-A');
    git('commit', '-qm', 'one');
    write('src/new.js', 'function added() {\n    return 2;\n}\n');   // untracked: part of the working tree

    const origin = await startCanvasServer(t, exe, [], { SUB0CANVAS_REPOS: `probe=${repo}` });
    const rpc = async (body) => (await fetch(origin + '/rpc', { method: 'POST', headers: { 'content-type': 'application/json', origin },
        body: JSON.stringify({ schema: 'session-1', ...body }) })).json();
    const { session } = await rpc({ op: 'open' });
    const settings = [{ target: 'src/', fold: 'declarations' }, { target: 'src/a.js', fold: 'full' }];
    const flags = ['--fold', 'src/', 'declarations', '--fold', 'src/a.js', 'full'];
    for (const [pin, extra] of [['worktree', []], ['HEAD', ['--rev', 'HEAD']]]) {
        const { view } = await rpc({ op: 'view.open', session, repo: 'probe', pin });
        const reply = await rpc({ op: 'fold', session, view, request: { root: '', level: 'names', requests: settings } });
        const printed = execFileSync(exe, ['fold', '.', 'names', '--root', repo, ...flags, ...extra], { encoding: 'utf8' });
        assert.equal(reply.result.rendered, printed.replaceAll('\r\n', '\n'), pin);
        assert.match(printed, /one\(\);/);
        assert.equal(printed.includes('added'), pin === 'worktree');
        assert.match(printed, /\(source unavailable for src\/blob\.bin\)/, 'a binary file is named, never printed');
    }
    const run = (...args) => execFileSync(exe, ['fold', ...args], { encoding: 'utf8', cwd: os.tmpdir(), stdio: ['ignore', 'pipe', 'pipe'] });
    assert.match(run('.', 'line', '--root', repo, '--fold', 'nope.js', 'full', '--reveal', 'src/none.js#1-1'),
        /\(nope\.js is not in the view\)[\s\S]*\(src\/none\.js is not in the view\)|\(src\/none\.js is not in the view\)[\s\S]*\(nope\.js is not in the view\)/,
        'an address that names nothing is said, even when no file is opened');
    write('x#y/..cfg/a.js', 'function z() {\n    return 3;\n}\n');
    assert.match(run('.', 'line', '--root', repo, '--fold', 'x#y/', 'names'), /x#y\/\.\.cfg\//, 'a folder with # in its name');
    assert.match(run('x#y/..cfg', 'full', '--root', repo), /function z\(\)/, 'a folder whose name starts with two dots');
    const plain = fs.mkdtempSync(path.join(os.tmpdir(), 's0c-plain-'));
    t.after(() => fs.rmSync(plain, { recursive: true, force: true }));
    fs.writeFileSync(path.join(plain, 'big.js'), 'x();\n'.repeat(80000));
    assert.match(run(plain, 'full'), /source unavailable for .*big\.js/, 'outside git and outside this directory; a file too large is not printed');
    const refused = await rpc({ op: 'fold', session, view: 'v999', request: { root: '' } });
    assert.equal(refused.ok, false);
});
