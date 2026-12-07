'use strict';

const assert = require('node:assert/strict');
const test = require('node:test');
const { createProviderReader } = require('../src/provider.js');

const frontier = (...writers) => JSON.stringify({
    format: 'frontier-1',
    writers: writers.map(([writer, lamport]) => ({ namespace: 'fixture', writer, lamport })),
});
const snapshot = (sequence) => ({ id: 'work', sequence });
const beat = (writer, lamport) => ({ writer, lamport });
const bundle = (sequence) => [{ path: 'layers/turn-1.json', text: String(sequence) }];
const page = (final, documents, entries = []) => ({ next: null, frontier: final, documents, entries });

test('a reader commits a paged cut with a same-turn snapshot and resumes independently for late writers', async () => {
    const opened = frontier(['lane-a', 8]);
    const updated = '{"format":"frontier-1","writers":[{"namespace":"fixture","writer":"lane-a","lamport":9007199254740993},{"namespace":"fixture","writer":"lane-b","lamport":3}]}';
    const read = [];
    const commits = [];
    const requests = [];
    let offline = false;
    const provider = {
        manifest: async () => ({ documents: [snapshot(1)] }),
        document: async ({ sequence }) => { read.push(sequence); return bundle(sequence); },
        async changes(req) {
            requests.push({ frontier: req.frontier, cursor: req.cursor });
            if (offline) throw new Error('connection lost');
            if (requests.length === 1) return page(opened, undefined, [beat('lane-a', 8)]);
            if (req.cursor === null && requests.length === 3) return {
                next: 'continuation', entries: [beat('lane-b', 3)],
            };
            if (req.cursor) return page(updated, [snapshot(2)], [beat('lane-a', 9)]);
            return page(updated);
        },
    };
    const reader = createProviderReader(provider, { commit: (cut) => commits.push(cut) });
    await reader.refresh();
    assert.deepEqual(commits[0], {
        entries: bundle(1), events: [beat('lane-a', 8)], frontier: opened,
    });
    offline = true;
    await assert.rejects(reader.refresh(), /connection lost/);
    assert.equal(commits.length, 1);

    offline = false;
    await reader.refresh();
    assert.deepEqual(requests.slice(1), [
        { frontier: opened, cursor: null },
        { frontier: opened, cursor: null },
        { frontier: opened, cursor: 'continuation' },
    ]);
    assert.deepEqual(commits[1], {
        entries: bundle(2), events: [beat('lane-b', 3), beat('lane-a', 9)], frontier: updated,
    });
    await reader.refresh();
    assert.deepEqual(read, [1, 2]);
    assert.deepEqual(requests.at(-1).frontier, updated);
    assert.equal(commits.length, 2);
});

test('an expired page or failed snapshot never acknowledges events from a partial cut', async () => {
    const cut = frontier(['lane-a', 1]);
    const attempts = [];
    let failSnapshot = true;
    const commits = [];
    const provider = {
        manifest: async () => ({ documents: [snapshot(1)] }),
        async document({ sequence }) {
            if (sequence === 2 && failSnapshot) throw new Error('revision unavailable');
            return bundle(sequence);
        },
        async changes(req) {
            attempts.push(req);
            if (attempts.length === 1) return { next: 'expired', entries: [beat('lane-a', 1)] };
            if (req.cursor) throw Object.assign(new Error('expired'), { code: 'gone', field: 'cursor' });
            return page(cut, [snapshot(2)], [beat('lane-a', 1)]);
        },
    };
    const reader = createProviderReader(provider, { commit: (update) => commits.push(update) });
    await assert.rejects(reader.refresh(), /revision unavailable/);
    assert.equal(commits.length, 0);
    failSnapshot = false;
    await reader.refresh();
    assert.ok(attempts.every(({ frontier: value }) => value === frontier()));
    assert.deepEqual(commits, [{ entries: bundle(2), events: [beat('lane-a', 1)], frontier: cut }]);
});

test('one refresh is in flight and closing ignores a late response', async () => {
    const commits = [];
    let release;
    let signal;
    const reader = createProviderReader({
        manifest: (options) => {
            signal = options.signal;
            return new Promise((resolve) => { release = resolve; });
        },
    }, { commit: (value) => commits.push(value) });
    const pending = reader.refresh();
    assert.equal(reader.refresh(), pending);
    reader.close();
    assert.equal(signal.aborted, true);
    release({ documents: [snapshot(1)] });
    await pending;
    assert.deepEqual(commits, []);
});

test('a retired frontier reacquires a snapshot and resumes at the manifest cut', async () => {
    const first = frontier(['lane-a', 1]);
    const reacquired = frontier(['lane-a', 20]);
    const latest = frontier(['lane-a', 20], ['lane-b', 2]);
    const provided = [];
    const commits = [];
    let expired = false;
    let requests = 0;
    const reader = createProviderReader({
        manifest: async () => ({
            documents: [snapshot(1)], frontier: expired ? reacquired : undefined,
        }),
        async document({ sequence }) { provided.push(sequence); return bundle(expired ? 20 : sequence); },
        async changes({ frontier: since }) {
            ++requests;
            if (since === first) throw Object.assign(new Error('retired'), { code: 'gone', field: 'frontier' });
            if (since === reacquired) return page(latest, undefined, [beat('lane-b', 2)]);
            assert.equal(since, frontier());
            return page(first);
        },
    }, { commit: (update) => commits.push(update) });
    await reader.refresh();
    expired = true;
    await reader.refresh();
    assert.deepEqual(provided, [1, 1], 'refetches content even if a restarted provider reused the version');
    assert.equal(requests, 3);
    assert.deepEqual(commits[1], {
        entries: bundle(20), events: [beat('lane-b', 2)], frontier: latest,
    });
});

test('text feeds resume each UTF-8 channel, expose cuts and finish under the same key', async () => {
    const reads = [];
    const updates = [];
    const feeds = [{ kind: 'text@1', key: 'run/a/call-1', label: 'Lane A' }];
    let visible = true;
    let step = 0;
    const reader = createProviderReader({
        manifest: async () => ({ documents: [], feeds }),
        changes: async () => ({ ...page(frontier()), feeds: visible ? feeds : [] }),
        async live({ key, offsets }) {
            assert.equal(key, feeds[0].key);
            reads.push(offsets);
            switch (++step) {
                case 1: return { key, phase: 'thinking', thinking: { offset: 0, text: 'π' } };
                case 2: throw new Error('offline');
                case 3: return {
                    key, phase: 'answering',
                    thinking: { offset: 7, cut: true, text: 'é' },
                    answer: { offset: 0, text: '🌱' },
                };
                case 4: return {
                    key, phase: 'ended', answer: { offset: 4, text: ' done' },
                    record: { document: 'work', layer: 'control', key },
                };
                default: assert.fail('completed feed was re-read');
            }
        },
    }, { commit() {}, updateFeeds: (streams) => updates.push(streams) });

    await reader.refresh();
    assert.equal(updates.at(-1)[0].thinking.chunks[0].text, 'π');
    await reader.refresh();
    assert.match(updates.at(-1)[0].error, /offline/);
    await reader.refresh();
    assert.deepEqual(updates.at(-1)[0].thinking.chunks, [
        { offset: 0, text: 'π' },
        { offset: 7, omitted: 5, text: 'é' },
    ]);
    await reader.refresh();
    await reader.refresh();
    const complete = updates.at(-1)[0];
    assert.equal(complete.phase, 'ended');
    assert.equal(complete.record.key, complete.key);
    assert.equal(complete.answer.chunks.map((chunk) => chunk.text).join(''), '🌱 done');
    assert.deepEqual(reads, [
        { thinking: 0, answer: 0 },
        { thinking: 2, answer: 0 },
        { thinking: 2, answer: 0 },
        { thinking: 9, answer: 4 },
    ]);
    visible = false;
    await reader.refresh();
    assert.deepEqual(updates.at(-1), [], 'authoritative removal drops the live text');
});

test('reading concurrent feeds is bounded and unchanged usage does not repaint', async () => {
    const feeds = Array.from({ length: 13 }, (_, index) => ({ kind: 'text@1', key: String(index), label: 'Call' }));
    const updates = [];
    let concurrent = 0, highWater = 0, read = 0;
    const reader = createProviderReader({
        manifest: async () => ({ documents: [], feeds }),
        async live({ key }) {
            ++read;
            highWater = Math.max(highWater, ++concurrent);
            await Promise.resolve();
            --concurrent;
            return { key, phase: 'thinking', usage: { used: 2, limit: 4 } };
        },
    }, { commit() {}, updateFeeds: (streams) => updates.push(streams) });
    await reader.refresh();
    assert.equal(read, 13);
    assert.ok(highWater > 1 && highWater <= 4);
    const count = updates.length;
    await reader.refresh();
    assert.equal(read, 26);
    assert.equal(updates.length, count);
    reader.close();
});

test('an unmarked gap or wrong stream key commits no channel and retries the same offsets', async () => {
    const reads = [];
    const updates = [];
    const key = 'call';
    const reader = createProviderReader({
        manifest: async () => ({ documents: [], feeds: [{ kind: 'text@1', key, label: 'Text' }] }),
        async live({ offsets }) {
            reads.push(offsets);
            if (reads.length === 1) return { key: 'another-call', phase: 'answering', answer: { offset: 0, text: 'wrong key' } };
            if (reads.length === 2) return {
                key, phase: 'answering', thinking: { offset: 0, text: 'discard this part too' },
                answer: { offset: 2, text: 'unmarked gap' },
            };
            return { key, phase: 'answering', answer: { offset: 0, text: 'right key' } };
        },
    }, { commit() {}, updateFeeds: (streams) => updates.push(streams) });
    await reader.refresh();
    assert.match(updates.at(-1)[0].error, /key/);
    await reader.refresh();
    assert.match(updates.at(-1)[0].error, /offset/);
    await reader.refresh();
    const stream = updates.at(-1)[0];
    assert.equal(stream.error, undefined);
    assert.deepEqual(stream.thinking.chunks, []);
    assert.equal(stream.answer.chunks[0].text, 'right key');
    assert.deepEqual(reads, Array.from({ length: 3 }, () => ({ thinking: 0, answer: 0 })));
});

test('a feed permission error drops buffered text and later reads start from byte zero', async () => {
    const key = 'call';
    const updates = [];
    const reads = [];
    const reader = createProviderReader({
        manifest: async () => ({ documents: [], feeds: [{ kind: 'text@1', key, label: 'Text' }] }),
        async live({ offsets }) {
            reads.push(offsets.answer);
            if (reads.length === 1) return { key, phase: 'answering', answer: { offset: 0, text: 'old scope' } };
            if (reads.length === 2) throw Object.assign(new Error('access denied'), { status: 403 });
            return { key, phase: 'answering', answer: { offset: 0, text: 'new scope' } };
        },
    }, { commit() {}, updateFeeds: (streams) => updates.push(streams) });
    await reader.refresh();
    await reader.refresh();
    assert.equal(updates.at(-1)[0].answer.chunks.length, 0);
    await reader.refresh();
    assert.deepEqual(reads, [0, 9, 0]);
    assert.equal(updates.at(-1)[0].answer.chunks[0].text, 'new scope');
});

test('provider authorization recovery re-reads feed declarations after clearing old text', async () => {
    const key = 'call';
    const updates = [];
    let denied = false;
    let manifests = 0;
    const reader = createProviderReader({
        async manifest() {
            ++manifests;
            return { documents: [], feeds: [{ kind: 'text@1', key, label: 'Text' }] };
        },
        async changes() {
            if (denied) throw Object.assign(new Error('access denied'), { status: 403 });
            return page(frontier());
        },
        async live({ offsets }) {
            assert.equal(offsets.answer, 0);
            return { key, phase: 'answering', answer: { offset: 0, text: 'visible' } };
        },
    }, { commit() {}, updateFeeds: (streams) => updates.push(streams) });
    await reader.refresh();
    denied = true;
    await assert.rejects(reader.refresh(), /access denied/);
    assert.deepEqual(updates.at(-1), []);
    denied = false;
    await reader.refresh();
    assert.equal(manifests, 2);
    assert.equal(updates.at(-1)[0].answer.chunks[0].text, 'visible');
});

test('the loopback archive provider replays native filtered pages without truncating the frontier', async (t) => {
    const { execFileSync } = require('node:child_process');
    const fs = require('node:fs');
    const { tmpdir } = require('node:os');
    const { join } = require('node:path');
    const { createHttpProvider } = require('../src/provider.js');
    const { builtTool, startCanvasServer } = require('./support.js');
    const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');
    if (!exe) return t.skip('build the native CLI');

    const directory = fs.mkdtempSync(join(tmpdir(), 'canvas-provider-'));
    t.after(() => fs.rmSync(directory, { recursive: true, force: true }));
    const root = join(directory, 'working scopes');
    const archive = join(directory, 'verified archive');
    const segment = join(root, 'p', 'attempt');
    fs.mkdirSync(segment, { recursive: true });
    fs.writeFileSync(join(segment, 'lane.ndjson'), `{"schema":"canvas-events-1","document":"fixture","scope":"p/attempt"}
{"kind":"item.put@1","writer":{"namespace":"p","writer":"lane"},"lamport":9007199254740993,"subject":"issues/first","payload":{"layer":"issues","title":"one"}}
{"kind":"item.put@1","writer":{"namespace":"p","writer":"lane"},"lamport":9007199254740994,"subject":"issues/hidden","payload":{"layer":"issues","title":"hidden"}}
{"kind":"item.tag@1","writer":{"namespace":"p","writer":"lane"},"lamport":9007199254740995,"subject":"issues/hidden","payload":{"tag":"private/lane"}}
{"kind":"item.put@1","writer":{"namespace":"p","writer":"lane"},"lamport":9007199254740996,"subject":"issues/second","payload":{"layer":"issues","title":"two"}}
`);
    execFileSync(exe, ['scope', 'seal', root, 'p/attempt']);
    execFileSync(exe, ['scope', 'archive', root, 'p/attempt', archive]);
    const base = await startCanvasServer(t, exe, { SUB0CANVAS_ARCHIVE: archive });
    const endpoint = base + '/event-provider/archive';
    const provider = createHttpProvider(endpoint, { schema: 'canvas-event-provider-1' });
    const requests = [];
    const updates = [];
    const reader = createProviderReader({
        ...provider, changes: async (options) => {
            requests.push(options);
            return provider.changes({ ...options, limit: 1 });
        },
    }, { commit: (cut) => updates.push(cut) });
    t.after(() => reader.close());
    await reader.refresh();
    assert.equal(requests.length, 2, 'read multiple native pages');
    assert.equal(requests[0].frontier, requests[1].frontier);
    assert.equal(updates.length, 1);
    assert.deepEqual(updates[0].events.map((entry) => entry.subject), ['issues/first', 'issues/second']);
    assert.match(updates[0].frontier, /9007199254740996/);
    await reader.refresh();
    assert.equal(requests.at(-1).frontier, updates[0].frontier);
    assert.equal(updates.length, 1, 'a completed frontier does not repeat public events');
    await assert.rejects(provider.changes({ hiddenTagPrefixes: [] }), /fields are fixed/);
    const unauthorized = await fetch(endpoint, {
        method: 'POST', headers: { origin: 'https://other.example', 'content-type': 'application/json' }, body: '{}',
    });
    assert.equal(unauthorized.status, 403);
});

test('live scoped changes deliver late records and clear events that became private', async (t) => {
    const { mkdtempSync, mkdirSync, writeFileSync, appendFileSync, rmSync } = require('node:fs');
    const { tmpdir } = require('node:os');
    const { join } = require('node:path');
    const { createHttpProvider } = require('../src/provider.js');
    const { builtTool, startCanvasServer } = require('./support.js');
    const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');
    if (!exe) return t.skip('build the native CLI');

    const root = mkdtempSync(join(tmpdir(), 'canvas-live-provider-'));
    t.after(() => rmSync(root, { recursive: true, force: true }));
    const scope = join(root, 'p', 'a');
    mkdirSync(scope, { recursive: true });
    mkdirSync(join(root, '.canvas-scopes'));
    const header = '{"schema":"canvas-events-1","document":"fixture","scope":"p/a"}\n';
    const write = (kind, writer, lamport, subject, payload) =>
        JSON.stringify({ kind, writer: { namespace: 'p', writer }, lamport, subject, payload }) + '\n';
    const put = (writer, lamport, subject) => write('item.put@1', writer, lamport, subject, { layer: 'issues', title: subject });
    const first = join(scope, 'first.ndjson');
    const late = join(scope, 'late.ndjson');
    writeFileSync(first, header + put('first', 8, 'issues/first'));
    const base = await startCanvasServer(t, exe, { SUB0CANVAS_SCOPE_ROOT: root });
    const endpoint = base + '/event-provider/live';
    const provider = createHttpProvider(endpoint, { schema: 'canvas-event-provider-1' });
    const changes = [];
    let hideBetweenPages = false;
    const pageRequests = [];
    const reader = createProviderReader({
        ...provider, async changes(options) {
            pageRequests.push(options);
            const reply = await provider.changes({ ...options, limit: 1 });
            if (hideBetweenPages && reply.next) {
                hideBetweenPages = false;
                appendFileSync(first, write('item.tag@1', 'first', 11, 'issues/hidden-mid-page', { tag: 'private/writer' }));
            }
            return reply;
        },
    }, { commit: (cut) => changes.push(cut) });
    t.after(() => reader.close());

    await reader.refresh();
    assert.deepEqual(changes.at(-1).events.map((entry) => entry.subject), ['issues/first']);

    // A complete lane and half of a new record. No frontier may include the torn record.
    const event = put('late', 3, 'issues/late');
    writeFileSync(late, header + event.slice(0, event.length - 1));
    await reader.refresh();
    assert.equal(changes.length, 1);
    appendFileSync(late, '\n');
    await reader.refresh();
    assert.deepEqual(changes.at(-1).events.map((entry) => entry.subject), ['issues/late']);
    assert.match(changes.at(-1).frontier, /"writer":"late","lamport":3/);

    appendFileSync(late, write('item.tag@1', 'late', 4, 'issues/late', { tag: 'private/writer' }));
    await reader.refresh();
    assert.deepEqual(changes.at(-1).events, []);
    assert.match(changes.at(-1).frontier, /"writer":"late","lamport":4/);
    await reader.refresh();
    assert.equal(changes.length, 3);

    const acknowledged = changes.at(-1).frontier;
    const beforePaging = pageRequests.length;
    appendFileSync(first, put('first', 9, 'issues/still-visible') + put('first', 10, 'issues/hidden-mid-page'));
    hideBetweenPages = true;
    await reader.refresh();
    assert.deepEqual(changes.at(-1).events.map((entry) => entry.subject), ['issues/still-visible']);
    assert.deepEqual(pageRequests.slice(beforePaging).map((request) => Boolean(request.cursor)), [false, true, false, true]);
    assert.ok(pageRequests.slice(beforePaging).every((request) => request.frontier === acknowledged));

    const touch = (writer, lamport, role, path) => write('activity.touch@1', writer, lamport, path, {
        actor: { kind: 'agent', id: writer, role }, conversation: { part: writer, attempt: 1 },
        part: writer, attempt: 1, verb: 'read', targets: [{ document: 'work', path }], outcome: 'served',
    });
    appendFileSync(first, touch('first', 12, 'developer', 'src/main.cpp'));
    appendFileSync(late, touch('late', 5, 'tester', 'tests/sample.cpp'));
    const activity = await provider.state({ name: 'activity' });
    assert.deepEqual(activity.entries.map((entry) => entry.subject), ['src/main.cpp', 'tests/sample.cpp']);
    assert.equal(new Set(activity.touchIds).size, 2);
    assert.ok(activity.touchIds.every((id) => /^[0-9a-f]{40}$/.test(id)));
    const exact = await provider.state({ name: 'activity', selector: { writer: 'late', attempt: 1, section: '' } });
    assert.deepEqual(exact.touchIds, [activity.touchIds[1]]);
    const tester = await provider.state({ name: 'activity', selector: { role: 'tester', path: 'tests/sample.cpp' } });
    assert.deepEqual(tester.entries.map((entry) => entry.subject), ['tests/sample.cpp']);
});

test('native text feeds resume UTF-8 channels before source and withdraw hidden calls', async (t) => {
    const { mkdtempSync, mkdirSync, writeFileSync, renameSync, appendFileSync, rmSync } = require('node:fs');
    const { tmpdir } = require('node:os');
    const { join } = require('node:path');
    const { createHttpProvider } = require('../src/provider.js');
    const { builtTool, startCanvasServer } = require('./support.js');
    const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');
    if (!exe) return t.skip('build the native CLI');

    const dir = mkdtempSync(join(tmpdir(), 'canvas-live-feed-'));
    t.after(() => rmSync(dir, { recursive: true, force: true }));
    const root = join(dir, 'scopes');
    const streams = join(dir, 'streams');
    const segment = join(root, 'run', 'part', 'lane.ndjson');
    mkdirSync(join(root, '.canvas-scopes'), { recursive: true });
    mkdirSync(join(root, 'run', 'part'), { recursive: true });
    mkdirSync(streams);
    const key = 'run/part/attempt-1/call-1';
    const subject = 'control/' + key;
    const writer = { namespace: 'run', writer: 'part' };
    const event = (kind, lamport, payload) => JSON.stringify({ kind, lamport, writer, subject, payload }) + '\n';
    writeFileSync(segment, '{"schema":"canvas-events-1","document":"work","scope":"run/part"}\n'
        + event('item.put@1', 1, { layer: 'control', title: 'Model call' }));
    const declaration = { key, label: 'Model call', subject, phase: 'thinking', thinking: { file: 'reasoning', start: 0 } };
    function announce(feeds = [declaration]) {
        writeFileSync(join(streams, 'next.json'), JSON.stringify(feeds));
        renameSync(join(streams, 'next.json'), join(streams, 'feeds.json'));
    }

    const seed = 'a'.repeat(65535);
    writeFileSync(join(streams, 'reasoning'), seed + 'π');
    announce();
    const base = await startCanvasServer(t, exe, { SUB0CANVAS_SCOPE_ROOT: root, SUB0CANVAS_LIVE_FEEDS: streams });
    const provider = createHttpProvider(base + '/event-provider/live', { schema: 'canvas-event-provider-1' });
    const updates = [];
    const reader = createProviderReader(provider, { commit() {}, updateFeeds: (value) => updates.push(value) });
    t.after(() => reader.close());
    const manifest = await provider.manifest();
    assert.deepEqual(manifest.documents, []);
    assert.deepEqual(manifest.feeds, [{ kind: 'text@1', key, label: 'Model call' }]);
    const first = await provider.live({ key, offsets: {} });
    assert.equal(first.thinking.text, seed);
    assert.equal(first.more, true);
    await assert.rejects(provider.live({ key, offsets: { thinking: 65536 } }), { code: 'bad-request', field: 'offsets.thinking' });
    await reader.refresh();
    await reader.refresh();
    assert.equal(updates.at(-1)[0].thinking.next, 65537);
    assert.equal(updates.at(-1)[0].thinking.chunks.at(-1).text, 'π');

    writeFileSync(join(streams, 'retained'), 'é');
    writeFileSync(join(streams, 'answer'), '🌱');
    declaration.thinking = { file: 'retained', start: 65540 };
    declaration.answer = { file: 'answer', start: 0 };
    declaration.phase = 'answering';
    announce();
    await reader.refresh();
    assert.deepEqual(updates.at(-1)[0].thinking.chunks.at(-1), { offset: 65540, omitted: 3, text: 'é' });
    assert.equal(updates.at(-1)[0].answer.chunks[0].text, '🌱');

    appendFileSync(join(streams, 'answer'), ' done');
    declaration.phase = 'ended';
    declaration.record = { document: 'work', layer: 'control', key };
    announce();
    await reader.refresh();
    assert.equal(updates.at(-1)[0].complete, true);
    assert.equal(updates.at(-1)[0].record.key, key);
    assert.equal(updates.at(-1)[0].answer.chunks.at(-1).text, ' done');

    appendFileSync(segment, event('item.tag@1', 2, { tag: 'private/writer' }));
    await assert.rejects(provider.live({ key, offsets: {} }), { code: 'not-found', field: 'key' });
    await reader.refresh();
    assert.deepEqual(updates.at(-1), []);

    const simultaneous = Array.from({ length: 12 }, (_, index) => ({
        key: `run/part/attempt-1/call-${index + 2}`, label: `Call ${index + 2}`,
        subject: `control/visible-${index}`, phase: 'answering', answer: { file: 'answer', start: 0 },
    }));
    announce(simultaneous);
    await reader.refresh();
    assert.deepEqual(updates.at(-1).map((feed) => feed.answer.next), Array(12).fill(9));
});

test('a sealed replay export contains verified source and visible touches in each lane', (t) => {
    const { mkdtempSync, mkdirSync, writeFileSync, rmSync } = require('node:fs');
    const { execFileSync, spawnSync } = require('node:child_process');
    const { tmpdir } = require('node:os');
    const { join } = require('node:path');
    const { blobId, fileRef } = require('../tools/format/layered_doc.js');
    const { builtTool } = require('./support.js');
    const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');
    if (!exe) return t.skip('build the native CLI');

    const work = mkdtempSync(join(tmpdir(), 'canvas-offline-replay-'));
    t.after(() => rmSync(work, { recursive: true, force: true }));
    const root = join(work, 'scopes');
    const logs = join(root, 'p', 'a');
    mkdirSync(logs, { recursive: true });
    mkdirSync(join(root, '.canvas-scopes'));
    const header = '{"schema":"canvas-events-1","document":"work","scope":"p/a"}\n';
    const record = (writer, lamport, kind, subject, payload) => JSON.stringify({
        writer: { namespace: 'p', writer }, lamport, kind, subject, payload,
    }) + '\n';
    const touch = (lane, lamport, path, revision, because) => record(lane, lamport, 'activity.touch@1', path, {
        actor: { kind: 'agent', id: lane }, conversation: { part: lane, attempt: 1 }, part: lane,
        attempt: 1, verb: 'read', outcome: 'served', targets: [{ document: 'work', path, revision }],
        ...(because ? { because } : {}),
    });
    writeFileSync(join(logs, 'alice.ndjson'), header
        + touch('alice', 1, 'sample.cpp', 'r1') + touch('alice', 4, 'sample.cpp', 'r2')
        + record('alice', 5, 'item.put@1', 'secret', { layer: 'review', title: 'PRIVATE ITEM' })
        + record('alice', 6, 'item.tag@1', 'secret', { tag: 'private/test' })
        + touch('alice', 7, 'private.cpp', 'r2', 'secret'));
    writeFileSync(join(logs, 'bob.ndjson'), header + touch('bob', 2, 'sample.cpp', 'r1'));

    const snapshot = join(work, 'source.json');
    writeFileSync(snapshot, JSON.stringify([1, 2].map((turn) => {
        const text = 'int version = ' + turn + ';\n';
        return { path: `work/layers/turn-${turn}.json`, text: JSON.stringify({
            schema: 'layered-doc-1', turn, files: { 'sample.cpp': fileRef(turn, blobId(text)) },
            blocks: [], texts: { [blobId(text)]: text }, eventsFrom: 0, layers: {},
        }) };
    })));
    const run = (...args) => execFileSync(exe, ['scope', ...args], { encoding: 'utf8' });
    const archive = join(work, 'archive');
    run('seal', root, 'p/a');
    run('archive', root, 'p/a', archive, '--snapshot', snapshot);
    const text = run('replay', archive);
    assert.equal(text, run('replay', archive), 'repeated export is byte-identical');
    assert.doesNotMatch(text, /private.cpp|PRIVATE ITEM/);
    const result = JSON.parse(text);
    assert.equal(result.schema, 'canvas-replay-1');
    assert.match(result.publication, /^[0-9a-f]{40}$/);
    assert.deepEqual(result.entries.map((entry) => JSON.parse(entry.text).turn), [1, 2]);
    assert.deepEqual(result.touches.map(({ event }) => [event.writer.writer, event.payload.targets[0].revision]),
        [['alice', 'r1'], ['bob', 'r1'], ['alice', 'r2']]);
    assert.equal(new Set(result.touches.map(({ id }) => id)).size, 3);
    writeFileSync(join(archive, 'snapshot.json'), '[]');
    const damaged = spawnSync(exe, ['scope', 'replay', archive], { encoding: 'utf8' });
    assert.notEqual(damaged.status, 0);
    assert.equal(damaged.stdout, '', 'a damaged archive never emits replay data');
});

test('a saved transcript is authorized by its control item and readable after archiving', async (t) => {
    const { mkdtempSync, mkdirSync, writeFileSync, rmSync } = require('node:fs');
    const { execFileSync } = require('node:child_process');
    const { tmpdir } = require('node:os');
    const { join } = require('node:path');
    const { blobId } = require('../tools/format/layered_doc.js');
    const { createHttpProvider } = require('../src/provider.js');
    const { builtTool, startCanvasServer } = require('./support.js');
    const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');
    if (!exe) return t.skip('build the native CLI');

    const work = mkdtempSync(join(tmpdir(), 'canvas-transcript-'));
    t.after(() => rmSync(work, { recursive: true, force: true }));
    const root = join(work, 'scopes');
    const segment = join(root, 'p', 'a', 'writer.ndjson');
    mkdirSync(join(root, 'p', 'a'), { recursive: true });
    mkdirSync(join(root, '.canvas-scopes'));
    function putBody(text) {
        const id = blobId(text);
        const dir = join(root, '.bodies', id.slice(0, 2));
        mkdirSync(dir, { recursive: true });
        writeFileSync(join(dir, id.slice(2)), text);
        return id;
    }
    const reasoning = 'π';
    const prefix = 'a'.repeat(65535);
    const answer = prefix + '🌱';
    const thinkingTextId = putBody(reasoning);
    const answerTextId = putBody(answer);
    const unreferenced = putBody('unreferenced bytes');
    const secret = putBody('private-only transcript body');
    const key = 'control/call';
    const writer = { namespace: 'p', writer: 'a' };
    const event = (kind, lamport, subject, payload) => JSON.stringify({ kind, lamport, writer, subject, payload }) + '\n';
    writeFileSync(segment, '{"schema":"canvas-events-1","document":"work","scope":"p/a"}\n'
        + event('item.put@1', 1, key, { layer: 'control', kind: 'transcript', title: 'Saved call', data: { thinkingTextId, answerTextId } })
        + event('item.put@1', 2, 'control/private', { layer: 'control', kind: 'transcript', title: 'Private call', data: { answerTextId: secret } })
        + event('item.tag@1', 3, 'control/private', { tag: 'private/writer' })
        + event('item.put@1', 4, 'control/shared', { layer: 'control', kind: 'transcript', title: 'Shared call', data: { answerTextId } }));

    const archive = join(work, 'archive');
    execFileSync(exe, ['scope', 'seal', root, 'p/a']);
    execFileSync(exe, [
        'scope', 'archive', root, 'p/a', archive, '--body', thinkingTextId, '--body', answerTextId, '--body', unreferenced, '--body', secret,
    ]);
    const exported = execFileSync(exe, ['scope', 'replay', archive], { encoding: 'utf8' });
    assert.doesNotMatch(exported, /private-only transcript body|unreferenced bytes|Private call/);
    const replay = JSON.parse(exported);
    assert.deepEqual(replay.transcripts.map((item) => [item.key, item.answerTextId]), [[key, answerTextId], ['control/shared', answerTextId]]);
    assert.deepEqual(replay.bodies, { [thinkingTextId]: reasoning, [answerTextId]: answer });
    const partial = join(work, 'partial-archive');
    execFileSync(exe, ['scope', 'archive', root, 'p/a', partial, '--body', thinkingTextId]);
    const incomplete = JSON.parse(execFileSync(exe, ['scope', 'replay', partial], { encoding: 'utf8' }));
    assert.deepEqual(incomplete.bodies, { [thinkingTextId]: reasoning });
    assert.equal(incomplete.transcripts[0].answerTextId, answerTextId);

    const base = await startCanvasServer(t, exe, { SUB0CANVAS_SCOPE_ROOT: root, SUB0CANVAS_ARCHIVE: archive });
    for (const source of ['live', 'archive']) {
        const provider = createHttpProvider(base + '/event-provider/' + source, { schema: 'canvas-event-provider-1' });
        const info = await provider.transcript({ key });
        assert.equal(info.title, 'Saved call');
        assert.equal(info.thinking, undefined);
        const first = await provider.transcript({ key, offsets: {} });
        assert.equal(first.version, info.version);
        assert.equal(first.thinking.text, reasoning);
        assert.equal(first.answer.text, prefix);
        assert.equal(first.more, true);
        const tail = await provider.transcript({ key, offsets: { thinking: 2, answer: 65535 } });
        assert.equal(tail.answer.text, '🌱');
        assert.equal(tail.more ?? false, false);
        await assert.rejects(provider.transcript({ key: unreferenced, offsets: {} }), { code: 'not-found' });
        await assert.rejects(provider.transcript({ key: 'control/private', offsets: {} }), { code: 'not-found' });
    }
    rmSync(join(root, '.bodies', answerTextId.slice(0, 2), answerTextId.slice(2)));
    const provider = createHttpProvider(base + '/event-provider/live', { schema: 'canvas-event-provider-1' });
    await assert.rejects(provider.transcript({ key, offsets: {} }), { code: 'not-available', field: 'answer' });
    const archived = createHttpProvider(base + '/event-provider/archive', { schema: 'canvas-event-provider-1' });
    const retained = await archived.transcript({ key, offsets: { thinking: 2, answer: 65535 } });
    assert.equal(retained.answer.text, '🌱');
});

test('indexed source publications retain every exact same-turn version in live and archived providers', async (t) => {
    const { mkdtempSync, mkdirSync, writeFileSync, appendFileSync, existsSync, rmSync } = require('node:fs');
    const { execFileSync } = require('node:child_process');
    const { tmpdir } = require('node:os');
    const { join } = require('node:path');
    const { blobId, fileRef } = require('../tools/format/layered_doc.js');
    const { createHttpProvider } = require('../src/provider.js');
    const { builtTool, startCanvasServer } = require('./support.js');
    const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');
    if (!exe) return t.skip('build the native CLI');

    const dir = mkdtempSync(join(tmpdir(), 'canvas-source-history-'));
    t.after(() => rmSync(dir, { recursive: true, force: true }));
    const root = join(dir, 'scopes');
    const bundle = join(dir, 'source.json');
    const archive = join(dir, 'archive');
    const run = (...args) => execFileSync(exe, ['scope', ...args], { encoding: 'utf8' }).trim();
    function publish(scope, revision) {
        const text = 'int header;\nint release = ' + revision + ';\n';
        const turn = {
            schema: 'layered-doc-1', turn: 1, files: { 'release.cpp': fileRef(revision, blobId(text)) },
            blocks: [
                { path: 'release.cpp', id: 'b1', name: 'header', first: 1, last: 1 },
                { path: 'release.cpp', id: 'b2', name: 'release', first: 2, last: 2 },
            ], texts: { [blobId(text)]: text }, eventsFrom: 0,
            layers: { review: [{ id: 'unchecked', title: 'UNCHECKED' }] },
        };
        writeFileSync(bundle, JSON.stringify([{ path: 'work/layers/turn-1.json', text: JSON.stringify(turn) }]));
        return run('publish-source', root, scope, bundle);
    }

    const published = [1, 2, 3].map((revision) => publish('p/attempt', revision));
    assert.equal(publish('p/attempt', 3), published[2], 'duplicate publication keeps the same sequence');
    const elsewhere = publish('p/unrelated', 5);
    const gap = 'deficiencies/gap';
    const external = 'deficiencies/external';
    const append = (scope, writer, lamport, kind, subject, payload) => {
        const file = join(root, scope, writer + '.ndjson');
        if (!existsSync(file)) writeFileSync(file, JSON.stringify({ schema: 'canvas-events-1', document: 'work', scope }) + '\n');
        appendFileSync(file, JSON.stringify({ writer: { namespace: scope, writer }, lamport, kind, subject, payload }) + '\n');
    };
    const source = { path: 'release.cpp', revision: 'r3', blockId: 'b1', line: 1, column: 1 };
    append('p/attempt', 'review', 1, 'item.put@1', gap, {
        layer: 'deficiencies', title: 'Scoped finding', data: { severity: 2 },
        sourceAnchors: [
            { document: 'other', source: { ...source, quote: '= 3' } },
            { document: 'other', source },
            { document: 'p/attempt', source },
        ],
    });
    append('p/unrelated', 'review', 1, 'item.put@1', external, { layer: 'deficiencies', title: 'Unrelated finding' });
    append('p/unrelated', 'review', 2, 'item.put@1', gap, { layer: 'deficiencies', title: 'Unrelated update' });
    append('p/attempt', 'review', 2, 'item.link@1', gap, { kind: 'discusses', key: external });
    assert.equal(new Set(published).size, 3);
    assert.ok(published.every((id) => /^[0-9a-f]{40}$/.test(id)));

    const base = await startCanvasServer(t, exe, {
        SUB0CANVAS_SCOPE_ROOT: root, SUB0CANVAS_LIVE_SOURCE_SCOPE: 'p/attempt', SUB0CANVAS_ARCHIVE: archive,
    });
    const live = createHttpProvider(base + '/event-provider/live', { schema: 'canvas-event-provider-1' });
    const firstCut = await live.manifest();
    assert.deepEqual(firstCut.documents, [{ id: 'source', sequence: published[2] }]);
    assert.equal(firstCut.layerCut.version.length, 40);
    assert.equal(firstCut.layerCut.sequence, published[2]);
    assert.deepEqual(firstCut.layerCut.layers.deficiencies.map(({ id, title, data }) => ({ id, title, data })), [
        { id: gap, title: 'Scoped finding', data: { severity: 2 } },
    ]);
    assert.equal(firstCut.layerCut.layers.deficiencies[0].links, undefined);
    const placements = (cut) => cut.layers.deficiencies[0].sourcePlacements
        .map(({ outcome, blockId, line, editable }) => ({ outcome, blockId, line, editable }));
    assert.deepEqual(placements(firstCut.layerCut), [
        { outcome: 'moved', blockId: 'b2', line: 2, editable: false },
        { outcome: 'orphaned', blockId: '', line: 0, editable: false },
        { outcome: 'resolved', blockId: 'b1', line: 1, editable: false },
    ]);
    const partial = await live.changes({ frontier: frontier(), limit: 1 });
    assert.ok(partial.next);
    assert.equal(partial.layerCut, undefined);
    const steady = await live.changes({ frontier: frontier(), layerVersion: firstCut.layerCut.version });
    assert.equal(steady.layerCut, undefined);
    append('p/unrelated', 'review', 3, 'item.tag@1', gap, { tag: 'private/review' });
    const revoked = await live.changes({ frontier: steady.frontier, layerVersion: firstCut.layerCut.version });
    assert.deepEqual(revoked.layerCut.layers, {});
    assert.equal(revoked.layerCut.sequence, published[2], 'visibility changes preserve the source receipt');
    append('p/unrelated', 'review', 4, 'item.untag@1', gap, { tag: 'private/review' });
    published.push(publish('p/attempt', 4));
    const sourceTarget = { document: 'work', path: 'release.cpp', revision: 'r1', sourceDocument: 'source', sourceVersion: published[0] };
    writeFileSync(join(root, 'p', 'attempt', 'worker.ndjson'), [
        '{"schema":"canvas-events-1","document":"work","scope":"p/attempt"}',
        JSON.stringify({ writer: { namespace: 'p/attempt', writer: 'worker' }, lamport: 8, subject: 'release.cpp', kind: 'activity.touch@1',
            payload: { actor: { kind: 'agent', id: 'worker' }, conversation: { part: 'worker', attempt: 1 }, part: 'worker',
                attempt: 1, verb: 'read', outcome: 'served', targets: [sourceTarget] } }),
        '',
    ].join('\n'));
    assert.deepEqual((await live.state({ name: 'activity' })).entries[0].payload.targets[0], sourceTarget);
    const final = await live.changes({ frontier: frontier(), limit: 100 });
    assert.deepEqual(final.documents, [{ id: 'source', sequence: published[3] }]);
    const finalPlacements = placements(final.layerCut);
    assert.equal(finalPlacements[0].outcome, 'orphaned');
    // A link to an item this scope owns goes when another scope tags the target private: only the visibility authority knows that.
    const sibling = 'deficiencies/sibling';
    append('p/attempt', 'review', 3, 'item.put@1', sibling, { layer: 'deficiencies', title: 'Sibling finding' });
    append('p/attempt', 'review', 4, 'item.link@1', gap, { kind: 'discusses', key: sibling });
    assert.deepEqual((await live.manifest()).layerCut.layers.deficiencies[0].links.map(({ key }) => key), [sibling]);
    append('p/unrelated', 'review', 5, 'item.tag@1', sibling, { tag: 'private/review' });
    assert.equal((await live.manifest()).layerCut.layers.deficiencies[0].links, undefined);
    run('seal', root, 'p/attempt');
    run('archive', root, 'p/attempt', archive);
    const publications = run('events', archive).split('\n').map(JSON.parse).filter((item) => item.kind === 'source.snapshot@1');
    assert.deepEqual(publications.map((item) => item.payload.sequence), published);
    const saved = createHttpProvider(base + '/event-provider/archive', { schema: 'canvas-event-provider-1' });
    for (const provider of [live, saved]) {
        const manifest = await provider.manifest();
        assert.deepEqual(manifest.documents, [{ id: 'source', sequence: published[3] }]);
        assert.deepEqual(manifest.layerCut.layers.deficiencies.map(({ id, title }) => [id, title]), [[gap, 'Scoped finding']]);
        assert.deepEqual(placements(manifest.layerCut), finalPlacements);
        for (const [i, sequence] of published.entries()) {
            const reply = await provider.document({ id: 'source', sequence });
            assert.doesNotMatch(reply[0].text, /UNCHECKED/);
            assert.equal(JSON.parse(reply[0].text).files['release.cpp'].revision, i + 1);
        }
        await assert.rejects(provider.document({ id: 'source', sequence: elsewhere }), { code: 'gone', field: 'sequence' });
    }
    assert.equal(typeof (await saved.manifest()).pin, 'string');
    const replay = JSON.parse(run('replay', archive));
    const revisionOf = (entries) => JSON.parse(entries[0].text).files['release.cpp'].revision;
    assert.equal(revisionOf(replay.entries), 4);
    assert.deepEqual(placements(replay.layerCut), finalPlacements);
    assert.deepEqual(replay.history.map(revisionOf).sort(), [1, 2, 3]);
    assert.deepEqual(replay.sourceVersions, [published[3], ...published.slice(0, 3).sort()].map((version) => ({ id: 'source', version })));
    assert.deepEqual(replay.touches[0].event.payload.targets[0], sourceTarget);

    const policy = join(root, 'p', 'policy');
    mkdirSync(policy, { recursive: true });
    const writer = { namespace: 'p', writer: 'policy' };
    const subject = 'source/p/attempt';
    writeFileSync(join(policy, 'policy.ndjson'), [
        '{"schema":"canvas-events-1","document":"work","scope":"p/policy"}',
        JSON.stringify({ writer, subject, lamport: 6, kind: 'item.put@1', payload: { layer: 'control', title: 'Source policy' } }),
        JSON.stringify({ writer, subject, lamport: 7, kind: 'item.tag@1', payload: { tag: 'private/source' } }),
        '',
    ].join('\n'));
    assert.deepEqual((await live.manifest()).documents, []);
    await assert.rejects(live.document({ id: 'source', sequence: published[0] }), { code: 'gone', field: 'sequence' });
    const denied = join(dir, 'denied-archive');
    run('archive', root, 'p/attempt', denied);
    const hidden = JSON.parse(run('replay', denied));
    assert.deepEqual(hidden.entries, []);
    assert.equal(hidden.history, undefined);
    writeFileSync(join(policy, 'policy.ndjson'), '{"schema":"canvas-events-1","document":"work","scope":"p/policy"}\n');
    rmSync(join(root, '.bodies', published[0].slice(0, 2), published[0].slice(2)));
    await assert.rejects(live.document({ id: 'source', sequence: published[0] }), { code: 'not-available' });
    assert.equal(revisionOf(await saved.document({ id: 'source', sequence: published[0] })), 1);
});

test('native live cuts advertise exact source snapshots, including same-turn rewrites', async (t) => {
    const { mkdtempSync, mkdirSync, writeFileSync, renameSync, appendFileSync, rmSync } = require('node:fs');
    const { tmpdir } = require('node:os');
    const { join } = require('node:path');
    const { blobId, fileRef } = require('../tools/format/layered_doc.js');
    const { createHttpProvider } = require('../src/provider.js');
    const { builtTool, startCanvasServer } = require('./support.js');
    const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');
    if (!exe) return t.skip('build the native CLI');

    const work = mkdtempSync(join(tmpdir(), 'canvas-live-snapshot-'));
    t.after(() => rmSync(work, { recursive: true, force: true }));
    const root = join(work, 'scopes');
    const source = join(work, 'source.json');
    const staging = join(work, 'source.next');
    const segment = join(root, 'p', 'a', 'writer.ndjson');
    mkdirSync(join(root, 'p', 'a'), { recursive: true });
    mkdirSync(join(root, '.canvas-scopes'));
    const header = '{"schema":"canvas-events-1","document":"fixture","scope":"p/a"}\n';
    writeFileSync(segment, header);

    function publish(value) {
        const text = `int count = ${value};\n`;
        const turn = {
            schema: 'layered-doc-1', turn: 1, files: { 'count.cpp': fileRef(value, blobId(text)) },
            blocks: [], texts: { [blobId(text)]: text }, eventsFrom: 0,
            layers: { issues: [{ id: 'secret', title: 'Unchecked layer must never reach the source projection' }] },
        };
        writeFileSync(staging, JSON.stringify([{ path: 'work/layers/turn-1.json', text: JSON.stringify(turn) }]));
        renameSync(staging, source);
    }

    const base = await startCanvasServer(t, exe, { SUB0CANVAS_SCOPE_ROOT: root, SUB0CANVAS_LIVE_SNAPSHOT: source });
    const provider = createHttpProvider(base + '/event-provider/live', { schema: 'canvas-event-provider-1' });
    const cuts = [];
    let checkedPartial = false;
    const reader = createProviderReader({
        ...provider, async changes(options) {
            const page = await provider.changes({ ...options, limit: 1 });
            if (page.next) {
                assert.equal(page.documents, undefined);
                checkedPartial = true;
            }
            return page;
        },
    }, { commit: (cut) => cuts.push(cut) });
    t.after(() => reader.close());
    assert.deepEqual((await provider.manifest()).documents, []);
    await reader.refresh();
    assert.deepEqual(cuts.at(-1).entries, []);

    function readValue(entries, value) {
        const turn = JSON.parse(entries[0].text);
        assert.equal(turn.turn, 1);
        assert.deepEqual(Object.values(turn.texts), [`int count = ${value};\n`]);
        assert.deepEqual(turn.layers, {});
    }

    publish(1);
    const initial = (await provider.manifest()).documents[0];
    await reader.refresh();
    readValue(cuts.at(-1).entries, 1);

    publish(2);
    appendFileSync(segment, JSON.stringify({ writer: { namespace: 'p', writer: 'one' }, lamport: 3,
        kind: 'item.put@1', subject: 'issues/example', payload: { layer: 'issues', title: 'New item' } }) + '\n');
    writeFileSync(join(root, 'p', 'a', 'second.ndjson'), header + JSON.stringify({ writer: { namespace: 'p', writer: 'two' }, lamport: 4,
        kind: 'item.put@1', subject: 'issues/another', payload: { layer: 'issues', title: 'Second lane' } }) + '\n');
    await reader.refresh();
    readValue(cuts.at(-1).entries, 2);
    assert.equal(checkedPartial, true);
    assert.deepEqual(cuts.at(-1).events.map((entry) => entry.subject), ['issues/example', 'issues/another']);
    const updated = (await provider.manifest()).documents[0];
    assert.notEqual(updated.sequence, initial.sequence);
    readValue(await provider.document(initial), 1);

    const count = cuts.length;
    writeFileSync(staging, '{');
    renameSync(staging, source);
    appendFileSync(segment, JSON.stringify({ writer: { namespace: 'p', writer: 'one' }, lamport: 5,
        kind: 'item.put@1', subject: 'issues/retained', payload: { layer: 'issues', title: 'Retained item' } }) + '\n');
    await assert.rejects(reader.refresh(), { code: 'not-available' });
    assert.equal(cuts.length, count);
    publish(3);
    await reader.refresh();
    readValue(cuts.at(-1).entries, 3);
    assert.deepEqual(cuts.at(-1).events.map((entry) => entry.subject), ['issues/retained']);
    await assert.rejects(provider.document(initial), { code: 'gone', field: 'sequence' });
    rmSync(source);
    await reader.refresh();
    assert.deepEqual(cuts.at(-1).entries, []);
    await assert.rejects(provider.document(updated), { code: 'gone', field: 'sequence' });
});

test('a provider pin reopens the exact archived snapshot and refuses a different publication', async (t) => {
    const { execFileSync } = require('node:child_process');
    const fs = require('node:fs');
    const { join } = require('node:path');
    const { tmpdir } = require('node:os');
    const { builtTool, startCanvasServer } = require('./support.js');
    const { createHttpProvider } = require('../src/provider.js');
    const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');
    if (!exe) return t.skip('build the native CLI');
    const directory = fs.mkdtempSync(join(tmpdir(), 'canvas-pinned-archive-'));
    t.after(() => fs.rmSync(directory, { recursive: true, force: true }));
    const root = join(directory, 'scopes');
    const attempt = join(root, 'p', 'a');
    const archive = join(directory, 'archive');
    const source = join(directory, 'snapshot.json');
    fs.mkdirSync(attempt, { recursive: true });
    fs.writeFileSync(join(attempt, 'writer.ndjson'),
        '{"schema":"canvas-events-1","document":"fixture","scope":"p/a"}\n' +
        '{"kind":"note@1","writer":{"namespace":"p","writer":"writer"},"lamport":9007199254740993,"subject":"source"}\n');
    const snapshot = {
        schema: 'layered-doc-1', turn: 1, files: {}, blocks: [], eventsFrom: 0,
        layers: { notes: [{ id: 'private-note', title: 'omit raw layer' }] },
    };
    execFileSync(exe, ['scope', 'seal', root, 'p/a']);
    fs.writeFileSync(source, JSON.stringify([{ path: 'work/layers/turn-2.json', text: JSON.stringify(snapshot) }]));
    assert.throws(() => execFileSync(exe, ['scope', 'archive', root, 'p/a', archive, '--snapshot', source], { stdio: 'pipe' }),
        /turn number does not match/);
    assert.equal(fs.existsSync(archive), false);
    fs.writeFileSync(source, JSON.stringify([{ path: 'work/layers/turn-1.json', text: JSON.stringify(snapshot) }]));
    execFileSync(exe, ['scope', 'archive', root, 'p/a', archive, '--snapshot', source]);
    // The worker must reopen the archived bytes, even after the original producer disappears.
    fs.rmSync(source);
    const base = await startCanvasServer(t, exe, { SUB0CANVAS_ARCHIVE: archive });
    const browser = () => createHttpProvider(base + '/event-provider/archive', { schema: 'canvas-event-provider-1' });
    const first = browser();
    const offered = await first.manifest();
    assert.equal(offered.documents.length, 1);
    assert.match(offered.pin, /9007199254740993/);
    const policyView = (await first.document(offered.documents[0]))[0];
    assert.deepEqual(JSON.parse(policyView.text).layers, {});
    assert.equal(policyView.path, 'work/layers/turn-1.json');

    const reopened = browser();
    const same = await reopened.manifest({ pin: offered.pin });
    assert.deepEqual(same.documents, offered.documents);
    await assert.rejects(reopened.manifest({ pin: offered.pin + 'different' }), (error) => error.code === 'gone');
    await assert.rejects(reopened.document({ ...same.documents[0], sequence: 'different' }), (error) => error.code === 'gone');

    const different = join(directory, 'same frontier, different source');
    fs.writeFileSync(source, JSON.stringify([{ path: 'work/layers/turn-2.json', text: JSON.stringify({ ...snapshot, turn: 2 }) }]));
    execFileSync(exe, ['scope', 'archive', root, 'p/a', different, '--snapshot', source]);
    const alternate = await startCanvasServer(t, exe, { SUB0CANVAS_ARCHIVE: different });
    const competing = createHttpProvider(alternate + '/event-provider/archive', { schema: 'canvas-event-provider-1' });
    const alternatePin = JSON.parse((await competing.manifest()).pin);
    assert.deepEqual(alternatePin.frontier, JSON.parse(offered.pin).frontier);
    await assert.rejects(competing.manifest({ pin: offered.pin }), (error) => error.code === 'gone');
});
