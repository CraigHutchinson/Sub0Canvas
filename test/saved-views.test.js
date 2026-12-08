const test = require('node:test');
const assert = require('node:assert/strict');
const { execFileSync } = require('node:child_process');
const { mkdtemp, rm } = require('node:fs/promises');
const { tmpdir } = require('node:os');
const { join } = require('node:path');
const { startCanvasServer, builtTool } = require('./support.js');

const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');
const skip = !exe && 'build the native CLI';
const mount = 'sample';
const source = { mount, path: 'game/geometry.cpp', revision: 'source1', lines: 100000 };
const path = source.path;
const leaf = (first, last, level = 'full', pin = source.revision) => ({ op: 'range', mount, path, pin, first, last, level });
const operator = (op, left, right) => ({ op, left, right });
const simplify = (spans) => spans.map(({ first, last, level }) => [first, last, level]);

function direct(expression, options = {}) {
    return JSON.parse(execFileSync(exe, ['view'], { encoding: 'utf8', input: JSON.stringify({ files: [source], expression, ...options }) }));
}

test('saved-view algebra distinguishes additive imports, top-layer folding and exclusion', { skip }, () => {
    const a = operator('union', leaf(5, 30), leaf(50, 75, 'names'));
    const b = operator('union', leaf(20, 55, 'names'), leaf(70, 90));
    assert.deepEqual(simplify(direct(operator('union', a, b)).spans), [[5, 30, 'full'], [31, 69, 'names'], [70, 90, 'full']]);
    assert.deepEqual(simplify(direct(operator('intersection', a, b)).spans), [[20, 30, 'names'], [50, 55, 'names'], [70, 75, 'names']]);
    assert.deepEqual(simplify(direct(operator('difference', a, b)).spans), [[5, 19, 'full'], [56, 69, 'names']]);
    assert.deepEqual(simplify(direct(operator('difference', a, b), { domain: 'unfolded' }).spans), [[5, 30, 'full']]);
    assert.deepEqual(simplify(direct({ op: 'complement', universe: leaf(5, 26), right: leaf(10, 20) }).spans),
        [[5, 9, 'full'], [21, 26, 'full']]);
    const stack = { op: 'stack', layers: [{ expression: a }, { expression: b },
        { exclude: leaf(25, 34), expression: leaf(80, 82, 'line') }] };
    assert.deepEqual(simplify(direct(stack).spans),
        [[5, 19, 'full'], [20, 24, 'names'], [35, 69, 'names'], [70, 79, 'full'], [80, 82, 'line'], [83, 90, 'full']]);
    const independent = { op: 'stack', layers: [{ expression: leaf(5, 10) }, { expression: leaf(11, 15) }] };
    assert.deepEqual(simplify(direct(independent).spans), [[5, 15, 'full']]);
    assert.throws(() => direct(leaf(5, 10, 'full', 'different-source')), /Target pin differs/);
    const named = { op: 'block', mount, path, target: 'geometry::dot', level: 'full' };
    assert.deepEqual(simplify(direct(named, { files: [{ ...source, blocks: [{ target: named.target, first: 8, last: 11 }] }] }).spans),
        [[8, 11, 'full']]);
    assert.throws(() => direct(named, { files: [{ ...source, blocks: [
        { target: named.target, first: 8, last: 11 }, { target: named.target, first: 14, last: 17 },
    ] }] }), /ambiguous/);
    assert.throws(() => direct({ op: 'ref', revision: 'cycle' }, { refs: { cycle: { op: 'ref', revision: 'cycle' } } }), /Cyclic/);
});

test('deep stacks preserve canonical coverage and narrow folder queries visit only the selected files', { skip }, () => {
    const files = Array.from({ length: 6000 }, (_, index) => ({ ...source, path: 'library/' + index + '/utility.cpp' }));
    const exact = { op: 'folder', mount, path: 'library/10', level: 'full' };
    const sparse = direct(exact, { files });
    assert.equal(sparse.filesVisited, 1);
    assert.equal(sparse.spans[0].path, 'library/10/utility.cpp');
    const layers = Array.from({ length: 120 }, (_, i) => ({ expression: leaf(i * 50 + 1, i * 50 + 20) }));
    layers.push({ expression: leaf(51, 70, 'line'), exclude: leaf(101, 120) });
    const result = direct({ op: 'stack', layers });
    assert.equal(result.filesVisited, 122);
    assert.equal(result.spans.length, 119);
    assert.equal(result.spans[1].level, 'line');
});

async function environment(t) {
    const directory = await mkdtemp(join(tmpdir(), 'sub0canvas-views-'));
    // The server is stopped before its temporary registry is removed.
    const origin = await startCanvasServer(t, exe, [], { SUB0CANVAS_VIEW_CATALOG: directory });
    t.after(() => rm(directory, { recursive: true, force: true }));
    const call = async (session, op, input = {}, status = 200) => {
        const response = await fetch(origin + '/fold-lab/views', {
            method: 'POST', headers: { 'content-type': 'application/json',
                ...(session && { authorization: 'Bearer ' + session.token }) },
            body: JSON.stringify({ schema: 'saved-view-1', op, ...input }),
        });
        const value = await response.json();
        assert.equal(response.status, status, op + ' · ' + JSON.stringify(value));
        return value;
    };
    return { call, origin, directory };
}

test('two game contexts review or follow durable model and view publications independently', { skip }, async (t) => {
    const { call, origin } = await environment(t);
    const physics = await call(null, 'open');
    const renderer = await call(null, 'open');
    const resource = 'math-geometry';
    const model = 'geometry-index';
    assert.equal((await call(physics, 'list', { tag: 'game' })).entries.length, 2);
    const original = (await call(physics, 'get', { resource })).document;
    const geometry = (await call(physics, 'get', { resource: model })).document;
    await call(physics, 'attach', { resource });
    await call(renderer, 'attach', { resource });
    const local = (path) => ({ op: 'file', mount, path: 'game/' + path + '.cpp', level: 'signatures' });
    await call(physics, 'patch', { expression: local('physics') });
    await call(renderer, 'patch', { expression: local('rendering') });
    await call(renderer, 'policy', { resource: model, policy: 'auto' });
    const bookmark = (await call(physics, 'bookmark')).bookmark;
    const hidden = await call(null, 'open');
    await call(hidden, 'attach', { resource });
    await call(hidden, 'patch', { exclude: local('geometry') });
    const snapshot = await call(physics, 'heads');
    const stream = new AbortController();
    t.after(() => stream.abort());
    const url = new URL(origin + '/fold-lab/views/events');
    url.search = new URLSearchParams({ session: physics.token, key: physics.feed, cursor: snapshot.cursor, inline: '1' });
    const live = await fetch(url, { signal: stream.signal });
    assert.equal(live.headers.get('content-type'), 'text/event-stream');
    const published = (await call(renderer, 'publish-example', { resource: model, expected: geometry.revision })).document;
    const reader = live.body.getReader();
    const decoder = new TextDecoder();
    let frame = '';
    while (!frame.includes('\n\n')) frame += decoder.decode((await reader.read()).value, { stream: true });
    assert.match(frame, /event: changes/);
    assert.match(frame, new RegExp(published.revision));
    assert.match(frame, /"delta":/);
    const exact = await call(physics, 'definition-delta', { resource: model, from: geometry.revision, to: published.revision });
    assert.ok(exact.definition.entries.some((entry) => entry.key === 'projection'));
    stream.abort();

    const changes = await call(physics, 'changes', { cursor: snapshot.cursor, inline: true });
    assert.equal(changes.entries[0].delta.to, published.revision);
    await call(physics, 'ack', { cursor: changes.cursor });
    assert.deepEqual((await call(physics, 'changes')).entries, []);
    const preview = await call(physics, 'preview', { resource: model });
    assert.ok(preview.definition.entries.some((entry) => entry.key === 'projection'));
    assert.ok(preview.effective.entries.some((entry) => entry.after === null));
    const masked = await call(hidden, 'preview', { resource: model });
    assert.deepEqual(masked.effective.entries, []);
    assert.ok(masked.masked.entries.some((entry) => entry.path === path));
    assert.equal((await call(physics, 'refresh')).dependencies.find((item) => item.id === model).revision, geometry.revision);
    const followed = await call(renderer, 'refresh');
    assert.deepEqual(followed.followed, [{ id: model, revision: published.revision }]);
    assert.ok(followed.spans.some((span) => span.path === 'game/rendering.cpp'));
    await call(physics, 'accept', { resource: model, fingerprint: preview.fingerprint });
    assert.ok((await call(physics, 'evaluate')).spans.some((span) => span.path === 'game/physics.cpp'));
    await call(physics, 'restore', { bookmark });
    assert.equal((await call(physics, 'evaluate')).dependencies.find((item) => item.id === model).revision, geometry.revision);
    const projected = await call(physics, 'project', { path: 'game/geometry.cpp' });
    assert.ok(projected.rows.some((row) => row.text.includes('float dot')));
    const compactText = await call(physics, 'project', { path, textFormat: 'ranges', lineNumbers: 'folds' });
    assert.deepEqual(compactText.rows, projected.rows);
    assert.doesNotMatch(compactText.rendered, /^ +[0-9]+\|/m);
    assert.match(compactText.rendered, /float dot/);
    assert.deepEqual((await call(physics, 'project', { path: 'game/rendering.cpp' })).rows, []);

    const overlap = await call(physics, 'evaluate', { expression: operator('intersection',
        { op: 'ref', id: resource, revision: original.revision }, local('physics')) });
    assert.deepEqual(overlap.spans, []);
    if (process.env.SUB0CANVAS_SDK_PYTHON) {
        const cli = await call(physics, 'evaluate');
        const python = await call(physics, 'evaluate', { mode: 'python' });
        assert.deepEqual(python, cli);
        assert.deepEqual(await call(physics, 'project', { path, mode: 'python' }), projected);
    }
});

test('stale publish and preview are refused, and revocation hides revisions from other actors', { skip }, async (t) => {
    const { call } = await environment(t);
    const owner = await call(null, 'open');
    const observer = await call(null, 'open');
    const resource = 'my-geometry';
    const input = { format: 'canvas-view-1', id: resource, kind: 'view', name: 'Geometry', tags: ['game'],
        expression: { op: 'file', mount, path, level: 'full' } };
    const original = (await call(owner, 'publish', { resource, expected: null, document: input })).document;
    await call(observer, 'attach', { resource });
    const { cursor } = await call(observer, 'heads');
    const second = (await call(owner, 'publish', { resource, expected: original.revision, document: { ...input, name: 'Geometry 2' } })).document;
    const preview = await call(observer, 'preview', { resource });
    const third = (await call(owner, 'publish', { resource, expected: second.revision, document: { ...input, name: 'Geometry 3' } })).document;
    assert.equal((await call(owner, 'publish', { resource, expected: original.revision, document: input }, 409)).error.code, 'stale-head');
    assert.equal((await call(observer, 'accept', { resource, fingerprint: preview.fingerprint }, 409)).error.code, 'stale-review');
    const replay = await call(observer, 'changes', { cursor });
    assert.equal(replay.coalesced, true);
    assert.equal(replay.entries[0].revision, third.revision);
    assert.deepEqual((await call(observer, 'changes', { cursor: replay.cursor })).entries, []);
    await call(owner, 'publish', { resource, expected: third.revision, document: input, readers: [] });
    assert.deepEqual((await call(observer, 'changes', { cursor: replay.cursor })).entries, [{ id: resource, unavailable: true }]);
    await call(observer, 'get', { resource, revision: original.revision }, 404);
    await call(observer, 'project', { path }, 404);
    assert.equal((await call(observer, 'changes', { cursor: 'invalid' }, 410)).error.code, 'gone');
});

test('named utility layers can collapse one another or be combined additively', { skip }, async (t) => {
    const { call } = await environment(t);
    const session = await call(null, 'open');
    const file = (file, level) => ({ op: 'file', mount, path: 'game/' + file + '.cpp', level });
    const publish = async (id, expression) => (await call(session, 'publish', { resource: id, expected: null,
        document: { format: 'canvas-view-1', id, kind: 'view', name: id, tags: ['game'], expression } })).document;
    const math = await publish('math', operator('union', file('geometry', 'full'), file('physics', 'names')));
    const physics = await publish('physics', operator('union', file('geometry', 'names'), file('physics', 'full')));
    const reference = ({ id, revision }) => ({ op: 'ref', id, revision });
    const a = reference(math), b = reference(physics);
    const combined = await publish('context', operator('union', a, b));
    const layered = await publish('layered-context', { op: 'stack', layers: [{ expression: a }, { expression: b }] });
    assert.deepEqual((await call(session, 'evaluate', { expression: reference(combined) })).spans.map((span) => span.level), ['full', 'full']);
    assert.deepEqual((await call(session, 'evaluate', { expression: reference(layered) })).spans.map((span) => span.level), ['names', 'full']);

    const portable = (await call(session, 'export-definition', { resource: 'context' })).package;
    assert.equal(portable.dependencies.length, 2);
    const separate = await environment(t);
    const recipient = await separate.call(null, 'open');
    const installed = (await separate.call(recipient, 'import-definition', { resource: 'context', expected: null, package: portable })).document;
    assert.equal(installed.revision, combined.revision);
    assert.deepEqual((await separate.call(recipient, 'evaluate', { expression: reference(installed) })).spans.map((span) => span.level),
        ['full', 'full']);
});

test('reference and copy append share a workspace budget and diverge on publication', { skip }, async (t) => {
    const { call } = await environment(t);
    const owner = await call(null, 'open');
    const reference = await call(null, 'open');
    const snapshot = await call(null, 'open');
    const base = { path: 'src/routes.py', level: 'full' };
    const resource = 'append-context';
    const file = (path, level) => ({ op: 'file', mount, path, level });
    const publication = async (expression, expected = null) => (await call(owner, 'publish', {
        resource, expected, document: { format: 'canvas-view-1', id: resource, kind: 'view', name: resource,
            tags: ['workspace-example'], expression },
    })).document;
    const original = await publication(operator('union', file(path, 'full'), file(base.path, 'names')));
    assert.deepEqual((await call(reference, 'list', { tag: 'workspace-example' })).entries.map(({ id }) => id), [resource]);
    await call(reference, 'append', { resource, base, as: 'reference' });
    await call(snapshot, 'append', { resource, base, as: 'copy' });
    assert.deepEqual((await call(reference, 'heads')).heads.map(({ id }) => id), [resource]);
    assert.deepEqual((await call(snapshot, 'heads')).heads, []);
    const request = { path: base.path, budget: 250, textFormat: 'ranges', requests: [{ reveal: '12-15' }] };
    const first = await call(reference, 'project-workspace', request);
    assert.deepEqual(first.documents.map(({ path }) => path), [base.path, path]);
    assert.ok(first.documents[0].rows.some((row) => row.kind === 'source' && row.line === 12));
    assert.ok(first.documents[1].rows.some((row) => row.kind === 'fold'));
    assert.ok(first.budgetAudit.finalBytes <= request.budget);
    assert.deepEqual((await call(snapshot, 'project-workspace', request)).documents, first.documents);
    const switched = await call(reference, 'project-workspace', { ...request, path,
        requests: [{ reveal: '5-23' }], requestOrders: [1],
        otherActions: [{ path: base.path, requests: request.requests, requestOrders: [7] }] });
    assert.ok(switched.documents[0].rows.some((row) => row.kind === 'source' && row.line === 12));
    assert.ok(switched.budgetAudit.reductions.some((change) => change.path === path && change.requestOrder === 1));
    assert.ok(switched.budgetAudit.reductions.every((change) => change.requestOrder < 7));
    await call(reference, 'project-workspace', { ...request, requestOrders: [0] }, 422);
    assert.equal((await call(snapshot, 'evaluate')).spans.find((span) => span.path === base.path).level, 'full');
    const latest = await publication(file('game/rendering.cpp', 'full'), original.revision);
    assert.deepEqual((await call(reference, 'project-workspace', request)).documents, first.documents);
    const pending = await call(reference, 'preview', { resource });
    await call(reference, 'accept', { resource, fingerprint: pending.fingerprint });
    assert.deepEqual((await call(reference, 'project-workspace', request)).documents.map(({ path }) => path),
        [base.path, 'game/rendering.cpp']);
    assert.deepEqual((await call(snapshot, 'project-workspace', request)).documents, first.documents);

    const { bookmark } = await call(snapshot, 'bookmark');
    assert.deepEqual(bookmark.copies[0].origin, { id: resource, revision: original.revision });
    assert.deepEqual(bookmark.imports, []);
    assert.ok(bookmark.copies[0].spans.every((span) => !Object.hasOwn(span, 'text')));
    const tampered = structuredClone(bookmark);
    tampered.copies[0].spans[0].revision = latest.revision;
    await call(snapshot, 'restore', { bookmark: tampered }, 422);
    assert.deepEqual((await call(snapshot, 'project-workspace', request)).documents, first.documents);

    await call(owner, 'withdraw', { resource, expected: latest.revision });
    await call(reference, 'project-workspace', request, 404);
    await call(await call(null, 'open'), 'append', { resource, as: 'copy' }, 404);
    const separate = await environment(t);
    const reopened = await separate.call(null, 'open');
    await separate.call(reopened, 'restore', { bookmark });
    assert.deepEqual((await separate.call(reopened, 'project-workspace', request)).documents, first.documents);
    if (process.env.SUB0CANVAS_SDK_PYTHON)
        assert.deepEqual(await separate.call(reopened, 'project-workspace', { ...request, mode: 'python' }),
            await separate.call(reopened, 'project-workspace', request));
});

test('publications live in the catalog repository: a restarted server and /rpc read the same revisions', { skip }, async (t) => {
    const { call, directory } = await environment(t);
    const owner = await call(null, 'open');
    const resource = 'kept-view';
    const input = { format: 'canvas-view-1', id: resource, kind: 'view', name: 'Kept', tags: ['game'],
        expression: { op: 'file', mount, path, level: 'full' } };
    const first = (await call(owner, 'publish', { resource, expected: null, document: input })).document;
    const second = (await call(owner, 'publish', { resource, expected: first.revision, document: { ...input, name: 'Kept 2' } })).document;
    await call(owner, 'publish', { resource: 'secret-view', expected: null, document: { ...input, id: 'secret-view' }, readers: [] });
    const refs = (prefix) => execFileSync('git', ['-C', directory, 'for-each-ref', prefix], { encoding: 'utf8' }).trim().split('\n').filter(Boolean);
    assert.ok(refs('refs/sub0canvas').length > 0, 'what everyone may read is in the shared refs');
    assert.ok(refs('refs/sub0canvas-local').length > 0, 'what is restricted stays in the never-pushed ones');

    const origin = await startCanvasServer(t, exe, ['--as', 'person/reader'], { SUB0CANVAS_VIEW_CATALOG: directory });
    const rpc = async (request) => (await fetch(origin + '/rpc', { method: 'POST', headers: { 'content-type': 'application/json' },
        body: JSON.stringify({ schema: 'saved-view-1', ...request }) })).json();
    assert.deepEqual((await rpc({ op: 'get', resource, revision: first.revision })).document, first);
    const head = await rpc({ op: 'get', resource });
    assert.deepEqual(head.document, second);
    assert.match(head.at.frontier, /frontier-1/);
    assert.equal((await rpc({ op: 'get', resource: 'secret-view' })).error.code, 'not-found');
    assert.deepEqual((await rpc({ op: 'changes', ids: [resource], since: head.at.frontier })).entries, []);
    assert.equal((await rpc({ op: 'changes', ids: [resource], since: 'invalid' })).error.code, 'bad-cursor');
    assert.equal((await rpc({ op: 'get', resource, actor: 'sample-publisher' })).error.field, 'actor', '/rpc speaks only for its own actor');
});
