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
