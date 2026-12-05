'use strict';

const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { readEntries } = require('./support.js');
const test = require('node:test');
const vm = require('node:vm');

function loadViewer() {
    const browser = Object.assign(new EventTarget(), { AbortController, URLSearchParams });
    browser.window = browser;
    const context = vm.createContext(browser);
    for (const file of ['model.js', 'view.js']) {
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
        createTextNode: (text) => new TextNode(text, document),
    };
    browser.innerHeight = 900;
    const host = new Element('main', document);
    const part = (name) => host.querySelector(`[data-canvas-part="${name}"]`);
    for (const name of ['app', 'nav', 'centre', 'inspector', 'turns', 'doc-select', 'problems', 'drop', 'pick-dir', 'pick-files', 'load-demo']) {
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
