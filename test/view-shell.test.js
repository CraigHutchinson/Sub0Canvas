'use strict';
// Requirements checked here: R-EXT-1, R-EXT-2, R-EXT-3, R-EXT-4, R-EXT-5, R-EXT-6.

const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { once } = require('node:events');
const { createServer } = require('node:http');
const { blobId, fileRef } = require('../tools/format/layered_doc.js');
const { readEntries, builtTool } = require('./support.js');
const { execFileSync } = require('node:child_process');
const { compile: compileExtensions, compileViewSpec, projectViewRows } = require('../src/extensions.js');
const { layoutGraph } = require('../src/graph.js');
const test = require('node:test');
const foldTool = builtTool('sub0canvas', 'SUB0CANVAS_EXE');
const vm = require('node:vm');

function loadViewer() {
    const browser = Object.assign(new EventTarget(), { AbortController, URLSearchParams, TextEncoder, TextDecoder, setTimeout, clearTimeout });
    browser.window = browser;
    const context = vm.createContext(browser);
    for (const file of ['model.js', 'block-reference.js', 'fold-model.js', 'commands.js', 'markdown.js', 'provider.js', 'extensions.js', 'graph.js', 'view.js']) {
        const filename = require.resolve('../src/' + file);
        vm.runInContext(fs.readFileSync(filename, 'utf8'), context, { filename });
    }
    return browser;
}

class Element extends EventTarget {
    constructor(tag = 'div', document) {
        super();
        this.tagName = tag.toUpperCase();
        this.ownerDocument = document;
        this.nodeType = 1;
        this.className = '';
        this.dataset = {};
        this.value = '';
        this.style = {};
        this.scrollTop = 0;
        this.classList = {
            toggle: (name, present) => {
                const classes = new Set(this.className.split(/\s+/).filter(Boolean));
                if (present) classes.add(name);
                else classes.delete(name);
                this.className = [...classes].join(' ');
            },
            add: (name) => this.classList.toggle(name, true),
        };
        this.childNodes = [];
        this.attributes = new Map();
    }
    append(...children) {
        for (const child of children) this.insertBefore(child, null);
    }
    insertBefore(child, before) {
        if (!child.nodeType) child = this.ownerDocument.createTextNode(String(child));
        if (child === before) return;
        child.remove();
        const index = before ? this.childNodes.indexOf(before) : this.childNodes.length;
        assert.ok(index >= 0);
        this.childNodes.splice(index, 0, child);
        child.parentNode = this;
    }
    remove() {
        if (!this.parentNode) return;
        if (this.ownerDocument.activeElement === this) this.ownerDocument.activeElement = null;
        this.parentNode.childNodes.splice(this.parentNode.childNodes.indexOf(this), 1);
        this.parentNode = null;
    }
    replaceChildren(...children) {
        while (this.firstChild) this.firstChild.remove();
        this.append(...children);
    }
    get firstChild() { return this.childNodes[0] ?? null; }
    get nextSibling() { return this.parentNode?.childNodes[this.parentNode.childNodes.indexOf(this) + 1] ?? null; }
    querySelector(selector) {
        for (const child of this.childNodes) {
            if (child.nodeType !== 1) continue;
            if (child.matches(selector)) return child;
            const found = child.querySelector(selector);
            if (found) return found;
        }
        return null;
    }
    /** Every descendant a selector matches, in document order; a space between simple selectors means "inside". */
    querySelectorAll(selector) {
        const parts = selector.trim().split(/\s+/);
        const found = [];
        const walk = (node) => {
            for (const child of node.childNodes) {
                if (child.nodeType !== 1) continue;
                if (child.matches(parts.at(-1))) {
                    let up = child.parentNode, index = parts.length - 2;
                    for (; index >= 0 && up; up = up.parentNode) if (up.nodeType === 1 && up.matches(parts[index])) --index;
                    if (index < 0) found.push(child);
                }
                walk(child);
            }
        };
        walk(this);
        return found;
    }
    matches(selector) {
        const [, tag, classes, attr, expected] =
            /^(\w+)?((?:\.[\w-]+)*)(?:\[([\w-]+)="([^"]*)"\])?$/.exec(selector);
        return (!tag || this.tagName === tag.toUpperCase())
            && classes.split('.').slice(1).every((name) => this.className.split(/\s+/).includes(name))
            && (!attr || this.getAttribute(attr) === expected);
    }
    setAttribute(name, val) {
        const value = String(val);
        this.attributes.set(name, value);
        if (name.startsWith('data-')) this.dataset[name.slice(5)] = value;
        if (name === 'value') this.value = value;
        if (name === 'class') this.className = value;
    }
    getAttribute(name) { return this.attributes.get(name) ?? null; }
    removeAttribute(name) {
        this.attributes.delete(name);
        if (name.startsWith('data-')) delete this.dataset[name.slice(5)];
        if (name === 'class') this.className = '';
    }
    click() { this.onclick?.(); this.dispatchEvent(new Event('click')); }
    input() { this.oninput?.({ currentTarget: this }); this.dispatchEvent(new Event('input')); }
    focus() { this.ownerDocument.activeElement = this; }
    getBoundingClientRect() { return { top: 0, bottom: 100 }; }
    scrollIntoView() { this.scrollRequests = (this.scrollRequests ?? 0) + 1; }
    get textContent() { return this.childNodes.map((child) => child.textContent).join(''); }
    set textContent(value) { this.replaceChildren(...(value === '' || value === null || value === undefined ? [] : [String(value)])); }
}

class TextNode extends Element {
    constructor(value, document) {
        super('text', document);
        this.nodeType = 3;
        this.data = value;
    }
    get textContent() { return this.data; }
}

function makeHost(browser) {
    const document = {
        defaultView: browser,
        createElement: (tag) => new Element(tag, document),
        createElementNS: (namespace, tag) => Object.assign(new Element(tag, document), { namespaceURI: namespace }),
        createTextNode: (text) => new TextNode(text, document),
    };
    browser.innerHeight = 900;
    const host = new Element('main', document);
    const part = (name) => host.querySelector(`[data-canvas-part="${name}"]`);
    for (const name of ['app', 'provider', 'streams', 'activity', 'nav', 'centre', 'inspector', 'turns', 'doc-select', 'problems', 'drop', 'pick-dir', 'pick-files', 'load-demo']) {
        const slot = new Element(name === 'doc-select' ? 'select' : 'div', document);
        slot.setAttribute('data-canvas-part', name);
        host.append(slot);
    }
    return { host, part };
}

function makeEntries(turns) {
    return turns.map((turn) => ({
        path: `layers/turn-${turn}.json`,
        text: JSON.stringify({ schema: 'layered-doc-1', turn, files: {}, blocks: [], eventsFrom: 0, layers: {} }),
    }));
}

const fixtureExtension = require('../fixtures/front-door/extension.json');

function extensionEntries() {
    const entries = makeEntries([1]);
    const turn = JSON.parse(entries[0].text);
    turn.layers.review = [{ id: 'finding', title: '<sample finding>', anchors: [] }];
    entries[0].text = JSON.stringify(turn);
    return entries;
}

test('a data extension contributes a scoped page and panel only to its own host', () => {
    const browser = loadViewer();
    const plain = makeHost(browser);
    const extended = makeHost(browser);
    const route = {
        hash: '#turn=1&page=review-fixture%2Ffindings',
        read() { return this.hash; },
        replace(hash) { this.hash = hash; },
        subscribe() {},
    };
    const base = browser.S0CanvasViewer.mount(plain.host);
    const viewer = browser.S0CanvasViewer.mount(extended.host, {
        demo: extensionEntries(), extensions: [fixtureExtension], route,
    });
    base.load(extensionEntries());
    assert.equal(plain.part('nav').querySelector('.extension-pages'), null);
    assert.equal(plain.part('inspector').querySelector('.extension-panel'), null);
    assert.match(extended.part('centre').textContent, /Findings.*<sample finding>/);
    assert.match(extended.part('inspector').textContent, /Review queue.*<sample finding>/);
    assert.equal(extended.part('centre').querySelector('script'), null);

    extended.part('nav').querySelector('button.layerbtn').click();
    assert.doesNotMatch(route.hash, /page=/);
    extended.part('nav').querySelector('button.extension-page-link').click();
    assert.equal(new URLSearchParams(route.hash.slice(1)).get('page'), 'review-fixture/findings');

    viewer.destroy();
    base.destroy();
});

test('an extension from a provider manifest appears with the document and leaves on local open', async () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const viewer = browser.S0CanvasViewer.mount(host, {
        provider: {
            manifest: async () => ({ documents: [{ id: 'sample', sequence: 1 }], extensions: [fixtureExtension] }),
            document: async () => extensionEntries(),
        },
    });
    await viewer.refreshProvider();
    assert.equal(viewer.state.connection.status, 'Connected');
    assert.match(part('inspector').textContent, /Review queue.*<sample finding>/);
    assert.equal(part('nav').querySelector('button.extension-page-link').textContent, 'Findings');
    viewer.load(extensionEntries());
    assert.equal(part('nav').querySelector('.extension-pages'), null);
    assert.equal(part('inspector').querySelector('.extension-panel'), null);
    viewer.destroy();
});

test('a first read that fails is tried again where nothing is polled, a refused one is not', async () => {
    for (const refused of [false, true]) {
        const browser = loadViewer();
        const { host, part } = makeHost(browser);
        let reads = 0;
        const viewer = browser.S0CanvasViewer.mount(host, {
            providerPollMs: 2,
            provider: {
                manifest: async () => {
                    if (reads++ === 0) throw refused ? Object.assign(new Error('not for you'), { code: 'forbidden' }) : new Error('disconnected');
                    return { documents: [{ id: 'sample', sequence: 1 }], extensions: [fixtureExtension] };
                },
                document: async () => extensionEntries(),
            },
        });
        await viewer.refreshProvider();
        assert.equal(viewer.state.connection.status, 'Provider unavailable');
        for (let turn = 0; turn < 100 && !viewer.state.doc; turn++) await new Promise((done) => setTimeout(done, 2));
        await new Promise((done) => setTimeout(done, 20));
        assert.equal(Boolean(viewer.state.doc), !refused);
        assert.equal(reads, refused ? 1 : 2, 'once shown, nothing is read again');
        if (!refused) assert.match(part('inspector').textContent, /Review queue/);
        viewer.destroy();
    }
});

test('incomplete provider pages never change the registry and a complete cut can revoke it', async () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const frontier = JSON.stringify({ format: 'frontier-1', writers: [] });
    let update = 'initial';
    let retired = false;
    const viewer = browser.S0CanvasViewer.mount(host, {
        providerPollMs: 0,
        provider: {
            manifest: async () => ({ documents: [{ id: 'sample', sequence: 1 }], frontier }),
            document: async () => extensionEntries(),
            changes: async ({ cursor }) => {
                if (update === 'initial') return { entries: [], next: null, frontier, extensions: [fixtureExtension] };
                if (update === 'bad') return { entries: [], next: null, frontier, extensions: null };
                if (update === 'reset') {
                    if (!retired) {
                        retired = true;
                        throw Object.assign(new Error('frontier retired'), { code: 'gone', field: 'frontier' });
                    }
                    return { entries: [], next: null, frontier };
                }
                if (!cursor) return { entries: [], next: 'page-2', extensions: [] };
                if (update === 'incomplete') throw new Error('disconnected');
                return { entries: [], next: null, frontier, ...(update === 'unchanged' ? {} : { extensions: [] }) };
            },
        },
    });
    await viewer.refreshProvider();
    assert.equal(viewer.state.connection.status, 'Connected', viewer.state.connection.error);
    assert.ok(part('inspector').querySelector('.extension-panel'));
    update = 'incomplete';
    await viewer.refreshProvider();
    assert.equal(viewer.state.connection.status, 'Provider unavailable');
    assert.ok(part('inspector').querySelector('.extension-panel'));
    update = 'bad';
    await viewer.refreshProvider();
    assert.match(viewer.state.connection.error, /expected an array/);
    assert.ok(part('inspector').querySelector('.extension-panel'));
    update = 'unchanged';
    await viewer.refreshProvider();
    assert.equal(viewer.state.connection.status, 'Connected');
    assert.ok(part('inspector').querySelector('.extension-panel'));
    update = 'remove';
    await viewer.refreshProvider();
    assert.equal(part('inspector').querySelector('.extension-panel'), null);
    update = 'initial';
    await viewer.refreshProvider();
    assert.ok(part('inspector').querySelector('.extension-panel'));
    update = 'reset';
    await viewer.refreshProvider();
    assert.equal(viewer.state.connection.status, 'Connected');
    assert.equal(part('inspector').querySelector('.extension-panel'), null);
    viewer.destroy();
});

test('extension declarations reject executable fields and identify a renderer fallback', () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    assert.throws(() => compileExtensions([{ ...fixtureExtension, script: 'https://example.test/code.js' }]), /invalid extension-1/);
    assert.throws(() => compileExtensions([fixtureExtension, fixtureExtension]), /duplicate extension/);
    assert.throws(() => compileExtensions([{ ...fixtureExtension, views: [] }]), /undefined view/);

    const extension = structuredClone(fixtureExtension);
    extension.views[0].renderer = 'unavailable@1';
    const viewer = browser.S0CanvasViewer.mount(host, { extensions: [extension] });
    viewer.load(extensionEntries());
    assert.match(part('inspector').textContent, /Renderer "unavailable@1" unavailable.*<sample finding>/);
    extension.views[0].label = 'Changed outside the registry';
    part('nav').querySelector('button.extension-page-link').click();
    assert.match(part('centre').textContent, /Review findings/);
    viewer.destroy();
});

test('view projection visits only its bounded window and reads own scalar fields', () => {
    const base = fixtureExtension.views[0];
    assert.throws(() => compileViewSpec({ ...base, columns: [{ label: 'Invalid', field: 'data.run()' }] }), /invalid view field/);
    assert.throws(() => compileViewSpec({ ...base, template: '<script>' }), /invalid view-spec-1/);
    assert.throws(() => compileViewSpec({ ...base, budget: { rows: 101 } }), /invalid view budget/);
    assert.throws(() => compileViewSpec({ ...base, budget: { chars: 0 } }), /invalid view budget/);
    assert.throws(() => compileViewSpec({ id: base.id, title: base.label, layer: base.layer, renderer: base.renderer }), /invalid view-spec-1/);

    const view = compileViewSpec({ ...base, lines: ['data.inherited', 'data.explicit'], budget: { rows: 2, chars: 3 } });
    const items = new Proxy({ length: 10_000, 0: { id: 'edge', title: '🙂xyz', data: Object.assign(Object.create({ inherited: 'hidden' }), { explicit: 0 }) },
        1: { id: 'blank', title: 'later' } }, {
        get(target, key) {
            assert.ok(Object.hasOwn(target, key), 'projection read past its window');
            return target[key];
        },
    });
    const row = projectViewRows(items, view.listFields, view.budget);
    assert.deepEqual(row, { total: 10_000, shortened: 2, rows: [{ key: 'edge', cells: ['🙂…', '', ''] }] });

    const own = compileViewSpec({ ...base, lines: ['data.inherited', 'data.explicit'], budget: { rows: 1 } });
    assert.deepEqual(projectViewRows(items, own.listFields, own.budget).rows[0].cells, ['🙂xyz', '', '0']);
});

test('versioned specifications render one declared layer as a list and an accessible table within their budgets', () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const entries = makeEntries([1]);
    const turn = JSON.parse(entries[0].text);
    turn.layers.review = [
        { id: 'first', title: 'First finding', state: 'held', data: { score: 0, verified: false, notes: '<audit>' }, anchors: [] },
        { id: 'second', title: 'Second finding', state: 'open', data: { notes: 'x'.repeat(100) }, anchors: [] },
        { id: 'third', title: 'Outside budget', anchors: [] },
    ];
    entries[0].text = JSON.stringify(turn);

    const spec = {
        schema: 'view-spec-1', label: 'Audit', layer: 'review', title: 'title', lines: ['state', 'data.notes'],
        columns: [
            { label: 'Finding', field: 'title' }, { label: 'Score', field: 'data.score' },
            { label: 'Verified', field: 'data.verified' }, { label: 'Notes', field: 'data.notes' },
        ],
        budget: { rows: 2, chars: 48 },
    };
    const extension = {
        schema: 'extension-1', id: 'audit-fixture',
        views: [
            { ...spec, id: 'audit-list', renderer: 'list@1' },
            { ...spec, id: 'audit-table', renderer: 'table@1' },
        ],
        pages: [{ id: 'audit', title: 'Audit evidence', views: ['audit-list', 'audit-table'] }], panels: [],
    };
    const route = { read: () => '#turn=1&page=audit-fixture%2Faudit', replace() {}, subscribe() {} };
    const viewer = browser.S0CanvasViewer.mount(host, { demo: entries, extensions: [extension], route });
    const centre = part('centre');
    const table = centre.querySelector('table');
    assert.ok(table);
    assert.equal(table.querySelector('th').attributes.get('scope'), 'col');
    assert.equal(table.querySelector('tbody').childNodes.length, 2);
    assert.match(table.textContent, /FindingScoreVerifiedNotesFirst finding0false<audit>/);
    assert.match(centre.querySelector('ul').textContent, /First finding.*held.*<audit>/);
    assert.match(centre.textContent, /Showing 2 of 3 items/);
    assert.match(centre.textContent, /Field text shortened/);
    assert.doesNotMatch(centre.textContent, /Outside budget|x{30}/);
    assert.equal(centre.querySelector('audit'), null);
    viewer.destroy();
});

const graphFixture = require('../fixtures/front-door/graph.json');

function graphEntries() {
    return makeEntries([1, 2]).map((entry, index) => {
        const turn = JSON.parse(entry.text);
        turn.layers.plan = graphFixture.items.map((item) => index === 1 && item.id === 'code'
            ? { ...item, state: 'done', data: { ...item.data, issues: 0 } } : item);
        return { ...entry, text: JSON.stringify(turn) };
    });
}

test('a compound graph orders linked parts and keeps node positions when their status changes', () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const entries = graphEntries();
    const extension = graphFixture.extension;
    const route = { read: () => '#turn=1&page=review-plan%2Fplan', replace() {}, subscribe() {} };
    const viewer = browser.S0CanvasViewer.mount(host, { demo: entries, extensions: [extension], route });
    const node = (id) => part('centre').querySelector('[data-graph-node="' + id + '"]');
    const position = (element) => element.attributes.get('style');
    const code = node('code');
    const layout = ['group', 'test', 'code', 'ship'].map((id) => position(node(id)));
    assert.equal(code.attributes.get('data-parent'), 'group');
    const left = (id) => Number(position(node(id)).match(/left:(\d+)px/)[1]);
    assert.ok(left('code') < left('test') && left('test') < left('ship'));
    assert.match(part('centre').querySelector('.graph-edges').textContent, /code → test.*group → ship|group → ship.*code → test/);
    assert.match(code.textContent, /Build.*open.*Issues 2/);
    assert.match(part('centre').textContent, /1 relationship outside this view/);
    assert.match(part('centre').querySelector('.view-list').textContent, /Routing.*Verify.*Build.*Ship/);
    part('turns').querySelector('[title="Next turn"]').click();
    assert.equal(node('code'), code);
    assert.deepEqual(['group', 'test', 'code', 'ship'].map((id) => position(node(id))), layout);
    assert.match(code.textContent, /Build.*done/);
    assert.doesNotMatch(code.textContent, /Issues/);
    viewer.destroy();
});

test('compound layout handles dependency and parent cycles and limits link work', () => {
    const spec = compileViewSpec({ ...graphFixture.extension.views[1], budget: { rows: 5, edges: 7 } });
    const link = (kind, key) => ({ kind, key });
    const graph = layoutGraph([
        { id: 'a', links: [link('partOf', 'b'), link('after', 'b')] },
        { id: 'b', links: [link('partOf', 'a'), link('after', 'a')] },
        { id: 'c', links: [link('after', 'a'), link('after', 'offscreen')] },
        { id: 'd', links: [link('partOf', 'a'), link('partOf', 'b')] },
        { id: 'e', links: [link('after', 'c')] },
        { id: 'offscreen' },
    ], spec.graph, spec.budget, 50);
    assert.equal(graph.nodes.length, 5);
    assert.equal(graph.cyclic, 1);
    assert.equal(graph.invalid, 2);
    assert.equal(graph.outside, 1);
    assert.equal(graph.limited, 2);
    assert.equal(graph.nodes[0].x, graph.nodes[1].x);
    assert.ok(graph.nodes[2].x > graph.nodes[0].x);
    assert.equal(graph.nodes[0].parent, undefined);
    const raised = layoutGraph([{ id: 'a', links: [link('partOf', 'b'), link('partOf', 'c')] }, { id: 'b' }, { id: 'c' }],
        spec.graph, spec.budget, 50);
    assert.equal(raised.invalid, 2);
    assert.equal(raised.nodes[0].parent, undefined);

    const crossed = layoutGraph([
        { id: 'a' }, { id: 'b' }, { id: 'c', links: [link('after', 'b')] }, { id: 'd', links: [link('after', 'a')] },
    ], spec.graph, spec.budget, 50);
    assert.equal(crossed.nodes[0].y, crossed.nodes[3].y);
    assert.equal(crossed.nodes[1].y, crossed.nodes[2].y);
});

test('graph projection inspects at most 100 nodes and 400 links in a large layer', () => {
    const spec = compileViewSpec(graphFixture.extension.views[1]);
    let nodeReads = 0, linkReads = 0;
    const link = { get kind() { ++linkReads; return 'after'; }, key: 'node-0' };
    const layers = new Proxy(Array.from({ length: 100 }, (_, index) =>
        ({ id: 'node-' + index, links: index === 1 ? Array(4_000).fill(link) : [] })), {
        get(target, key) {
            if (key === 'length') return 100_000;
            if (typeof key === 'string' && /^\d+$/.test(key)) ++nodeReads;
            return Reflect.get(target, key);
        },
    });
    const graph = layoutGraph(layers, spec.graph, spec.budget, 50);
    assert.equal(graph.nodes.length, 100);
    assert.equal(nodeReads, 100);
    assert.equal(linkReads, 400);
    assert.equal(graph.limited, 3_600);
    assert.deepEqual(graph.edges, [{ from: 0, to: 1, count: 400 }]);
});

test('an authorized live feed marks only its graph node and a session pin hides live telemetry', async () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const frontier = JSON.stringify({ format: 'frontier-1', writers: [] });
    const route = { read: () => '#turn=1&page=review-plan%2Fplan', replace() {}, subscribe() {} };
    let phase = 'thinking';
    const viewer = browser.S0CanvasViewer.mount(host, {
        route, activity: true, providerPollMs: 0,
        provider: {
            manifest: async () => ({
                documents: [{ id: 'plan', sequence: 1 }], frontier, extensions: [graphFixture.extension],
                feeds: [{ kind: 'text@1', key: 'build', label: 'Building' }],
            }),
            document: async () => graphEntries(),
            state: async () => ({ entries: [], touchIds: [] }),
            live: async ({ key }) => ({ key, phase }),
        },
    });
    await viewer.refreshProvider();
    const node = part('centre').querySelector('[data-graph-node="code"]');
    assert.ok(node.querySelector('.graph-live'));
    assert.equal(part('centre').querySelector('[data-graph-node="test"]').querySelector('.graph-live'), null);
    const style = node.attributes.get('style');
    part('activity').querySelector('[data-action="pin-focus"]').click();
    assert.equal(node.querySelector('.graph-live'), null);
    part('activity').querySelector('[data-action="unpin-focus"]').click();
    await viewer.refreshProvider();
    assert.ok(node.querySelector('.graph-live'));
    phase = 'ended';
    await viewer.refreshProvider();
    assert.equal(node.querySelector('.graph-live'), null);
    assert.equal(node.attributes.get('style'), style);
    assert.equal(part('centre').querySelector('[data-graph-node="code"]'), node);
    viewer.destroy();
});

test('the viewer shell has no consumer-specific name', () => {
    const root = path.join(__dirname, '..');
    const files = fs.readdirSync(path.join(root, 'src'), { recursive: true, withFileTypes: true })
        .filter((entry) => entry.isFile() && /\.(?:js|css|html)$/.test(entry.name))
        .map((entry) => path.join(entry.parentPath ?? entry.path, entry.name));
    for (const file of [path.join(root, 'index.html'), ...files])
        assert.doesNotMatch(fs.readFileSync(file, 'utf8'), /Sub0Squad|\bsquad\b/i, path.relative(root, file));
});

test('a Deficiencies layer uses its metadata and links to exact items in the current turn', () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const entries = makeEntries([1]);
    const turn = JSON.parse(entries[0].text);
    turn.layerMeta = {
        deficiencies: { label: 'Deficiencies', description: 'Known gaps', producer: 'Test gate' },
        review: { label: { tag: 'iframe', attrs: {}, children: [] }, description: 42 },
    };
    turn.layers.deficiencies = [{
        id: 'gap', title: 'Review layering', state: 'held', tags: ['area/projection'], anchors: [],
        links: [
            { kind: 'discusses', key: 'decision', health: 'stale' }, { kind: 'tests', key: 'missing', health: 'missing' },
            { kind: 'blocks', key: 'duplicate', health: 'elsewhere' },
        ],
    }];
    turn.layers.review = [
        { id: 'decision', title: 'Accepted fix', anchors: [] },
        { id: 'duplicate', title: 'Duplicate in review', anchors: [] },
    ];
    turn.layers.notes = [{ id: 'duplicate', title: 'Duplicate in notes', anchors: [] }];
    entries[0].text = JSON.stringify(turn);
    const route = { read: () => '#turn=1&centre=deficiencies', replace() {}, subscribe() {} };
    const viewer = browser.S0CanvasViewer.mount(host, { demo: entries, route });
    assert.match(part('nav').textContent, /Deficiencies.*review/);
    assert.equal(part('nav').querySelector('iframe'), null);
    assert.match(part('centre').textContent, /Deficiencies.*Known gaps.*Test gate.*held.*area\/projection/);
    const links = part('centre').querySelector('.item-links');
    assert.match(links.textContent, /Accepted fixStale.*tests missingMissing.*blocks duplicateOutside this view/);
    const report = part('centre').querySelector('.layer-link-report');
    assert.match(report.textContent, /Link issues \(2\).*decision · Stale.*missing · Missing/);
    assert.doesNotMatch(report.textContent, /duplicate/);
    assert.equal(links.childNodes[1].querySelector('button'), null);
    assert.equal(links.childNodes[2].querySelector('button'), null);
    links.querySelector('button').click();
    assert.equal(viewer.state.centre, 'review');
    assert.equal(viewer.state.item, 'review#decision');
    assert.match(part('centre').querySelector('.card.open').textContent, /Accepted fix/);
    viewer.destroy();
});

test('the shell mounts two independent Canvas hosts without the demo or browser URL', () => {
    const browser = loadViewer();
    const left = makeHost(browser);
    const right = makeHost(browser);
    const first = browser.S0CanvasViewer.mount(left.host);
    const second = browser.S0CanvasViewer.mount(right.host);

    assert.equal(left.part('load-demo').hidden, true);
    assert.doesNotMatch(left.part('centre').textContent, /Load the demo/);
    first.load(makeEntries([1]), 'left');
    second.load(makeEntries([2]), 'right');
    assert.match(left.part('turns').textContent, /turn 1/);
    assert.match(right.part('turns').textContent, /turn 2/);

    left.host.dispatchEvent(new Event('dragenter'));
    assert.equal(left.part('drop').hidden, false);
    assert.equal(right.part('drop').hidden, true);
    first.destroy();
    first.destroy();
    first.load(makeEntries([3]), 'late');
    left.host.dispatchEvent(new Event('dragenter'));
    assert.equal(left.part('drop').hidden, true);
    assert.equal(left.part('turns').textContent, '');
    assert.equal(second.state.turn, 2);
    assert.match(right.part('turns').textContent, /turn 2/);
    second.destroy();
});

test('the browser route preserves a deep link and unregisters on destroy', () => {
    const browser = loadViewer();
    browser.location = new URL('https://canvas.example/path?bundle=example#turn=1');
    browser.history = { replaceState(_state, _title, url) { browser.location = new URL(url, browser.location); } };
    const { host } = makeHost(browser);
    const viewer = browser.S0CanvasViewer.mount(host, {
        demo: makeEntries([1, 2]),
        route: browser.S0CanvasViewer.browserRoute(browser),
    });

    assert.equal(viewer.state.turn, 1);
    browser.location.hash = 'turn=2';
    browser.dispatchEvent(new Event('hashchange'));
    assert.equal(viewer.state.turn, 2);
    assert.equal(browser.location.search, '?bundle=example');
    assert.equal(browser.location.hash, '#turn=2&centre=code');
    viewer.destroy();
    browser.location.hash = 'turn=1';
    browser.dispatchEvent(new Event('hashchange'));
    assert.equal(viewer.state.turn, 2);
});

test('a link that names no place opens the first one, and the anchor keys leave typing and an item without anchors alone', () => {
    const browser = loadViewer();
    browser.location = new URL('https://canvas.example/path#doc=abc&turn=1&centre=review&item=review%23finding&a=1.5');
    browser.history = { replaceState(_state, _title, url) { browser.location = new URL(url, browser.location); } };
    const { host } = makeHost(browser);
    const viewer = browser.S0CanvasViewer.mount(host, { demo: extensionEntries(), route: browser.S0CanvasViewer.browserRoute(browser) });
    assert.equal(viewer.state.docIdx, 0);
    assert.ok(viewer.state.doc);
    assert.equal(viewer.state.a, 0);
    const press = (key, target = {}) => host.dispatchEvent(Object.defineProperty(Object.assign(new Event('keydown'), { key }), 'target', { value: { tagName: 'DIV', ...target } }));
    press(']');
    assert.equal(viewer.state.a, 0, 'the item has no anchor to step to');
    viewer.destroy();

    const { host: typed } = makeHost(browser);
    const stepping = browser.S0CanvasViewer.mount(typed);
    stepping.load(makeEntries([1, 2]));
    const at = stepping.state.turn;
    const other = at === 1 ? '.' : ',';
    const type = (target) => typed.dispatchEvent(Object.defineProperty(Object.assign(new Event('keydown'), { key: other }), 'target', { value: target }));
    for (const target of [{ tagName: 'TEXTAREA' }, { tagName: 'INPUT' }, { tagName: 'SELECT' }, { tagName: 'DIV', isContentEditable: true }]) type(target);
    assert.equal(stepping.state.turn, at);
    type({ tagName: 'DIV' });
    assert.notEqual(stepping.state.turn, at);
    stepping.destroy();
});

test('the root view is in the route: a shared link reopens it, and leaving it takes it out', () => {
    const browser = loadViewer();
    const sets = JSON.stringify([{ target: 'src/', fold: 'declarations', apply: 'subtree' }, { reveal: 'src/a.cpp#2-3' }]);
    browser.location = new URL('https://canvas.example/path#turn=1&raw=1&root=folder&at=src%2Fcore&base=names&budget=65536&sets=' + encodeURIComponent(sets));
    browser.history = { replaceState(_state, _title, url) { browser.location = new URL(url, browser.location); } };
    const { host } = makeHost(browser);
    const viewer = browser.S0CanvasViewer.mount(host, { demo: makeEntries([1, 2]), route: browser.S0CanvasViewer.browserRoute(browser) });
    assert.deepEqual([viewer.state.raw, viewer.state.root, viewer.state.rootPath, viewer.state.rootBase, viewer.state.rootBudget], ['1', 'folder', 'src/core', 'names', 65536]);
    assert.deepEqual(JSON.parse(JSON.stringify(viewer.state.rootSets)), JSON.parse(sets));
    assert.match(browser.location.hash, /raw=1&root=folder&at=src%2Fcore&base=names&budget=65536&sets=/);
    // Values the viewer does not offer are no setting; a path that climbs out of the repository is no folder.
    browser.location.hash = 'turn=1&raw=sideways&root=sideways&at=x&base=nonsense&budget=7&sets=%5B%7B%22target%22%3A%22a%22%2C%22fold%22%3A%22no%22%7D%5D';
    browser.dispatchEvent(new Event('hashchange'));
    assert.deepEqual([viewer.state.raw, viewer.state.root, viewer.state.rootBase, viewer.state.rootBudget, viewer.state.rootSets.length], ['', 'file', '', 0, 0]);
    browser.location.hash = 'turn=1&root=folder&at=..%2Fsecret';
    browser.dispatchEvent(new Event('hashchange'));
    assert.equal(viewer.state.rootPath, '');
    browser.location.hash = 'turn=1&raw=1';
    browser.dispatchEvent(new Event('hashchange'));
    assert.deepEqual([viewer.state.raw, viewer.state.root, viewer.state.fold], ['1', 'file', '']);
    assert.doesNotMatch(browser.location.hash, /budget=|root=/);
    viewer.destroy();
});

test('shared context opens the exact document, turn, block and item', () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const entries = readEntries(path.join(__dirname, '..', 'fixtures', 'demo'));
    const copies = entries.map((entry) => ({ ...entry, path: 'another/' + entry.path }));
    const turn2 = entries.find((entry) => entry.path.endsWith('layers/turn-2.json'));
    const document = turn2.path.split('/layers/')[0];
    const content = JSON.parse(turn2.text);
    const [layer, items] = Object.entries(content.layers).find(([, includes]) => includes.length);
    const item = layer + '#' + items[0].id;
    const target = new URLSearchParams({ document, turn: '2', block: 'b4', item });
    browser.location = new URL('https://canvas.example/#' + target);
    browser.history = { replaceState(_state, _title, url) { browser.location = new URL(url, browser.location); } };
    const viewer = browser.S0CanvasViewer.mount(host, {
        route: browser.S0CanvasViewer.browserRoute(browser), demo: [...copies, ...entries],
    });
    assert.equal(viewer.state.doc.name, document);
    assert.equal(viewer.state.turn, 2);
    assert.equal(viewer.state.block, 'b4');
    assert.equal(viewer.state.item, item);
    assert.equal(viewer.state.centre, layer);
    assert.match(part('inspector').textContent, /b4/);
    assert.equal(new URLSearchParams(part('nav').querySelector('a.context-link').getAttribute('href').slice(1)).get('document'), document);

    for (const [field, value, message] of [
        ['document', 'unknown', 'Document unavailable'],
        ['turn', '999', 'Turn unavailable'],
        ['block', 'b999', 'Block unavailable'],
        ['item', layer + '#unknown', 'Item unavailable'],
        ['file', 'not-the-block.cpp', 'File unavailable'],
    ]) {
        const missing = new URLSearchParams(target);
        missing.set(field, value);
        browser.location.hash = missing.toString();
        browser.dispatchEvent(new Event('hashchange'));
        assert.equal(viewer.state.doc, null);
        assert.match(part('centre').textContent, new RegExp(message));
        assert.equal(browser.location.hash, '#' + missing);
    }
    browser.location.hash = 'frontier=%7B%7D';
    browser.dispatchEvent(new Event('hashchange'));
    assert.equal(viewer.state.doc, null);
    assert.match(part('centre').textContent, /Pin unavailable/);
    viewer.destroy();
});

test('a shared link to an item id used twice in its layer stays closed as ambiguous', () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const entries = readEntries(path.join(__dirname, '..', 'fixtures', 'demo'));
    const turn2 = entries.find((entry) => entry.path.endsWith('layers/turn-2.json'));
    const document = turn2.path.split('/layers/')[0];
    const content = JSON.parse(turn2.text);
    const [layer, items] = Object.entries(content.layers).find(([, includes]) => includes.length);
    const id = items[0].id;
    content.layers[layer].push({ ...items[0], title: 'second of the same id' });
    content.layers.other = [{ ...items[0], title: 'the same id in another layer' }];
    turn2.text = JSON.stringify(content);
    const open = (item) => '#' + new URLSearchParams({ document, turn: '2', item });
    browser.location = new URL('https://canvas.example/' + open(layer + '#' + id));
    browser.history = { replaceState(_state, _title, url) { browser.location = new URL(url, browser.location); } };
    const viewer = browser.S0CanvasViewer.mount(host, { route: browser.S0CanvasViewer.browserRoute(browser), demo: entries });
    assert.equal(viewer.state.doc, null);
    assert.match(part('centre').textContent, /Item ambiguous/);

    browser.location.hash = open('other#' + id);
    browser.dispatchEvent(new Event('hashchange'));
    assert.equal(viewer.state.item, 'other#' + id);
    assert.equal(viewer.state.centre, 'other');
    viewer.destroy();
});

test('a shared live context closes when its selected item leaves the authorized cut', async (t) => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    browser.location = new URL('https://canvas.example/#document=%28attempt%29&turn=1&item=review%23finding');
    browser.history = { replaceState(_state, _title, url) { browser.location = new URL(url, browser.location); } };
    const frontier = '{"format":"frontier-1","writers":[]}';
    let available = true;
    const documents = () => [{ id: 'fixture', sequence: available ? '1' : '2' }];
    const viewer = browser.S0CanvasViewer.mount(host, {
        route: browser.S0CanvasViewer.browserRoute(browser), providerPollMs: 0,
        provider: {
            manifest: async () => ({ frontier, documents: documents() }),
            document: async ({ sequence }) => sequence === '1' ? extensionEntries() : makeEntries([1]),
            changes: async () => ({ frontier, documents: documents(), entries: [], next: null }),
        },
    });
    t.after(() => viewer.destroy());
    await viewer.refreshProvider();
    assert.equal(viewer.state.item, 'review#finding');
    available = false;
    await viewer.refreshProvider();
    assert.equal(viewer.state.doc, null);
    assert.match(part('centre').textContent, /Item unavailable/);
    assert.doesNotMatch(part('centre').textContent, /sample finding/);
    assert.equal(new URLSearchParams(browser.location.hash.slice(1)).get('item'), 'review#finding');
});

test('destroy cancels a pending bundle and ignores a response that arrives after teardown', async () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    let finishFetch;
    let signal;
    browser.fetch = (url, options) => {
        assert.equal(url, 'bundle.json');
        signal = options.signal;
        return new Promise((resolve) => { finishFetch = resolve; });
    };
    const viewer = browser.S0CanvasViewer.mount(host, { bundle: 'bundle.json' });
    viewer.destroy();
    assert.equal(signal.aborted, true);

    finishFetch({ ok: true, json: async () => makeEntries([1]) });
    await new Promise(setImmediate);
    assert.equal(viewer.state.doc, null);
    assert.equal(part('centre').textContent, '');
});

test('a turn update patches visible code and inspector without resetting reader state', () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const viewer = browser.S0CanvasViewer.mount(host);
    viewer.load(readEntries(path.join(__dirname, '..', 'fixtures', 'demo')));
    Object.assign(viewer.state, { turn: 1, file: 'src/parser.cpp', block: 'b4' });
    viewer.render();

    const centre = part('centre');
    const code = centre.querySelector('.code');
    const row = code.querySelector('[data-line="1"]');
    const files = centre.querySelector('.filetree');
    const testsFolder = files.querySelector('[title="tests"]');
    testsFolder.click();
    files.scrollTop = 15;
    code.scrollTop = 80;

    const inspector = part('inspector');
    const history = inspector.querySelector('.history');
    const header = inspector.querySelector('.insphead');
    const search = part('nav').querySelector('input');
    search.value = 'ter';
    search.input();
    search.focus();
    search.selectionStart = 2;
    const before = code.textContent;

    viewer.state.turn = 2;
    viewer.render();
    assert.ok(centre.querySelector('.code') === code, 'preserves code');
    assert.ok(code.querySelector('[data-line="1"]') === row, 'preserves row');
    assert.notEqual(code.textContent, before);
    assert.equal(code.scrollTop, 80);
    assert.ok(centre.querySelector('.filetree') === files, 'preserves files');
    assert.equal(files.scrollTop, 15);
    assert.ok(files.querySelector('[title="tests"]') === testsFolder, 'preserves testsFolder');
    assert.equal(testsFolder.getAttribute('aria-expanded'), 'false');
    assert.match(inspector.textContent, /Anchored here at turn 2/);
    assert.ok(inspector.querySelector('.history') === history, 'preserves history');
    assert.ok(inspector.querySelector('.insphead') === header, 'preserves header');
    assert.equal(viewer.state.block, 'b4');
    assert.ok(part('nav').querySelector('input') === search, 'preserves search');
    assert.ok(host.ownerDocument.activeElement === search, 'preserves search');
    assert.equal(search.value, 'ter');
    assert.equal(search.selectionStart, 2);

    const selectedHeader = code.querySelector('.blockhead.on');
    viewer.state.turn = 3;
    viewer.render();
    assert.ok(code.querySelector('.blockhead.on') === selectedHeader, 'moves the selected block header when its lines change');
    assert.match(selectedHeader.textContent, /16-28/);
    code.querySelector('[data-line="16"]').click();
    assert.equal(viewer.state.block, 'b4', 'a reused line calls its current block action');

    testsFolder.click();
    assert.equal(testsFolder.getAttribute('aria-expanded'), 'true');
    files.querySelector('[title="tests/test_parser.cpp"]').click();
    const opened = centre.querySelector('.code');
    assert.equal(opened.dataset.file, 'tests/test_parser.cpp');
    assert.equal(opened.scrollTop, 0);
    assert.ok(centre.querySelector('.filetree') === files, 'changes file independently of the tree');

    const createElement = host.ownerDocument.createElement;
    let created = 0;
    host.ownerDocument.createElement = (tag) => {
        ++created;
        return createElement(tag);
    };
    viewer.render();
    assert.equal(created, 0, 'an unchanged projection creates no elements');
});

test('the live viewer receives a same-turn rewrite and late writer after HTTP reconnect', async (t) => {
    const browser = loadViewer();
    let retry;
    browser.setTimeout = (callback) => { retry = callback; return 1; };
    browser.clearTimeout = () => { retry = undefined; };
    const { host, part } = makeHost(browser);
    const empty = '{"format":"frontier-1","writers":[]}';
    const first = '{"format":"frontier-1","writers":[{"namespace":"fixture","writer":"a","lamport":8}]}';
    const second = '{"format":"frontier-1","writers":[{"namespace":"fixture","writer":"a","lamport":9007199254740993},{"namespace":"fixture","writer":"b","lamport":3}]}';
    const sequence = (number) => ({ id: 'work', sequence: number });
    const event = (writer, lamport, subject) => ({ kind: 'item.put@1', writer: { namespace: 'fixture', writer }, lamport, subject });
    const entries = (revision) => {
        const path = 'src/a.cpp';
        const text = `int result() {
    return ${revision};
}
`;
        const textId = blobId(text);
        return [{ path: 'work/layers/turn-1.json', text: JSON.stringify({
            schema: 'layered-doc-1', turn: 1, files: { [path]: fileRef(revision, textId) }, texts: { [textId]: text },
            blocks: [{ id: 'b1', name: 'result', path, signature: 'int result()', first: 1, last: 3 }],
            eventsFrom: 0, layers: {},
        }) }];
    };
    let offline = false;
    const changes = [];
    const requests = [];
    const server = createServer(async (request, response) => {
        let body = '';
        for await (const chunk of request) body += chunk;
        const received = JSON.parse(body);
        const { schema, op, id, cursor, frontier } = received;
        requests.push(received);
        const reply = { schema, op, id, ok: true, at: {} };
        response.setHeader('content-type', 'application/json');
        if (op === 'manifest') Object.assign(reply, { documents: [sequence(1)] });
        if (op === 'document') Object.assign(reply, { document: received.document, sequence: received.sequence, entries: entries(received.sequence) });
        if (op === 'changes') {
            changes.push({ frontier, cursor });
            if (offline) {
                response.statusCode = 503;
                Object.assign(reply, { ok: false, error: { code: 'not-available', message: 'Fixture paused' } });
            } else if (frontier === empty) Object.assign(reply, { next: null, frontier: first, entries: [event('a', 8, 'initial')] });
            else if (frontier === first && !cursor) Object.assign(reply, { next: 'page-2', entries: [event('b', 3, 'late lane')] });
            else if (frontier === first) Object.assign(reply, {
                next: null, frontier: second, documents: [sequence(2)], entries: [event('a', 9, 'updated lane')],
            });
            else Object.assign(reply, { next: null, frontier: second, entries: [] });
        }
        response.end(JSON.stringify(reply));
    });
    server.listen(0, '127.0.0.1');
    await once(server, 'listening');
    t.after(() => new Promise((resolve) => server.close(resolve)));
    const provider = browser.S0CanvasProviders.createHttpProvider(`http://127.0.0.1:${server.address().port}/provider`, { schema: 'fixture-1', fetch });
    const viewer = browser.S0CanvasViewer.mount(host, { provider });
    t.after(() => viewer.destroy());

    await viewer.refreshProvider();
    const code = part('centre').querySelector('.code');
    assert.match(code.textContent, /return 1/);
    code.querySelector('.blockhead').click();
    code.scrollTop = 84;
    offline = true;
    await viewer.refreshProvider();
    assert.match(part('provider').textContent, /Provider unavailable/);
    assert.match(code.textContent, /return 1/);

    offline = false;
    assert.equal(typeof retry, 'function');
    await retry();
    assert.match(part('provider').textContent, /Connected/);
    assert.match(part('provider').textContent, /late lane.*updated lane/);
    assert.equal(viewer.state.turn, 1);
    assert.equal(viewer.state.block, 'b1');
    assert.ok(part('centre').querySelector('.code') === code);
    assert.equal(code.scrollTop, 84);
    assert.match(code.textContent, /return 2/);
    await viewer.refreshProvider();
    assert.deepEqual(changes, [
        { frontier: empty, cursor: null },
        { frontier: first, cursor: null },
        { frontier: first, cursor: null },
        { frontier: first, cursor: 'page-2' },
        { frontier: second, cursor: null },
    ]);
    assert.deepEqual(requests.filter((req) => req.op === 'document').map((req) => [req.document, req.sequence]), [['work', 1], ['work', 2]]);
    viewer.destroy();
    assert.equal(retry, undefined);
});

test('a live text view can hold its scroll before a document and then open its saved record', async (t) => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const key = 'planner-call';
    const frontier = '{"format":"frontier-1","writers":[]}';
    const feed = { kind: 'text@1', key, label: 'Sample call' };
    let stage = 0;
    const provider = {
        manifest: async () => ({ documents: [], feeds: [feed] }),
        changes: async () => ({
            frontier, entries: [], next: null,
            documents: stage >= 3 ? [{ id: 'work', sequence: 1 }] : [],
            feeds: stage === 4 ? [] : [feed],
        }),
        document: async () => [{ path: 'work/layers/turn-1.json', text: JSON.stringify({
            schema: 'layered-doc-1', turn: 1, files: {}, blocks: [], eventsFrom: 0,
            layers: { control: [{ id: key, title: 'Saved sample call', detail: 'Tail of the answer', anchors: [] }] },
        }) }],
        live: async () => {
            if (stage === 0) return { key, phase: 'thinking', thinking: { offset: 0, text: 'First thought' } };
            if (stage === 1) return { key, phase: 'answering', answer: { offset: 5, cut: true, text: 'Tail of the answer' }, usage: { used: 44, limit: 60 } };
            return { key, phase: 'ended', record: { document: 'work', layer: 'control', key } };
        },
    };
    const viewer = browser.S0CanvasViewer.mount(host, { provider, providerPollMs: 0 });
    t.after(() => viewer.destroy());

    await viewer.refreshProvider();
    assert.equal(viewer.state.doc, null);
    const pane = part('streams');
    assert.equal(pane.hidden, false);
    assert.match(pane.textContent, /Thinking.*First thought/);
    const view = pane.querySelector('.stream-output');
    view.scrollHeight = 500;
    view.clientHeight = 100;
    view.scrollTop = 120;
    view.onscroll({ currentTarget: view });

    stage = 1;
    await viewer.refreshProvider();
    assert.ok(pane.querySelector('.stream-output') === view);
    assert.equal(view.scrollTop, 120);
    assert.match(pane.textContent, /5 bytes omitted.*Tail of the answer/);
    assert.match(pane.textContent, /44 \/ 60 tokens/);

    stage = 2;
    await viewer.refreshProvider();
    assert.equal(pane.querySelector('[data-action="open-record"]'), null, 'waits for the saved item');
    stage = 3;
    await viewer.refreshProvider();
    assert.match(pane.textContent, /Saved sample call/);
    assert.ok(pane.querySelector('.stream-output') === view);
    assert.equal(view.scrollTop, 120);
    pane.querySelector('[data-action="open-record"]').click();
    assert.equal(viewer.state.item, `control#${key}`);
    assert.match(part('centre').textContent, /Saved sample call/);

    stage = 4;
    await viewer.refreshProvider();
    assert.equal(pane.hidden, true);
    assert.equal(pane.textContent, '');
});

test('offline replay steps a selected lane and reopens an exact touch from its bookmark', () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    let tick;
    browser.setTimeout = (action) => { tick = action; return 1; };
    browser.clearTimeout = () => { tick = undefined; };
    const route = {
        hash: '',
        read() { return this.hash; },
        replace(hash) { this.hash = hash; },
        subscribe() {},
    };
    const publication = 'a'.repeat(40);
    const entries = [1, 2].map((turn) => {
        const text = `int version = ${turn};\n`;
        return { path: `work/layers/turn-${turn}.json`, text: JSON.stringify({
            schema: 'layered-doc-1', turn, files: { 'sample.cpp': fileRef(turn, blobId(text)) },
            blocks: [], eventsFrom: 0, layers: {}, texts: { [blobId(text)]: text },
        }) };
    });
    const touch = (id, writer, revision, path = 'sample.cpp') => ({
        id: id.repeat(40), event: {
            kind: 'activity.touch@1', writer: { namespace: 'run', writer },
            payload: { part: writer, attempt: 1, verb: 'read', targets: [{ document: 'work', revision, path, from: 1, to: 1 }] },
        },
    });
    const touches = [touch('b', 'alice', 'r1'), touch('c', 'bob', 'r1'), touch('d', 'alice', 'r2'), touch('e', 'alice', 'r8')];
    const recording = [{ path: 'run/canvas-replay.json', text: JSON.stringify({
        schema: 'canvas-replay-1', publication, entries: [entries[1]], history: [[entries[0]]], touches,
    }) }];
    const viewer = browser.S0CanvasViewer.mount(host, { route });
    viewer.load(recording, 'the folder');
    const replay = part('activity');
    assert.match(part('centre').textContent, /version = 1/);
    assert.match(replay.textContent, /Replay.*alice.*bob/);
    replay.querySelector('[data-action="next-replay-turn"]').click();
    assert.equal(viewer.state.turn, 2);
    assert.match(part('centre').textContent, /version = 2/);
    const bookmark = route.hash;
    assert.equal(new URLSearchParams(bookmark.slice(1)).get('replay'), publication + '/' + 'd'.repeat(40));
    replay.querySelector('[data-action="next-replay-touch"]').click();
    assert.match(replay.textContent, /Recorded target unavailable/);
    assert.equal(viewer.state.turn, 2);

    const lanes = replay.querySelector('select');
    lanes.value = '1';
    lanes.onchange({ target: lanes });
    assert.equal(viewer.state.turn, 1);
    assert.match(replay.textContent, /1 \/ 1/);
    lanes.value = '0';
    lanes.onchange({ target: lanes });
    replay.querySelector('[data-action="play-replay"]').click();
    assert.match(replay.textContent, /Pause/);
    tick();
    assert.equal(viewer.state.turn, 2);
    replay.querySelector('[data-action="play-replay"]').click();
    assert.equal(tick, undefined);

    route.hash = '#replay=' + 'f'.repeat(40) + '/' + 'd'.repeat(40);
    viewer.load(recording, 'the folder');
    assert.match(replay.textContent, /Replay bookmark unavailable/);
    assert.equal(viewer.state.doc, null);
    route.hash = bookmark;
    const firstOpen = makeHost(browser);
    const reopened = browser.S0CanvasViewer.mount(firstOpen.host, { route, demo: entries });
    assert.equal(route.hash, bookmark, 'standalone startup keeps the replay bookmark until its folder is opened');
    assert.equal(reopened.state.doc, null);
    reopened.load(recording, 'the folder');
    assert.equal(reopened.state.turn, 2);
    reopened.destroy();
    viewer.load(recording, 'the folder');
    assert.equal(viewer.state.turn, 2);
    viewer.load(entries, 'the folder');
    assert.equal(replay.hidden, true);
    assert.equal(replay.textContent, '');
    viewer.destroy();
});

test('two snapshots of the same turn replay their exact recorded text', () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const viewer = browser.S0CanvasViewer.mount(host);
    const source = (revision) => {
        const text = `int same_turn = ${revision};\n`;
        const id = blobId(text);
        return [{ path: 'work/layers/turn-1.json', text: JSON.stringify({
            schema: 'layered-doc-1', turn: 1, files: { 'file.cpp': fileRef(1, id) }, blocks: [],
            layers: {}, texts: { [id]: text }, eventsFrom: 0,
        }) }];
    };
    const touches = [1, 2].map((revision) => ({
        id: String(revision).repeat(40), event: { kind: 'activity.touch@1', writer: { namespace: 'p', writer: 'a' },
            payload: { part: 'a', attempt: 1, verb: 'read', targets: [{ document: 'work', path: 'file.cpp', revision: 'r1', sourceDocument: 'source', sourceVersion: String(revision).repeat(40) }] } },
    }));
    viewer.load([{ path: 'canvas-replay.json', text: JSON.stringify({
        schema: 'canvas-replay-1', publication: 'a'.repeat(40), entries: source(2), history: [source(1)], touches,
        sourceVersions: ['2', '1'].map((version) => ({ id: 'source', version: version.repeat(40) })),
    }) }]);
    assert.match(part('centre').textContent, /same_turn = 1/);
    part('activity').querySelector('[data-action="next-replay-touch"]').click();
    assert.equal(viewer.state.turn, 1);
    assert.match(part('centre').textContent, /same_turn = 2/);
    viewer.destroy();
});

test('offline replay opens and bookmarks a saved transcript without a server', async () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const route = {
        hash: '', read() { return this.hash; }, replace(hash) { this.hash = hash; }, subscribe() {},
    };
    const publication = 'a'.repeat(40);
    const key = 'control/saved';
    const prefix = 'a'.repeat(65535);
    const text = prefix + '🌱';
    const id = blobId(text);
    const missing = 'b'.repeat(40);
    const recording = [{ path: 'canvas-replay.json', text: JSON.stringify({
        schema: 'canvas-replay-1', publication, entries: [], touches: [],
        transcripts: [
            { key, title: 'Saved call', version: 'capture', answerTextId: id },
            { key: 'control/unavailable', title: 'Missing call', version: 'missing', answerTextId: missing },
        ],
        bodies: { [id]: text },
    }) }];
    const viewer = browser.S0CanvasViewer.mount(host, { route, demo: makeEntries([1]) });
    await viewer.load(recording, 'the folder');
    const selection = part('activity').querySelector('select[aria-label="Saved transcript"]');
    assert.match(selection.textContent, /Saved call.*Missing call/);
    selection.value = key;
    await selection.onchange({ target: selection });
    const pane = part('streams');
    assert.equal(new URLSearchParams(route.hash.slice(1)).get('replay'), publication);
    assert.equal(new URLSearchParams(route.hash.slice(1)).get('transcript'), key);
    assert.equal(pane.querySelector('.stream-channel').querySelector('pre').textContent, prefix);
    await pane.querySelector('[data-action="more-transcript"]').onclick();
    assert.equal(pane.querySelector('.stream-channel').querySelector('pre').textContent, text);

    const other = makeHost(browser);
    const reopened = browser.S0CanvasViewer.mount(other.host, { route, demo: makeEntries([1]) });
    assert.equal(reopened.state.doc, null);
    await reopened.load(recording, 'the folder');
    assert.match(other.part('streams').textContent, /Saved call/);
    assert.equal(other.part('streams').querySelector('.stream-channel').querySelector('pre').textContent, prefix);
    selection.value = 'control/unavailable';
    await selection.onchange({ target: selection });
    assert.match(pane.textContent, /Saved text unavailable/);
    assert.equal(pane.querySelector('.stream-channel'), null);
    reopened.destroy();
    viewer.destroy();
});

test('the native transcript panel opens the complete record, pages it, and clears revoked text', async (t) => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const key = 'control/sample';
    const requests = [];
    let hidden = false, feedVisible = true, revision = 1;
    const route = {
        hash: '',
        read() { return this.hash; },
        replace(hash) { this.hash = hash; },
        subscribe() {},
    };
    const provider = {
        manifest: async () => ({ documents: [] }),
        changes: async () => ({
            next: null, entries: [], frontier: '{"format":"frontier-1","writers":[]}', at: { revision },
            feeds: feedVisible ? [{ kind: 'text@1', key, label: 'Live sample call' }] : [],
        }),
        live: async () => ({
            key, phase: 'ended', answer: { offset: 5, cut: true, text: 'answer tail' }, record: { document: 'work', layer: 'control', key },
        }),
        transcript: async ({ offsets }) => {
            requests.push(offsets);
            if (hidden) throw Object.assign(new Error('Saved transcript unavailable'), { code: 'not-found' });
            const info = { key, title: 'Captured call', version: 'capture-1' };
            if (!offsets) return info;
            if (offsets.answer === 7) return { ...info, answer: { offset: 7, text: 'answer' } };
            return { ...info, answer: { offset: 0, text: 'entire ' }, more: true };
        },
    };
    const viewer = browser.S0CanvasViewer.mount(host, { provider, providerPollMs: 0, route });
    t.after(() => viewer.destroy());
    await viewer.refreshProvider();
    const pane = part('streams');
    await pane.querySelector('[data-action="open-record"]').onclick();
    assert.equal(new URLSearchParams(route.hash.slice(1)).get('transcript'), key);
    assert.match(pane.querySelector('.saved-transcript').textContent, /Captured call.*entire/);
    await pane.querySelector('[data-action="more-transcript"]').onclick();
    assert.match(pane.querySelector('.saved-transcript').textContent, /entire answer/);
    assert.equal(pane.querySelector('[data-action="more-transcript"]'), null);
    feedVisible = false;
    ++revision;
    await viewer.refreshProvider();
    assert.match(pane.querySelector('.saved-transcript').textContent, /entire answer/);
    assert.equal(requests.at(-1), undefined, 'revalidates a saved key without downloading body bytes');

    const reopened = makeHost(browser);
    const second = browser.S0CanvasViewer.mount(reopened.host, { provider, providerPollMs: 0, route });
    t.after(() => second.destroy());
    await second.refreshProvider();
    assert.match(reopened.part('streams').querySelector('.saved-transcript').textContent, /Captured call.*entire/);

    hidden = true;
    ++revision;
    await viewer.refreshProvider();
    assert.doesNotMatch(pane.textContent, /entire answer/);
    assert.match(pane.textContent, /Saved transcript unavailable/);
});

test('live follow reads the recorded publication even when the tip reuses a revision label', async (t) => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const head = 'a'.repeat(40), old = 'b'.repeat(40), newest = 'c'.repeat(40);
    let tip = head, clock = 1, allowed = true;
    const route = {
        hash: '', read() { return this.hash; }, replace(hash) { this.hash = hash; }, subscribe() {},
    };
    const requests = [];
    let startHistory, finishHistory;
    const historyStarted = new Promise((resolve) => { startHistory = resolve; });
    const historyReplied = new Promise((resolve) => { finishHistory = resolve; });
    let firstOld = true;
    const payload = { actor: { id: 'worker' }, part: 'lane', attempt: 1, verb: 'read',
        targets: [{ document: 'work', path: 'file.cpp', revision: 'r1', sourceDocument: 'source', sourceVersion: old }] };
    const event = { writer: { namespace: 'work', writer: 'worker' }, payload };
    const snapshot = (sequence) => {
        const text = `int value = ${sequence === old ? 1 : sequence === head ? 2 : 3};\n`;
        const id = blobId(text);
        return [{ path: 'work/layers/turn-1.json', text: JSON.stringify({
            schema: 'layered-doc-1', turn: 1, files: { 'file.cpp': fileRef(1, id) }, blocks: [],
            layers: {}, texts: { [id]: text }, eventsFrom: 0,
        }) }];
    };
    const provider = {
        manifest: async () => ({ pin: 'archive-publication', documents: [{ id: 'source', sequence: tip }] }),
        changes: async () => ({
            entries: [], next: null, frontier: '{"format":"frontier-1","writers":[]}', at: { clock },
            documents: allowed ? [{ id: 'source', sequence: tip }] : [],
        }),
        state: async () => ({ entries: allowed ? [event] : [], touchIds: allowed ? ['touch'] : [] }),
        document: async ({ id, sequence }) => {
            requests.push([id, sequence]);
            if (sequence === old && firstOld) {
                firstOld = false;
                startHistory();
                await historyReplied;
            }
            return snapshot(sequence);
        },
    };
    const viewer = browser.S0CanvasViewer.mount(host, { provider, activity: true, providerPollMs: 0, route });
    t.after(() => viewer.destroy());
    await viewer.refreshProvider();
    assert.match(part('centre').textContent, /value = 2/);
    part('activity').querySelector('[data-lane="lane"]').click();
    await historyStarted;
    part('centre').dispatchEvent(new Event('wheel'));
    finishHistory();
    await viewer.refreshProvider();
    assert.match(part('centre').textContent, /value = 2/, 'a response cannot move a held viewer');
    part('activity').querySelector('[data-action="resume-follow"]').click();
    await viewer.refreshProvider();
    assert.match(part('centre').textContent, /value = 1/);
    assert.deepEqual(requests, [['source', head], ['source', old], ['source', old]]);

    part('centre').dispatchEvent(new Event('wheel'));
    tip = newest;
    ++clock;
    await viewer.refreshProvider();
    assert.match(part('activity').textContent, /Held/);
    assert.match(part('centre').textContent, /value = 1/);
    assert.equal(new URLSearchParams(route.hash.slice(1)).get('sourceVersion'), old);
    const other = makeHost(browser);
    const reopened = browser.S0CanvasViewer.mount(other.host, { provider, activity: true, providerPollMs: 0, route });
    await reopened.refreshProvider();
    assert.match(other.part('activity').textContent, /Held/);
    assert.match(other.part('centre').textContent, /value = 1/);

    other.part('activity').querySelector('[data-action="pin-focus"]').click();
    const archivedHost = makeHost(browser);
    const archived = browser.S0CanvasViewer.mount(archivedHost.host, { provider, activity: true, providerPollMs: 0, route });
    await archived.refreshProvider();
    assert.match(archivedHost.part('activity').textContent, /Pinned/);
    assert.match(archivedHost.part('centre').textContent, /value = 1/);
    archived.destroy();
    reopened.destroy();

    allowed = false;
    ++clock;
    await viewer.refreshProvider();
    assert.doesNotMatch(part('centre').textContent, /value = [123]/);
});

test('Canvas front door follows, holds, pins and replays one native two-lane run', async (t) => {
    const { tmpdir } = require('node:os');
    const { builtTool, startCanvasServer } = require('./support.js');
    const { createHttpProvider } = require('../src/provider.js');
    const { createFrontDoorFixture, scenario } = require('./front-door-fixture.js');
    const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');
    if (!exe) return t.skip('build the native CLI');
    const directory = fs.mkdtempSync(path.join(tmpdir(), 'canvas-front-door-'));
    t.after(() => fs.rmSync(directory, { recursive: true, force: true }));
    const fixture = createFrontDoorFixture(exe, directory);
    const base = await startCanvasServer(t, exe, fixture.serverArgs);
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const route = {
        hash: '', read() { return this.hash; }, replace(hash) { this.hash = hash; }, subscribe() {},
    };
    const native = createHttpProvider(base + '/rpc', { schema: 'canvas-event-provider-1', members: { source: 'live' } });
    let sourceReads = 0;
    const extension = {
        ...native, async document(options) {
            ++sourceReads;
            return native.document(options);
        },
        async manifest(options) {
            return { ...await native.manifest(options), extensions: [fixtureExtension] };
        },
    };
    const viewer = browser.S0CanvasViewer.mount(host, { provider: extension, activity: true, providerPollMs: 0, route });
    t.after(() => viewer.destroy());
    const code = () => part('centre').textContent;
    const action = (name) => part('activity').querySelector(`[data-action="${name}"]`);
    const follow = (lane) => part('activity').querySelector(`[data-lane="${lane}"]`).click();

    await viewer.refreshProvider();
    assert.equal(viewer.state.doc, null);
    assert.match(part('streams').textContent, /Route plan.*Waiting/);
    fixture.advance(1);
    const finding = 'deficiencies/route';
    fixture.append('review', 1, 'item.put@1', finding, {
        layer: 'deficiencies', title: 'Route finding',
        sourceAnchors: [{ document: 'other', source: { path: scenario.codePath, revision: 'r1', quote: 'return 1;' } }],
    });
    await viewer.refreshProvider();
    const selectLayer = (label) => part('nav').querySelector('.layers').childNodes.find((button) => button.textContent.includes(label)).click();
    const sourceFiles = viewer.state.doc.turns.at(-1).files;
    const readsAfterSource = sourceReads;
    selectLayer('deficiencies');
    assert.match(code(), /Route finding/);
    part('centre').querySelector('.actions').firstChild.click();
    assert.match(code(), /Probable placement/);
    assert.match(code(), /return 1;/);
    part('centre').querySelector('.callout-head').childNodes.find((button) => button.textContent === 'Open in code').click();
    assert.equal(viewer.state.file, scenario.codePath);
    assert.match(part('centre').querySelector('.line.marked').textContent, /return 1;/);
    selectLayer('deficiencies');
    fixture.append('review', 2, 'item.state@1', finding, { to: 'held' });
    await viewer.refreshProvider();
    assert.equal(viewer.state.doc.turns.at(-1).files, sourceFiles);
    assert.equal(sourceReads, readsAfterSource);
    assert.match(code(), /Route finding.*held/);

    action('pin-focus').click();
    fixture.append('review', 3, 'item.tag@1', finding, { tag: 'private/view' });
    await viewer.refreshProvider();
    assert.equal(viewer.state.doc.turns.at(-1).files, sourceFiles);
    assert.doesNotMatch(part('nav').textContent, /deficiencies/);
    assert.doesNotMatch(code(), /Route finding/);
    action('unpin-focus').click();
    fixture.append('review', 4, 'item.untag@1', finding, { tag: 'private/view' });
    await viewer.refreshProvider();
    await viewer.refreshProvider();
    assert.match(part('nav').textContent, /deficiencies/);
    assert.equal(sourceReads, readsAfterSource);
    assert.match(part('nav').textContent, /Findings/);
    assert.match(part('inspector').textContent, /Review queue/);
    part('nav').querySelector('button.extension-page-link').click();
    assert.match(code(), /Findings.*Review findings/);
    part('nav').querySelector('button.layerbtn').click();
    follow('developer');
    await viewer.refreshProvider();
    assert.equal(viewer.state.file, scenario.codePath);
    assert.match(code(), /return 1;/);
    assert.match(part('nav').textContent, /deficiencies/, 'following the current source retains its matching layer cut');

    fixture.advance(2);
    await viewer.refreshProvider();
    assert.match(code(), /return 1;/, 'the late tester event cannot move the developer view');
    assert.match(part('provider').textContent, /tests\/route.cpp/, 'late events still enter the completed event cut');
    part('centre').dispatchEvent(new Event('wheel'));
    fixture.advance(3);
    await viewer.refreshProvider();
    assert.match(code(), /return 1;/);
    assert.match(part('activity').textContent, /Held.*1 focus update/);
    action('resume-follow').click();
    await viewer.refreshProvider();
    assert.equal(viewer.state.turn, 1);
    assert.match(code(), /return 3;/);

    action('pin-focus').click();
    const pinnedFiles = viewer.state.doc.turns.at(-1).files;
    fixture.advance(4);
    fixture.finish();
    await viewer.refreshProvider();
    assert.equal(viewer.state.doc.turns.at(-1).files, pinnedFiles);
    assert.doesNotMatch(part('nav').textContent, /deficiencies/);
    action('pinned-changes').click();
    assert.match(part('activity').textContent, /visible change/);
    action('unpin-focus').click();
    await viewer.refreshProvider();
    assert.match(code(), /return 4;/);
    assert.doesNotMatch(part('provider').textContent, /review\/hidden/);
    await part('streams').querySelector('[data-action="open-record"]').onclick();
    assert.match(part('streams').querySelector('.saved-transcript').textContent, /original order/);

    const savedProvider = createHttpProvider(base + '/rpc', { schema: 'canvas-event-provider-1', members: { source: 'archive' } });
    const archived = makeHost(browser);
    const savedRoute = { ...route, hash: '' };
    const saved = browser.S0CanvasViewer.mount(archived.host, { provider: savedProvider, activity: true, providerPollMs: 0, route: savedRoute });
    t.after(() => saved.destroy());
    await saved.refreshProvider();
    assert.match(archived.part('nav').textContent, /deficiencies/);
    archived.part('activity').querySelector('[data-lane="developer"]').click();
    await saved.refreshProvider();
    assert.doesNotMatch(archived.part('nav').textContent, /deficiencies/, 'historical source does not pick up the archive tip layer cut');
    archived.part('activity').querySelector('[data-action="pin-focus"]').click();
    assert.match(archived.part('centre').textContent, /return 3;/);
    savedRoute.hash = archived.part('nav').querySelector('a.context-link').getAttribute('href');
    assert.ok(new URLSearchParams(savedRoute.hash.slice(1)).get('sourceVersion'));
    const reopened = makeHost(browser);
    const pin = browser.S0CanvasViewer.mount(reopened.host, { provider: savedProvider, activity: true, providerPollMs: 0, route: savedRoute });
    t.after(() => pin.destroy());
    await pin.refreshProvider();
    assert.match(reopened.part('activity').textContent, /Pinned/);
    assert.match(reopened.part('centre').textContent, /return 3;/);

    const offline = makeHost(browser);
    browser.fetch = () => assert.fail('offline replay must not fetch');
    const replay = browser.S0CanvasViewer.mount(offline.host);
    t.after(() => replay.destroy());
    const recording = fixture.replay();
    assert.doesNotMatch(recording[0].text, /Private fixture note|review\/hidden/);
    assert.equal(JSON.parse(recording[0].text).layerCut.layers.deficiencies[0].title, 'Route finding');
    await replay.load(recording, 'the folder');
    assert.equal(offline.part('nav').querySelector('.extension-pages'), null);
    assert.equal(offline.part('inspector').querySelector('.extension-panel'), null);
    const lanes = offline.part('activity').querySelector('select[aria-label="Replay lane"]');
    lanes.value = String(lanes.childNodes.findIndex((node) => node.textContent.startsWith('developer')));
    lanes.onchange({ target: lanes });
    assert.match(offline.part('centre').textContent, /return 1;/);
    offline.part('activity').querySelector('[data-action="next-replay-touch"]').click();
    assert.match(offline.part('centre').textContent, /return 3;/);
    const transcripts = offline.part('activity').querySelector('select[aria-label="Saved transcript"]');
    transcripts.value = scenario.capture.key;
    await transcripts.onchange({ target: transcripts });
    assert.match(offline.part('streams').textContent, /original order/);
});

test('the viewer follows one lane, holds on navigation and resumes at the recorded revision', async (t) => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const receipt = '{"format":"frontier-1","writers":[]}';
    const entries = readEntries(path.join(__dirname, '..', 'fixtures', 'demo'));
    let cut = 1;
    let replaceDocuments = false;
    let addedEvents = [];
    const touch = (lane, file, revision, block, number) => ({
        kind: 'activity.touch@1', subject: block, writer: { namespace: 'fixture', writer: lane }, lamport: number,
        payload: { actor: { id: lane, role: 'worker' }, part: lane, verb: 'read',
            targets: [{ document: 'attempt-1', path: file, revision, blockId: block }] },
    });
    let a = touch('a', 'src/parser.cpp', 'r1', 'b4', 2);
    let b = touch('b', 'src/main.cpp', 'r1', 'b7', 1);
    const reads = [];
    const provider = {
        manifest: async () => ({ documents: [{ id: 'demo', sequence: 1 }] }),
        document: async () => entries,
        changes: async () => ({
            next: null, entries: addedEvents, frontier: receipt, at: { cut },
            documents: replaceDocuments ? [{ id: 'demo', sequence: 2 }] : undefined,
        }),
        async state({ name, selector }) {
            assert.equal(name, 'activity');
            reads.push(selector);
            const rows = [b, a].filter((row) => !selector?.part || selector.part === row.payload.part);
            return { entries: rows, touchIds: rows.map((row) => `${row.writer.writer}/${row.lamport}`) };
        },
    };
    const viewer = browser.S0CanvasViewer.mount(host, { provider, providerPollMs: 0, activity: true });
    t.after(() => viewer.destroy());
    await viewer.refreshProvider();
    const panel = part('activity');
    assert.match(panel.textContent, /Active now/);
    panel.querySelector('[data-lane="a"]').click();
    await viewer.refreshProvider();
    assert.equal(viewer.state.file, 'src/parser.cpp');
    assert.equal(viewer.state.block, 'b4');

    b = touch('b', 'tests/test_parser.cpp', 'r1', 'b8', 3);
    ++cut;
    await viewer.refreshProvider();
    assert.equal(viewer.state.block, 'b4');
    part('turns').querySelector('.turn').click();

    a = touch('a', 'src/parser.cpp', 'r5', 'b3', 4);
    ++cut;
    await viewer.refreshProvider();
    assert.match(panel.textContent, /Held.*1 focus update/);
    assert.equal(viewer.state.block, 'b4');
    panel.querySelector('[data-action="resume-follow"]').click();
    await viewer.refreshProvider();
    assert.equal(viewer.state.file, 'src/parser.cpp');
    assert.equal(viewer.state.turn, 3);
    assert.equal(viewer.state.block, 'b3');

    a = touch('a', 'src/parser.cpp', 'missing-revision', 'b4', 5);
    ++cut;
    await viewer.refreshProvider();
    assert.match(panel.textContent, /Recorded target unavailable/);
    assert.equal(viewer.state.block, 'b3');
    assert.ok(reads.some((selector) => selector?.part === 'a'));


    const heldDocument = viewer.state.doc;
    panel.querySelector('[data-action="pin-focus"]').click();
    replaceDocuments = true;
    addedEvents = [b];
    ++cut;
    await viewer.refreshProvider();
    assert.ok(viewer.state.doc === heldDocument, 'pin keeps the same snapshot');
    assert.equal(viewer.state.block, 'b3');
    panel.querySelector('[data-action="pinned-changes"]').click();
    assert.match(panel.textContent, /1 visible change/);
    panel.querySelector('[data-action="unpin-focus"]').click();
    assert.ok(viewer.state.doc !== heldDocument, 'unpin presents the newer snapshot');
    assert.equal(viewer.state.turn, 4);
    await viewer.refreshProvider();
    assert.match(panel.textContent, /1 visible change received while pinned/);
});

test('an inbound held-follow link keeps its specified turn and block', async (t) => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    browser.location = new URL('https://canvas.example/index.html');
    browser.history = { replaceState(_state, _title, url) { browser.location = new URL(url, browser.location); } };
    const receipt = '{"format":"frontier-1","writers":[]}';
    const viewer = browser.S0CanvasViewer.mount(host, {
        route: browser.S0CanvasViewer.browserRoute(browser), activity: true, providerPollMs: 0,
        provider: {
            manifest: async () => ({ documents: [{ id: 'demo', sequence: 1 }] }),
            document: async () => readEntries(path.join(__dirname, '..', 'fixtures', 'demo')),
            changes: async () => ({ frontier: receipt, entries: [], next: null }),
            state: async () => ({ entries: [], touchIds: [] }),
        },
    });
    t.after(() => viewer.destroy());
    await viewer.refreshProvider();

    const route = new URLSearchParams({ turn: '2', centre: 'code', file: 'src/parser.cpp', block: 'b4', follow: '{"part":"a"}', held: '1' });
    browser.location.hash = route.toString();
    browser.dispatchEvent(new Event('hashchange'));
    await viewer.refreshProvider();
    assert.equal(viewer.state.turn, 2);
    assert.equal(viewer.state.block, 'b4');
    assert.match(part('activity').textContent, /Held · a/);
});

test('an archive pin link reopens the same document and an unavailable pin fails closed', async (t) => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    browser.location = new URL('https://canvas.example/index.html?archive=1');
    browser.history = { replaceState(_state, _title, url) { browser.location = new URL(url, browser.location); } };
    const receipt = '{"format":"frontier-1","writers":[]}';
    const pin = '{"publication":"archive-1","frontier":' + receipt + '}';
    const requested = [];
    let withdrawn = false;
    const refusedNow = () => Object.assign(new Error('The pinned cut can no longer be shown'), { code: 'not-available', field: 'pin' });
    const protocol = {
        manifest: async (options) => {
            requested.push(options.pin);
            if (options.pin && withdrawn) throw refusedNow();
            if (options.pin && options.pin !== pin) throw Object.assign(new Error('The pinned archive is unavailable'), { code: 'gone' });
            return { pin, documents: [{ id: 'demo', sequence: 'archived-v1' }] };
        },
        document: async () => readEntries(path.join(__dirname, '..', 'fixtures', 'demo')),
        changes: async (options) => {
            if (options.pin && withdrawn) throw refusedNow();
            return { frontier: receipt, entries: [], next: null };
        },
        state: async () => ({ entries: [], touchIds: [] }),
    };
    const mount = (element) => browser.S0CanvasViewer.mount(element, {
        route: browser.S0CanvasViewer.browserRoute(browser), activity: true, providerPollMs: 0, provider: protocol,
    });
    const first = mount(host);
    await first.refreshProvider();
    part('turns').querySelector('.turn').click();
    assert.equal(part('activity').hidden, false, 'pins are available even when the archive has no activity');
    part('activity').querySelector('[data-action="pin-focus"]').click();
    const share = part('nav').querySelector('a.context-link').getAttribute('href');
    const receiptParams = new URLSearchParams(share.slice(1));
    assert.equal(receiptParams.get('pin'), pin);
    assert.equal(receiptParams.get('document'), first.state.doc.name);
    first.destroy();
    browser.location.hash = share;

    const other = makeHost(browser);
    const reopened = mount(other.host);
    t.after(() => reopened.destroy());
    await reopened.refreshProvider();
    assert.equal(reopened.state.turn, 1);
    assert.match(other.part('activity').textContent, /Pinned/);
    assert.deepEqual(requested, [undefined, pin]);
    withdrawn = true;
    await reopened.refreshProvider();
    assert.equal(reopened.state.doc, null, 'a cut the server now refuses leaves the page');
    assert.match(other.part('provider').textContent, /Pinned cut unavailable/);
    withdrawn = false;
    await reopened.refreshProvider();
    assert.equal(reopened.state.turn, 1, 'and returns when it can be shown again');
    requested.length = 2;
    other.part('activity').querySelector('[data-action="unpin-focus"]').click();
    await reopened.refreshProvider();
    assert.deepEqual(requested, [undefined, pin, undefined], 'unpinning a reopened cut joins the source again');
    assert.equal(reopened.state.turn, reopened.state.doc.turnNumbers.at(-1), 'at its latest turn');
    assert.doesNotMatch(other.part('activity').textContent, /Pinned/);
    browser.location.hash = share;
    browser.dispatchEvent(new Event('hashchange'));
    await reopened.refreshProvider();

    const invalid = new URLSearchParams(share.slice(1));
    invalid.set('pin', 'missing');
    browser.location.hash = invalid.toString();
    browser.dispatchEvent(new Event('hashchange'));
    await reopened.refreshProvider();
    assert.equal(reopened.state.doc, null);
    assert.match(other.part('provider').textContent, /Pinned cut unavailable/);
    assert.equal(requested.at(-1), 'missing');
});

const planRoute = () => ({ read: () => '#turn=1&page=review-plan%2Fplan', replace() {}, subscribe() {} });

test('S15: a host without the graph layout draws a graph view as a list and says so', () => {
    const browser = loadViewer();
    delete browser.S0CanvasGraph;
    vm.runInContext(fs.readFileSync(require.resolve('../src/view.js'), 'utf8'), browser);
    const { host, part } = makeHost(browser);
    const viewer = browser.S0CanvasViewer.mount(host, { demo: graphEntries(), extensions: [graphFixture.extension], route: planRoute() });
    assert.match(part('centre').textContent, /Renderer "graph@1" unavailable\. Showing a list\./);
    assert.equal(part('centre').querySelector('[data-graph-node="code"]'), null);
    viewer.destroy();
});

test('S18: a present badge shows a non-empty value and is hidden for an empty one', () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const extension = structuredClone(graphFixture.extension);
    for (const view of extension.views)
        if (view.renderer === 'graph@1') view.badges = [{ field: 'data.owner', tone: 'neutral', when: 'present', label: 'Owner' }];
    const entries = graphEntries().map((entry) => {
        const turn = JSON.parse(entry.text);
        for (const items of Object.values(turn.layers))
            for (const item of items) {
                if (item.id === 'code') item.data = { ...item.data, owner: 'kim' };
                if (item.id === 'test') item.data = { ...item.data, owner: '' };
            }
        return { ...entry, text: JSON.stringify(turn) };
    });
    const viewer = browser.S0CanvasViewer.mount(host, { demo: entries, extensions: [extension], route: planRoute() });
    const node = (id) => part('centre').querySelector('[data-graph-node="' + id + '"]');
    assert.match(node('code').textContent, /Owner kim/);
    assert.doesNotMatch(node('test').textContent, /Owner/);
    viewer.destroy();
});

test('S26: a route naming a page no extension contributes says the page is unavailable', () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const viewer = browser.S0CanvasViewer.mount(host, { demo: graphEntries(), extensions: [graphFixture.extension],
        route: { read: () => '#turn=1&page=review-plan%2Fmissing', replace() {}, subscribe() {} } });
    assert.equal(part('centre').querySelector('h1').textContent, 'Extension page unavailable');
    viewer.destroy();
});

test('S32: a session pin keeps the displayed contributions until it is released', async () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const frontier = JSON.stringify({ format: 'frontier-1', writers: [] });
    let extensions = [graphFixture.extension];
    const viewer = browser.S0CanvasViewer.mount(host, {
        route: planRoute(), activity: true, providerPollMs: 0,
        provider: {
            manifest: async () => ({ documents: [{ id: 'plan', sequence: 1 }], frontier, extensions }),
            changes: async () => ({ entries: [], next: null, frontier, extensions }),
            document: async () => graphEntries(),
            state: async () => ({ entries: [], touchIds: [] }),
        },
    });
    await viewer.refreshProvider();
    part('activity').querySelector('[data-action="pin-focus"]').click();
    extensions = [];
    await viewer.refreshProvider();
    assert.ok(part('centre').querySelector('[data-graph-node="code"]'), 'the pinned view still shows the page');
    part('activity').querySelector('[data-action="unpin-focus"]').click();
    await viewer.refreshProvider();
    assert.equal(part('centre').querySelector('h1').textContent, 'Extension page unavailable');
    viewer.destroy();
});

// A pinned repository as the shell reads one (docs/QUERY.md section 10), counting what it was asked for.
function repositorySource(asked) {
    const texts = { a: 'int add() {\n  return 1;\n}\n', n: 'notes\n' };
    const folders = {
        '': [{ name: 'src', kind: 'folder' }, { name: 'copy.cpp', kind: 'file', textId: 'a' }, { name: 'logo.bin', kind: 'file', textId: 'z' }],
        src: [{ name: 'add.cpp', kind: 'file', textId: 'a' }, { name: 'notes.txt', kind: 'file', textId: 'n' }],
    };
    const textIds = Object.fromEntries(Object.entries(folders).flatMap(([folder, entries]) =>
        entries.map((entry) => [folder ? folder + '/' + entry.name : entry.name, entry.textId])));
    return {
        open: async () => ({ revisionId: 'f'.repeat(40) }),
        tree: async ({ path, cursor }) => {
            asked.push('tree ' + path);
            const entries = folders[path];
            return cursor === undefined ? { entries: entries.slice(0, 1), next: 'page-2' } : { entries: entries.slice(1), next: null };
        },
        file: async ({ path }) => {
            asked.push('file ' + path);
            const textId = textIds[path];
            return textId === 'z' ? { textId, bytes: 3, binary: true } : { textId, bytes: texts[textId].length, text: texts[textId], next: null };
        },
        blocks: async ({ path }) => {
            asked.push('blocks ' + path);
            return { textId: textIds[path], next: null, entries: path.endsWith('.cpp')
                ? [{ id: 'id-' + path, name: 'add', signature: 'int add()', first: 1, last: 3, reference: '`' + path + '#add` (lines 1-3)' }] : [] };
        },
    };
}

test('a repository paints its tree without reading a file, reads one when opened and each text once', async () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const asked = [];
    const viewer = browser.S0CanvasViewer.mount(host, { repository: repositorySource(asked) });
    const row = (title) => part('centre').querySelector(`button[title="${title}"]`);
    const open = async (title) => { row(title).click(); await viewer.settled(); };

    await viewer.settled();
    assert.deepEqual(asked, ['tree ', 'tree ']);
    assert.ok(row('src') && row('copy.cpp') && row('logo.bin'));
    assert.match(part('turns').textContent, /ffffffffffff/);
    assert.match(part('centre').textContent, /Open a file/);

    asked.length = 0;
    await open('src');
    assert.deepEqual(asked, ['tree src', 'tree src']);
    await open('src/add.cpp');
    assert.deepEqual(asked.slice(2), ['file src/add.cpp', 'blocks src/add.cpp']);
    assert.match(part('centre').textContent, /return 1;/);
    assert.match(part('nav').textContent, /id-src\/add\.cpp/);

    asked.length = 0;
    await open('copy.cpp');
    assert.deepEqual(asked, ['blocks copy.cpp']);   // the same text as src/add.cpp
    assert.doesNotMatch(part('nav').textContent, /id-src\/add\.cpp/);
    await open('src/add.cpp');
    assert.deepEqual(asked, ['blocks copy.cpp']);

    asked.length = 0;
    await open('logo.bin');
    assert.deepEqual(asked, ['file logo.bin']);
    assert.match(part('centre').textContent, /Binary file/);
    viewer.destroy();
});

test('a shared link opens a file in a folder that was never expanded', async () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const asked = [];
    const route = { hash: '#turn=0&file=src%2Fnotes.txt', read() { return this.hash; }, replace(hash) { this.hash = hash; }, subscribe() {} };
    const viewer = browser.S0CanvasViewer.mount(host, { repository: repositorySource(asked), route });
    await viewer.settled();
    assert.deepEqual(asked, ['tree ', 'tree ', 'tree src', 'tree src', 'file src/notes.txt', 'blocks src/notes.txt']);
    assert.match(part('centre').textContent, /notes/);
    viewer.destroy();
});

test('the browse provider holds one session and view at a pinned commit, and opens them again when the server closed them', async () => {
    const { createBrowseProvider } = require('../src/provider.js');
    const calls = [];
    let sessions = 0, gone;
    const provider = createBrowseProvider({
        repo: 'self', rev: 'HEAD',
        fetch: async (url, { method, body }) => {
            const { op, session, view, pin } = JSON.parse(body);
            calls.push([method, url, op, session, view, pin].filter(Boolean).join(' '));
            const reply = (data) => ({ ok: true, status: 200, text: async () => JSON.stringify(data) });
            if (op === 'open') return reply({ ok: true, session: 's' + ++sessions });
            if (op === 'view.open') return reply({ ok: true, view: 'v' + sessions, info: { revisionId: 'abc' } });
            if (op === 'tree' && view === gone) return reply({ ok: false, error: { code: 'not-found', field: 'view', message: 'no such view' } });
            if (op === 'file') return reply({ ok: false, error: { code: 'not-found', field: 'path', message: 'no file' } });
            return reply({ ok: true, entries: [], next: null, result: { rows: [] } });
        },
    });
    assert.equal((await provider.open()).revisionId, 'abc');
    await provider.tree({ path: '' });
    gone = 'v1';
    await provider.tree({ path: 'src' });
    await assert.rejects(provider.file({ path: 'none' }), { code: 'not-found', field: 'path' });
    assert.deepEqual(await provider.fold({ path: 'a.cpp', text: '', level: 'full' }), { rows: [] });
    provider.close();
    await new Promise((resolve) => setImmediate(resolve));
    assert.deepEqual(calls, [
        'POST /rpc open', 'POST /rpc view.open s1 HEAD', 'POST /rpc tree s1 v1',
        'POST /rpc tree s1 v1', 'POST /rpc close s1', 'POST /rpc open', 'POST /rpc view.open s2 abc', 'POST /rpc tree s2 v2',
        'POST /rpc file s2 v2', 'POST /rpc fold', 'POST /rpc close s2',
    ]);
});

test('a repository file folds through its source: a fold row opens it, a scope takes a level, and folding back undoes', async () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const asked = [], folded = [];
    const scope = { kind: 'function', name: 'add', target: 'add', first: 1, nameLine: 1, last: 3, level: 'declarations' };
    const source = { ...repositorySource(asked), fold: async ({ path, level, structure, requests }) => {
        folded.push([path, level, structure, JSON.stringify(Array.from(requests))]);
        const closed = !requests.length || requests.at(-1).fold !== 'full';
        return { path, structure: { lines: 3, scopes: [scope] }, rows: closed
            ? [{ kind: 'source', line: 1, text: 'int add() {' }, { kind: 'fold', first: 2, last: 2, target: 'add', text: 'add' }]
            : [{ kind: 'source', line: 2, text: '  return 1;' }] };
    } };
    const viewer = browser.S0CanvasViewer.mount(host, { repository: source });
    await viewer.settled();
    part('centre').querySelector('button[title="copy.cpp"]').click();
    await viewer.settled();
    assert.deepEqual(folded, []);
    const choose = async (selector, value) => {
        part('centre').querySelector(selector).onchange({ currentTarget: { value } });
        await viewer.settled();
    };
    const press = async (selector) => { part('centre').querySelector(selector).click(); await viewer.settled(); };

    await choose('select[aria-label="Folding level"]', 'declarations');
    assert.deepEqual(folded, [['copy.cpp', 'declarations', true, '[]']]);
    assert.doesNotMatch(part('centre').textContent, /return 1;/);
    await press('button.foldrow');
    assert.equal(folded[1][3], '[{"target":"add","fold":"full"}]');
    assert.match(part('centre').textContent, /return 1;/);
    await press('button[title="Undo the last folding change"]');
    assert.doesNotMatch(part('centre').textContent, /return 1;/);

    await choose('select[aria-label="Apply a level to"]', 'subtree');
    await choose('select[aria-label="Summary level for add"]', 'names');
    assert.equal(folded.at(-1)[3], '[{"target":"copy.cpp#add/**","fold":"names"}]');

    await choose('select[aria-label="Folding level"]', '');
    assert.match(part('centre').textContent, /int add\(\)/);
    assert.equal(part('centre').querySelector('button.foldrow'), null);
    viewer.destroy();
});

test('the raw canvas view is the text of the open file, and of the root view for a folder or the project', async () => {
    const browser = loadViewer();
    const copied = [];
    browser.navigator = { clipboard: { writeText: (text) => copied.push(text) } };
    const { host, part } = makeHost(browser);
    const page = { body: new Element('body', host.ownerDocument), createElement: host.ownerDocument.createElement };
    browser.document = page;
    const asked = [], folded = [];
    let failing = false;
    const source = { ...repositorySource(asked), fold: async ({ path, level, root, documents, requests, budget }) => {
        if (failing) throw new Error('the fold failed');
        if (root !== undefined) { folded.push(JSON.parse(JSON.stringify({ root, level, documents, requests, budget }))); return rootAnswer({ root, requests }); }
        folded.push([path, level]);
        return { path, structure: { lines: 3, scopes: [] }, rows: [], rendered: '[' + level + '] ' + path };
    } };
    const viewer = browser.S0CanvasViewer.mount(host, { repository: source });
    await viewer.settled();
    part('centre').querySelector('button[title="copy.cpp"]').click();
    await viewer.settled();
    const raw = () => [...part('centre').querySelectorAll('.rawfile')].map((section) => section.textContent);
    const bar = (label) => [...part('centre').querySelectorAll('.viewbar button')].find((b) => b.textContent === label || b.getAttribute('title') === label);
    const row = (path, kind) => [...part('centre').querySelectorAll('.line.foldline')].find((r) => r.dataset.path === path && (!kind || r.className.includes(kind)));
    const rows = () => [...part('centre').querySelectorAll('.line.foldline')].map((r) => r.dataset.path);
    const roots = () => folded.filter((call) => !Array.isArray(call));
    const last = () => roots().at(-1);
    const click = async (button) => { button.click(); await viewer.settled(); };
    const choose = async (label, value) => {
        part('centre').querySelector(`select[aria-label="${label}"]`).onchange({ currentTarget: { value } });
        await viewer.settled();
    };
    assert.equal(part('centre').querySelector('.rawcanvas'), null, 'the canvas is the default presentation');
    assert.ok(part('centre').querySelector('.line'));

    // A file: the folded view's rendered text at the chosen level, in place of the rows.
    await click(bar('Raw'));
    assert.deepEqual(raw(), ['[full] copy.cpp']);
    assert.equal(part('centre').querySelector('.line'), null);
    await choose('Folding level', 'declarations');
    assert.deepEqual(raw(), ['[declarations] copy.cpp']);
    assert.deepEqual(roots(), [], 'a file is not a root request');

    // The project: the same request as the canvas shows, so its text is what the Raw view prints.
    await click(bar('Whole project'));
    assert.equal(last().root, '', 'the project is the root');
    assert.equal(last().documents, undefined, 'the page sends settings; the server reads the repository');
    assert.ok(!asked.some((call) => /src/.test(call)), 'the page neither lists nor reads for a root');
    assert.equal(raw()[0], './  4 files\nsrc/  2 files\nsrc/add.cpp\nsrc/notes.txt\ncopy.cpp\nlogo.bin');
    await click(bar('Canvas'));
    assert.deepEqual(rows(), ['./', 'src/', 'src/add.cpp', 'src/notes.txt', 'copy.cpp', 'logo.bin']);

    // A level on one file reads that file and nothing else, and the canvas shows its own numbered lines under its row.
    await choose('Level for src/add.cpp', 'declarations');
    assert.deepEqual(last().requests, [{ target: 'src/add.cpp', fold: 'declarations' }]);
    assert.ok(!asked.some((call) => /src/.test(call)), 'opening a file in the root view reads nothing in the page');
    const lines = [...part('centre').querySelectorAll('.line.foldline')].filter((r) => r.dataset.line);
    assert.deepEqual(lines.map((r) => [r.dataset.path, r.textContent]), [['src/add.cpp', '1[declarations] src/add.cpp']]);

    // A folder takes a level for all it holds, and its own row folds it back.
    await choose('Level for src/', 'names');
    assert.deepEqual(last().requests, [{ target: 'src/add.cpp', fold: 'declarations' }, { target: 'src/', fold: 'names', apply: 'subtree' }]);
    await click(row('src/', 'rootfolder').querySelectorAll('.foldrow')[0]);
    assert.deepEqual(last().requests, [{ target: 'src/', fold: 'line' }], 'folding a folder back takes what was set inside it away');
    assert.deepEqual(rows(), ['./', 'src/', 'copy.cpp', 'logo.bin']);

    // A file opens in place by its own row, and the same row folds it back.
    await click(row('copy.cpp', 'rootfile').querySelectorAll('.foldrow')[0]);
    assert.deepEqual(last().requests.at(-1), { target: 'copy.cpp', fold: 'full' });
    assert.match([...part('centre').querySelectorAll('.line.foldline')].find((r) => r.dataset.path === 'copy.cpp' && r.dataset.line).textContent, /\[full\] copy\.cpp/);
    await click(row('copy.cpp', 'rootfile').querySelectorAll('.foldrow')[0]);
    assert.deepEqual(last().requests.at(-1), { target: 'copy.cpp', fold: 'line' });

    // The raw view of the same request, and the budget it was asked with.
    await choose('Level of everything under the root', 'names');
    assert.deepEqual(last().requests, [{ target: './', fold: 'names', apply: 'subtree' }, { target: 'src/', fold: 'line' }, { target: 'copy.cpp', fold: 'line' }], 'a new base level keeps the reader\'s own levels, which beat it');
    await choose('Project budget', '65536');
    assert.equal(last().budget, 65536);
    await click(bar('Raw'));
    const text = raw()[0];
    assert.match(text, /^\.\/ {2}4 files\n/);
    await click(bar('Copy'));
    assert.equal(copied.at(-1), text);
    assert.equal(page.body.textContent, 'Copied the text');   // named, not repeated: it may be a whole project

    // A folder is a root too, from its row, and the root can go back up.
    await click(bar('Canvas'));
    await click(row('src/', 'rootfolder').querySelectorAll('.rootctl button')[0]);
    assert.equal(last().root, 'src/');
    assert.equal(part('centre').querySelectorAll('.viewbar code')[0].textContent, 'src/');
    await click(bar('Anchor at the folder above'));
    assert.equal(viewer.state.root, 'project');
    assert.deepEqual([...new Set(rows())], ['./', 'src/', 'copy.cpp', 'logo.bin'], 'the reader\'s fold of src/ still holds under the project root');

    // A request that fails says so, and never leaves the last answer standing as if it were this one's.
    failing = true;
    await choose('Project budget', '16384');
    assert.match(part('centre').textContent, /the fold failed/);
    assert.equal(part('centre').querySelector('.line.foldline'), null);
    failing = false;

    // Back to a file: the file view returns, and the choice of file is kept.
    await click(bar('This file'));
    assert.equal(part('centre').querySelector('.rawcanvas'), null);
    assert.equal(part('centre').querySelector('.code').dataset.file, 'copy.cpp');
    viewer.destroy();
});

/**
 * What the root fold answers for a test, as `sub0canvas fold --request` would: folders first, a row per listed file, a file opened to its text where a request
 * names it and a listed file with no text said to be unavailable.
 */
function rootAnswer({ root, requests }) {
    const documents = ['copy.cpp', 'logo.bin', 'src/add.cpp', 'src/notes.txt'].filter((path) => path.startsWith(root)).map((path) => ({ path }));
    const level = (path) => {
        let found = 'line';
        for (const request of requests) {
            if (request.target === path) found = request.fold;
            else if (request.target?.endsWith('/') && request.apply === 'subtree' && (request.target === './' || path.startsWith(request.target))) found = request.fold;
        }
        return found;
    };
    const rows = [{ path: './', kind: 'tree', role: 'folder', text: `./  ${documents.length} files` }];
    const file = (document) => {
        if (level(document.path) === 'line') return rows.push({ path: document.path, kind: 'tree', role: 'file', text: document.path });
        rows.push({ path: document.path, kind: 'tree', role: 'openFile', text: `=== ${document.path} worktree ===` });
        rows.push(document.path.endsWith('.bin') ? { path: document.path, kind: 'notice', role: 'unavailable', text: `(source unavailable for ${document.path})` }
            : { path: document.path, kind: 'source', line: 1, text: `[${level(document.path)}] ${document.path}` });
    };
    for (const folder of [...new Set(documents.filter((d) => d.path.includes('/')).map((d) => d.path.slice(0, d.path.indexOf('/') + 1)))]) {
        const inside = documents.filter((d) => d.path.startsWith(folder));
        rows.push({ path: folder, kind: 'tree', role: 'folder', text: `${folder}  ${inside.length} files` });
        if (!requests.some((r) => r.target === folder && r.fold === 'line')) inside.forEach(file);
    }
    documents.filter((d) => !d.path.includes('/')).forEach(file);
    return { files: documents.length, read: 0, rendered: rows.map((row) => row.text).join('\n'), rows };
}

test('a Markdown file shows rendered on request, and a click there selects its section', async () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const text = '# Guide\n\nSee **this** <script>x</script>.\n\n## Next\n\n- item\n';
    const viewer = browser.S0CanvasViewer.mount(host, { repository: {
        open: async () => ({ revisionId: 'f'.repeat(40) }),
        tree: async () => ({ entries: [{ name: 'a.md', kind: 'file', textId: 't' }], next: null }),
        file: async () => ({ textId: 't', text, next: null }),
        blocks: async () => ({ textId: 't', entries: [{ id: 'b1', name: 'Guide', first: 1, last: 4 }, { id: 'b2', name: 'Next', first: 5, last: 7 }], next: null }),
    } });
    await viewer.settled();
    part('centre').querySelector('button[title="a.md"]').click();
    await viewer.settled();
    assert.match(part('centre').textContent, /# Guide/);
    part('centre').querySelector('button[title="Show this Markdown file rendered"]').click();
    await viewer.settled();
    assert.doesNotMatch(part('centre').textContent, /# Guide|\*\*/);
    assert.match(part('centre').textContent, /<script>x<\/script>/);
    assert.equal(part('centre').querySelector('script'), null);
    assert.equal(part('centre').querySelector('strong').textContent, 'this');
    part('centre').querySelector('h2').click();
    await viewer.settled();
    assert.match(part('centre').querySelector('h2').className, /sel/);
    viewer.destroy();
});

test('a working tree says where the reader is and shows who else is here', async () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const told = [];
    let others = [{ actor: 'agent/b', source: 'presence', path: 'a.md', from: 2, to: 3, expires: 30 },
        { actor: 'agent/c', source: 'claim', kind: 'file', target: 'a.md', path: 'a.md', mode: 'write', expires: 60 }];
    const viewer = browser.S0CanvasViewer.mount(host, { presenceMs: 0, repository: {
        open: async () => ({ revisionId: 'f'.repeat(40), at: { worktree: true } }),
        tree: async () => ({ entries: [{ name: 'a.md', kind: 'file', textId: 't' }], next: null }),
        file: async () => ({ textId: 't', text: 'one\ntwo\nthree\n', next: null }),
        blocks: async () => ({ textId: 't', entries: [], next: null }),
        presence: async (where) => { told.push(where); },
        peers: async () => ({ peers: others }),
    } });
    await viewer.settled();
    assert.equal(JSON.stringify(told), '[{}]');
    assert.match(part('centre').textContent, /agent\/b · a\.md:2-3/);
    assert.match(part('centre').textContent, /agent\/c · a\.md · claimed to write/);
    others = [];
    part('centre').querySelector('button[title="a.md"]').click();
    await viewer.settled();
    assert.equal(JSON.stringify(told.at(-1)), '{"path":"a.md"}');
    assert.doesNotMatch(part('centre').textContent, /Also here/);
    viewer.destroy();
});

test('a working tree whose claims cannot be read says so rather than showing nobody', async () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    const viewer = browser.S0CanvasViewer.mount(host, { presenceMs: 0, repository: {
        open: async () => ({ revisionId: 'f'.repeat(40), at: { worktree: true } }),
        tree: async () => ({ entries: [{ name: 'a.md', kind: 'file', textId: 't' }], next: null }),
        file: async () => ({ textId: 't', text: 'one\n', next: null }),
        blocks: async () => ({ textId: 't', entries: [], next: null }),
        presence: async () => {},
        peers: async () => ({ peers: [{ actor: 'agent/b', source: 'presence', path: 'a.md', expires: 30 }], problem: 'bad ref' }),
    } });
    await viewer.settled();
    assert.match(part('centre').textContent, /Who else is here cannot be fully read/);
    assert.match(part('centre').textContent, /agent\/b · a\.md/);
    viewer.destroy();
});

test('a server started for nobody is asked for presence once', async () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    let asked = 0;
    const viewer = browser.S0CanvasViewer.mount(host, { repository: {
        open: async () => ({ revisionId: 'f'.repeat(40), at: { worktree: true } }),
        tree: async () => ({ entries: [{ name: 'a.md', kind: 'file', textId: 't' }], next: null }),
        file: async () => ({ textId: 't', text: 'one\n', next: null }),
        blocks: async () => ({ textId: 't', entries: [], next: null }),
        presence: async () => { ++asked; throw Object.assign(new Error('nobody'), { code: 'not-offered' }); },
        peers: async () => ({ peers: [] }),
    } });
    await viewer.settled();
    part('centre').querySelector('button[title="a.md"]').click();
    await viewer.settled();
    assert.equal(asked, 1);
    viewer.destroy();
});

test('every folding lab scenario shows in the shell', { skip: !foldTool && 'build the native CLI' }, async () => {
    const { scenarios } = require('../fixtures/fold-lab/capabilities.json');
    const sample = path.join(__dirname, '../fixtures/fold-lab/sample');
    for (const { label, request, expect } of scenarios) {
        const browser = loadViewer();
        const { host, part } = makeHost(browser);
        const text = fs.readFileSync(path.join(sample, request.path), 'utf8');
        const planned = JSON.parse(execFileSync(foldTool, ['fold', '--request'], { input: JSON.stringify({ ...request, text, structure: true }) }));
        const viewer = browser.S0CanvasViewer.mount(host, { repository: {
            open: async () => ({ revisionId: 'f'.repeat(40) }),
            tree: async () => ({ entries: [{ name: 'sample', kind: 'file', textId: 't' }], next: null }),
            file: async () => ({ textId: 't', text, next: null }),
            blocks: async () => ({ textId: 't', entries: [], next: null }),
            fold: async () => ({ ...planned, path: 'sample' }),
        } });
        await viewer.settled();
        part('centre').querySelector('button[title="sample"]').click();
        await viewer.settled();
        part('centre').querySelector('select[aria-label="Folding level"]').onchange({ currentTarget: { value: 'signatures' } });
        await viewer.settled();
        assert.ok(part('centre').textContent.includes(expect.contains), label);
        viewer.destroy();
    }
});

test('the walk source reads ahead and replays a walk without a request', async () => {
    const { createWalkProvider } = require('../src/provider.js');
    const asked = [];
    const source = createWalkProvider(repositorySource(asked), { capture: true, prefetch: true });
    await source.tree({ path: 'src' });
    await source.tree({ path: 'src', cursor: 'page-2' });
    await source.blocks({ path: 'src/add.cpp' });
    await source.file({ path: 'src/notes.txt' });
    assert.deepEqual(asked, ['tree src', 'tree src', 'blocks src/add.cpp', 'file src/notes.txt', 'blocks src/notes.txt']);
    source.replay();
    asked.length = 0;
    await source.blocks({ path: 'src/add.cpp' });
    assert.deepEqual(asked, []);
    await assert.rejects(source.file({ path: 'copy.cpp' }), /missing captured/);
});

// R-SEAM-4
test('a source that is refused stays on the page marked as no longer readable', async () => {
    const browser = loadViewer();
    const { host, part } = makeHost(browser);
    let failure;
    const viewer = browser.S0CanvasViewer.mount(host, {
        providerPollMs: 0,
        provider: {
            manifest: async () => { if (failure) throw failure; return { documents: [{ id: 'sample', sequence: 1 }] }; },
            document: async () => extensionEntries(),
            changes: async () => { if (failure) throw failure; return { next: null, entries: [], frontier: '{"format":"frontier-1","writers":[]}' }; },
        },
    });
    await viewer.refreshProvider();
    const marked = () => [part('app').getAttribute('data-stale') !== null, /no longer readable/i.test(part('provider').textContent)];
    const shown = part('nav').textContent;

    failure = new Error('connection lost');
    await viewer.refreshProvider();
    assert.deepEqual(marked(), [false, false], 'a lost connection is not a refusal');

    failure = Object.assign(new Error('access denied'), { status: 403 });
    await viewer.refreshProvider();
    assert.deepEqual(marked(), [true, true]);
    assert.equal(part('nav').textContent, shown);

    failure = new Error('connection lost');
    await viewer.refreshProvider();
    assert.deepEqual(marked(), [true, true], 'it stays marked until the source is read again');

    failure = undefined;
    await viewer.refreshProvider();
    assert.deepEqual(marked(), [false, false]);

    failure = Object.assign(new Error('access denied'), { status: 403 });
    await viewer.refreshProvider();
    viewer.load(extensionEntries());
    assert.deepEqual(marked(), [false, false], 'a local source replaces it');
    viewer.destroy();
});

test('the host sets how long the page waits before it asks again, and 0 stops it', async () => {
    for (const [providerPollMs, expected] of [[undefined, 1000], [7, 7], [0, undefined]]) {
        const browser = loadViewer();
        const waits = [];
        browser.setTimeout = (run, ms) => waits.push(ms);
        const { host } = makeHost(browser);
        const viewer = browser.S0CanvasViewer.mount(host, {
            ...(providerPollMs === undefined ? {} : { providerPollMs }),
            provider: {
                manifest: async () => ({ documents: [] }),
                document: async () => [],
                changes: async () => ({ entries: [], next: null, frontier: JSON.stringify({ format: 'frontier-1', writers: [] }) }),
            },
        });
        await viewer.refreshProvider();
        assert.equal(waits.at(-1), expected, String(providerPollMs));
        viewer.destroy();
    }
});

test('a first read that keeps failing is tried less and less often', async () => {
    const browser = loadViewer();
    const waits = [];
    browser.setTimeout = (run, ms) => waits.push(ms);
    const { host } = makeHost(browser);
    const viewer = browser.S0CanvasViewer.mount(host, { provider: { manifest: async () => ({}), document: async () => [] } });
    for (let read = 0; read < 7; read++) await viewer.refreshProvider();
    assert.deepEqual(waits.slice(-7), [1000, 2000, 4000, 8000, 16000, 30000, 30000]);
    viewer.destroy();
});
