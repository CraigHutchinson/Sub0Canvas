'use strict';

// The viewer's reading of a layer item (docs/clean/layer-item/spec.md, rules L10 to L12): what validation refuses and how loading fills the gaps.

const test = require('node:test');
const assert = require('node:assert/strict');
const M = require('../src/model.js');

const turn = (layers, layerMeta) => ({ schema: 'layered-doc-1', turn: 1, files: {}, blocks: [], eventsFrom: 0, layers, ...(layerMeta ? { layerMeta } : {}) });
const load = (t) => {
    const { docs, problems } = M.loadEntries([{ path: 'layers/turn-1.json', text: JSON.stringify(t) }]);
    return { turn: docs[0]?.turns[0], problems };
};

test('L10: an item needs a non-empty string id and an anchors array, and a known confidence', () => {
    const errs = (item) => M.validateTurn(turn({ issues: [item] }));
    assert.deepEqual(errs({ id: 'a', anchors: [] }), []);
    assert.equal(errs({ anchors: [] }).length, 1);
    assert.equal(errs({ id: '', anchors: [] }).length, 1);
    assert.equal(errs({ id: 7, anchors: [] }).length, 1);
    assert.equal(errs({ id: 'a' }).length, 1);
    assert.equal(errs({ id: 'a', anchors: {} }).length, 1);
    assert.equal(errs({ id: 'a', anchors: [{ confidence: 'maybe' }] }).length, 1);
    for (const confidence of ['exact', 'suspect', 'none', undefined]) assert.deepEqual(errs({ id: 'a', anchors: [{ confidence }] }), []);
    assert.deepEqual(errs({ id: 'a', anchors: [], somethingNew: { nested: true } }), [], 'unknown fields are allowed');
});

test('L10: a layer is an array inside an object', () => {
    assert.equal(M.validateTurn(turn({ issues: {} })).length, 1);
    assert.equal(M.validateTurn({ ...turn({}), layers: [] }).length, 1);
    assert.deepEqual(M.validateTurn({ ...turn({}), layers: undefined }), []);
});

test('L11: loading fills number, tags, links and anchor defaults and keeps unknown fields', () => {
    const { turn: t, problems } = load(turn({ issues: [
        { id: 'a', anchors: [{ line: 3 }], state: 'done', data: { n: 1 }, extra: 'kept' },
        { id: 'b', number: 9, anchors: [], tags: ['x', 4, null, 'y'], links: [{ kind: 'fixes', key: 'a' }, null, { kind: 'fixes' }, { key: 'a' }, { kind: 1, key: 'a' }, 'text'] },
        { id: 'c', number: 1.5, anchors: [], tags: 'x', links: 'y' },
    ] }));
    assert.deepEqual(problems, []);
    const [a, b, c] = t.layers.issues;
    assert.equal(a.number, 1, 'absent number is the place in the layer');
    assert.equal(b.number, 9, 'an integer number is kept');
    assert.equal(c.number, 3, 'a non-integer number is replaced');
    assert.deepEqual(a.tags, []);
    assert.deepEqual(a.links, []);
    assert.deepEqual(b.tags, ['x', 'y']);
    assert.deepEqual(b.links, [{ kind: 'fixes', key: 'a' }]);
    assert.deepEqual(c.tags, []);
    assert.deepEqual(c.links, []);
    assert.deepEqual(a.anchors, [{ blockId: '', path: '', line: 3, confidence: 'none' }]);
    assert.equal(a.state, 'done');
    assert.deepEqual(a.data, { n: 1 });
    assert.equal(a.extra, 'kept');
});

test('L11: layer metadata defaults each text to empty', () => {
    const { turn: t } = load(turn({ issues: [] }, { issues: { label: 'Issues', description: 4, producer: null }, bare: 'x' }));
    assert.deepEqual(t.layerMeta.issues, { label: 'Issues', description: '', producer: '' });
    assert.deepEqual(t.layerMeta.bare, { label: '', description: '', producer: '' });
});

test('L11: a layer with a null list loads as empty', () => {
    const { turn: t } = load({ ...turn({}), layers: { issues: null } });
    assert.deepEqual(t.layers.issues, []);
});

test('L10, L11: a malformed item or anchor is reported, and loading does not throw', () => {
    const cases = {
        'an item that is null': [null],
        'an item that is a string': ['a'],
        'anchors that are an object': [{ id: 'a', anchors: {} }],
        'an anchor that is null': [{ id: 'a', anchors: [null] }],
        'an anchor that is a number': [{ id: 'a', anchors: [3] }],
    };
    for (const [name, items] of Object.entries(cases)) {
        const errors = M.validateTurn(turn({ issues: items }));
        assert.ok(errors.length >= 1, `${name}: validation reports it`);
        const { turn: t, problems } = load(turn({ issues: items }));
        assert.ok(problems.length >= 1, `${name}: loading reports it`);
        assert.ok(Array.isArray(t.layers.issues), `${name}: the layer still loads`);
        for (const item of t.layers.issues) {
            assert.equal(typeof item.id, 'string', `${name}: every loaded item is a record with an id`);
            assert.ok(item.anchors.every((a) => a && typeof a === 'object'), `${name}: every loaded anchor is a record`);
        }
    }
    assert.deepEqual(load(turn({ issues: [null, { id: 'ok', anchors: [] }] })).turn.layers.issues.map((i) => i.id), ['ok'], 'a bad item is dropped, its neighbours stay');
    assert.deepEqual(load(turn({ issues: [{ id: 'a', anchors: {} }] })).turn.layers.issues[0].anchors, [], 'non-array anchors load as none');
});

test('L17: valid document-qualified source anchors join the anchors; an ordinary load carries no placement', () => {
    const item = {
        id: 'a', anchors: [{ path: 'x.cpp', line: 1 }],
        sourceAnchors: [
            { document: 'doc-1', source: { path: 'src/a.cpp', line: 7, column: 3 } },
            { document: '', source: { path: 'src/b.cpp' } },
            { document: 'doc-1', source: { path: '' } },
            { document: 'doc-1' },
            null,
        ],
        sourcePlacements: ['placed'],
    };
    const { turn: t } = load(turn({ issues: [item] }));
    const anchors = t.layers.issues[0].anchors;
    assert.equal(anchors.length, 2, 'one local anchor and one valid document anchor');
    assert.deepEqual(anchors[1], { document: 'doc-1', source: { path: 'src/a.cpp', line: 7, column: 3 }, path: 'src/a.cpp', line: 7, column: 3, placement: null });
    assert.deepEqual(load(turn({ issues: [{ id: 'b', anchors: [], sourceAnchors: 'nope' }] })).turn.layers.issues[0].anchors, []);
});
