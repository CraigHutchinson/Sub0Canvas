'use strict';
// Requirements checked here: R-EXT-2, R-EXT-3, R-EXT-7.

// Rule-level tests for the views and extensions contract (docs/clean/views-and-extensions/spec.md).
// Each test names the spec rules it pins. They run on the pure modules: no viewer, no DOM.

const assert = require('node:assert/strict');
const test = require('node:test');
const { compile, compileViewSpec } = require('../src/extensions.js');
const { layoutGraph } = require('../src/graph.js');

const base = { schema: 'view-spec-1', id: 'v', label: 'V', layer: 'plan', renderer: 'list@1' };
const manifest = (over = {}) => ({ schema: 'extension-1', id: 'ext', views: [base], pages: [], panels: [], ...over });
const refused = (value, pattern) => assert.throws(() => compile([value]), pattern);

test('S2: identifiers and labels are bounded and non-blank', () => {
    for (const bad of ['Ext', '1ext', 'e_x', '', 'a'.repeat(65)]) refused(manifest({ id: bad }), /invalid extension-1/);
    compile([manifest({ id: 'a'.repeat(64) })]);
    assert.throws(() => compileViewSpec({ ...base, label: '   ' }), /invalid view-spec-1/);
    assert.throws(() => compileViewSpec({ ...base, label: 'x'.repeat(161) }), /invalid view-spec-1/);
    compileViewSpec({ ...base, label: 'x'.repeat(160) });
});

test('S3, S4: ids are unique per kind and pages and panels name only their own views', () => {
    refused(manifest({ views: [base, base] }), /duplicate view/);
    const page = { id: 'p', title: 'P', views: ['v'] };
    refused(manifest({ pages: [page, page] }), /duplicate page/);
    const panel = { id: 'q', title: 'Q', slot: 'nav', view: 'v' };
    refused(manifest({ panels: [panel, panel] }), /duplicate panel/);
    refused(manifest({ pages: [{ ...page, views: [] }] }), /invalid page/);
    refused(manifest({ pages: [{ ...page, views: ['v', 'v'] }] }), /invalid page/);
    refused(manifest({ pages: [{ ...page, views: ['other'] }] }), /undefined view/);
    refused(manifest({ panels: [{ ...panel, slot: 'footer' }] }), /invalid panel/);
    refused(manifest({ panels: [{ ...panel, view: 'other' }] }), /undefined view/);
    refused(manifest({ pages: [{ ...page, extra: 1 }] }), /invalid page/);
    const two = compile([manifest({ pages: [page] }), manifest({ id: 'ext2', pages: [page] })]);
    assert.deepEqual([...two.pages.keys()], ['ext/p', 'ext2/p']);
});

test('S5: selectors are scalar names or data paths of at most five components and 160 units', () => {
    const select = (field) => compileViewSpec({ ...base, columns: [{ label: 'C', field }] });
    for (const ok of ['id', 'number', 'kind', 'title', 'detail', 'source', 'state', 'data.a', 'data.a.b.c.d', 'data._x-1']) select(ok);
    for (const bad of ['data', 'data.a.b.c.d.e', 'data.', 'data.1a', 'data..a', 'links', 'anchors', 'data.a b', 'x'.repeat(161), 'data.' + 'a'.repeat(160)])
        assert.throws(() => select(bad), /invalid view field/, bad);
});

test('S7, S8: default column, column count and the twelve-selector limit', () => {
    assert.deepEqual(compileViewSpec(base).tableFields.map((f) => f.label), ['Item']);
    assert.throws(() => compileViewSpec({ ...base, columns: [] }), /invalid view columns/);
    const column = (i) => ({ label: 'c' + i, field: 'title' });
    compileViewSpec({ ...base, columns: Array.from({ length: 12 }, (_, i) => column(i)) });
    assert.throws(() => compileViewSpec({ ...base, columns: Array.from({ length: 13 }, (_, i) => column(i)) }), /invalid view columns/);
    compileViewSpec({ ...base, lines: Array(11).fill('state') });
    assert.throws(() => compileViewSpec({ ...base, lines: Array(12).fill('state') }), /invalid view lines/);
    const badge = { field: 'data.n', tone: 'ok', when: 'present' };
    compileViewSpec({ ...base, renderer: 'graph@1', lines: Array(9).fill('state'), badges: [badge, badge] });
    assert.throws(() => compileViewSpec({ ...base, renderer: 'graph@1', lines: Array(9).fill('state'), badges: [badge, badge, badge] }), /invalid graph badges/);
});

test('S9: budgets are bounded integers', () => {
    const budget = (value) => () => compileViewSpec({ ...base, budget: value });
    assert.deepEqual(compileViewSpec(base).budget, { rows: 100, chars: 32_768, edges: 400 });
    compileViewSpec({ ...base, budget: { rows: 1, chars: 1, edges: 0 } });
    for (const bad of [{ rows: 0 }, { rows: 101 }, { rows: 1.5 }, { chars: 32_769 }, { edges: -1 }, { edges: 401 }, { edges: '4' }, { other: 1 }])
        assert.throws(budget(bad), /invalid view budget/, JSON.stringify(bad));
});

test('S10, S17, S18: graph declarations are checked on every renderer', () => {
    const graph = (extra) => () => compileViewSpec({ ...base, ...extra });
    assert.throws(graph({ edges: [{ link: 'a', direction: 'sideways' }] }), /invalid graph edge/);
    assert.throws(graph({ edges: [{ link: 'a', direction: 'source-first' }, { link: 'a', direction: 'target-first' }] }), /invalid graph edge/);
    assert.throws(graph({ contain: { link: 'a' }, edges: [{ link: 'a', direction: 'source-first' }] }), /invalid graph edge/);
    const edges = Array.from({ length: 13 }, (_, i) => ({ link: 'k' + i, direction: 'source-first' }));
    assert.throws(graph({ edges }), /invalid graph edges/);
    for (const badge of [{ field: 'state', tone: 'loud', when: 'present' }, { field: 'state', tone: 'ok', when: 'always' }, { field: 'state', tone: 'ok' }])
        assert.throws(graph({ badges: [badge] }), /invalid graph badge/);
    compileViewSpec({ ...base, badges: ['neutral', 'warn', 'ok'].map((tone) => ({ field: 'state', tone, when: 'present' })) });
    assert.equal(compileViewSpec({ ...base, live: { key: 'data.feed' } }).graph.live.label, 'Live');
    assert.throws(graph({ live: { key: 'run()' } }), /invalid view field/);
});

// Layout level. Items are { id, links }; the graph reads only keys and links (S19).
const spec = { contain: 'in', edges: new Map([['after', 'target-first']]) };
const budget = { rows: 100, edges: 400 };
const layout = (items) => layoutGraph(items, spec, budget, 30);
const link = (kind, key) => ({ kind, key });

test('S22: an empty window, a self-containment and a duplicated id lay out and are reported', () => {
    const empty = layout([]);
    assert.equal(empty.nodes.length, 0);
    assert.equal(empty.invalid + empty.cyclic + empty.outside, 0);
    const self = layout([{ id: 'a', links: [link('in', 'a')] }]);
    assert.equal(self.nodes.length, 1);
    assert.equal(self.invalid, 1);
    assert.equal(self.nodes[0].parent, undefined);
    const twice = layout([{ id: 'a' }, { id: 'a' }, { id: 'b', links: [link('after', 'a')] }]);
    assert.equal(twice.nodes.length, 3);
    assert.equal(twice.outside, 1, 'a link to a duplicated id names no one');
    assert.equal(new Set(twice.nodes.map((n) => n.key)).size, 3, 'each copy keeps a distinct key');
});

test('S22: two parents flatten the child and count both choices', () => {
    const g = layout([{ id: 'p' }, { id: 'q' }, { id: 'c', links: [link('in', 'p'), link('in', 'q')] }]);
    assert.equal(g.invalid, 2);
    assert.equal(g.nodes[2].parent, undefined);
});

test('S22: keys that are object-property names are ordinary keys', () => {
    const g = layout([{ id: '__proto__' }, { id: 'constructor', links: [link('after', '__proto__'), link('after', 'toString')] }]);
    assert.equal(g.nodes.length, 2);
    assert.equal(g.outside, 1);
    assert.deepEqual(g.edges, [{ from: 0, to: 1, count: 1 }]);
});

test('S21, S24: a 100-deep containment chain lays out; its size is the recorded, unbounded one', () => {
    const chain = Array.from({ length: 100 }, (_, i) => ({ id: 'n' + i, links: i ? [link('in', 'n' + (i - 1))] : [] }));
    const g = layout(chain);
    assert.equal(g.nodes.length, 100);
    assert.equal(g.nodes[99].depth, 100);
    assert.ok(g.height > 6000, 'documents the unbounded size: change S24 with any cap');
});

test('S25: a malformed link entry is skipped, not fatal', () => {
    for (const bad of [null, undefined, 3, 'in', {}, { kind: 'after' }, { key: 'a' }, { kind: 5, key: 'a' }]) {
        const g = layout([{ id: 'a', links: [bad, link('after', 'b')] }, { id: 'b' }]);
        assert.equal(g.nodes.length, 2, String(bad));
        assert.deepEqual(g.edges, [{ from: 1, to: 0, count: 1 }], String(bad));
    }
    assert.equal(layout([{ id: 'a', links: 'nope' }]).nodes.length, 1);
});

test('P9: a graph ends one padding past its rightmost node, and an empty one is only padding', () => {
    assert.equal(layout([]).width, 32);
    const chain = layout([{ id: 'a' }, { id: 'b', links: [link('after', 'a')] }]);
    assert.equal(chain.width, Math.max(...chain.nodes.map((n) => n.x + n.width)) + 16);
});
