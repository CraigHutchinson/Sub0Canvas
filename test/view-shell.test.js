'use strict';

const assert = require('node:assert/strict');
const fs = require('node:fs');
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
    constructor() {
        super();
        this.nodeType = 1;
        this.dataset = {};
        this.value = '';
        this.style = {};
        this.classList = { toggle() {} };
        this.children = [];
    }
    append(child) { this.children.push(child); }
    replaceChildren(...children) { this.children = children; }
    querySelector() { return null; }
    setAttribute() {}
    get textContent() { return this.children.map((child) => child.textContent ?? child).join(''); }
}

function makeHost(browser) {
    const host = new Element();
    host.ownerDocument = { defaultView: browser, createElement: () => new Element() };
    const parts = new Map();
    host.querySelector = (selector) => parts.get(selector) ?? null;
    const part = (name) => parts.get(`[data-canvas-part="${name}"]`);
    for (const name of ['app', 'nav', 'centre', 'inspector', 'turns', 'doc-select', 'problems', 'drop', 'pick-dir', 'pick-files', 'load-demo']) {
        parts.set(`[data-canvas-part="${name}"]`, new Element());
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
