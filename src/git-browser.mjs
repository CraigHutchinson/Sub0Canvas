const params = new URLSearchParams(location.search);
const status = document.getElementById('browse-status');
const tree = document.getElementById('browse-tree');
const pane = document.getElementById('browse-file');
const metrics = [];
const openedAt = performance.now();
let id, pending = Promise.resolve(), nextFile, visibleFile, fileGeneration = 0;
const prefetch = params.get('prefetch') === '1';
const tracing = params.get('trace') === '1';
const capture = params.get('replay') === '1' ? new Map() : null;
let replaying = false;

async function request(url, method = 'GET', kind) {
    const started = performance.now();
    const response = await fetch(url, { method });
    const payload = await response.text();
    const received = performance.now();
    const reply = JSON.parse(payload);
    if (kind && tracing) metrics.push({ kind, elapsedMs: received - started, parseMs: performance.now() - received,
        bytes: Number(response.headers.get('content-length') ?? 0), serverMs: Number(response.headers.get('server-timing')?.split('dur=')[1] ?? 0) });
    if (!response.ok || !reply.ok) throw new Error(reply.error || 'Git browse request failed');
    return reply;
}

async function read(op, path, cursor = 0) {
    const key = capture && op !== 'stats' ? JSON.stringify([op, path, cursor]) : null;
    if (replaying && key) {
        const reply = capture.get(key);
        if (!reply) throw new Error('missing captured browse response');
        return reply;
    }
    const reply = await request('/browse/read?' + new URLSearchParams({ id, op, path, cursor }), 'GET', op);
    if (key) capture.set(key, reply);
    return reply;
}

function queue(action) {
    pending = action().catch((error) => {
        status.textContent = error.message;
        throw error;
    });
    // Event listeners don't consume a promise, while the benchmark can still await the observed failure.
    pending.catch(() => {});
}

function appendList(list, folder, entries) {
    const ordered = [...entries.filter((x) => x.folder), ...entries.filter((x) => !x.folder)];
    const files = ordered.filter((x) => !x.folder);
    let fileIndex = 0;
    for (const entry of ordered) {
        const path = folder ? folder + '/' + entry.name : entry.name;
        const row = document.createElement('li');
        const action = document.createElement('button');
        action.type = 'button';
        action.textContent = entry.name;
        action.dataset.path = path;
        action.dataset.kind = entry.folder ? 'folder' : 'file';
        row.append(action);
        if (entry.folder) {
            const children = document.createElement('ul');
            children.hidden = true;
            row.append(children);
            action.setAttribute('aria-expanded', 'false');
            let loaded;
            action.addEventListener('click', () => queue(async () => {
                loaded ??= loadFolder(children, path).catch((error) => { loaded = undefined; throw error; });
                await loaded;
                children.hidden = !children.hidden;
                action.setAttribute('aria-expanded', String(!children.hidden));
            }));
        } else {
            const following = files[++fileIndex]?.name;
            action.addEventListener('click', () => queue(() => open(path, following && (folder ? folder + '/' + following : following))));
        }
        list.append(row);
    }
}

async function loadFolder(list, path) {
    let cursor = 0;
    const entries = [];
    do {
        const page = await read('tree', path, cursor);
        entries.push(...page.entries);
        cursor = page.next;
    } while (cursor !== null);
    appendList(list, path, entries);
}

async function open(path, following) {
    const generation = ++fileGeneration;
    const cached = nextFile?.path === path ? nextFile.result : null;
    nextFile = null;
    const file = await cached ?? await read('file', path);
    if (generation !== fileGeneration) return;
    visibleFile = path;
    if (prefetch && following && !replaying) {
        nextFile = { path: following, result: read('file', following).catch(() => null) };
    }
    renderFile(file);
}

function renderFile(file) {
    const heading = document.createElement('h2');
    heading.textContent = file.path;
    pane.replaceChildren(heading);
    if (file.status !== 'text') {
        const note = document.createElement('p');
        note.textContent = file.status;
        pane.append(note);
        return;
    }
    const lines = file.text.split('\n');
    if (!file.blocks.length) {
        const code = document.createElement('pre');
        code.textContent = file.text;
        pane.append(code);
        return;
    }
    let expanded;
    const code = document.createElement('pre');
    for (const block of file.blocks) {
        const button = document.createElement('button');
        button.type = 'button';
        button.dataset.block = block.id;
        button.textContent = block.name;
        button.setAttribute('aria-expanded', 'false');
        const row = document.createElement('div');
        row.append(button);
        pane.append(row);
        button.addEventListener('click', () => {
            if (expanded) expanded.setAttribute('aria-expanded', 'false');
            if (expanded === button) {
                expanded = undefined;
                code.remove();
                return;
            }
            expanded = button;
            button.setAttribute('aria-expanded', 'true');
            code.textContent = lines.slice(block.first - 1, block.last).join('\n');
            row.append(code);
        });
    }
}

queue(async () => {
    const query = new URLSearchParams({ repo: params.get('repo') ?? 'self', rev: params.get('rev') ?? 'HEAD', backend: params.get('backend') ?? 'cli' });
    const session = await request('/browse/session?' + query, 'POST', 'session');
    id = session.id;
    status.textContent = session.revision;
    await loadFolder(tree, '');
    await new Promise((resolve) => requestAnimationFrame(() => setTimeout(resolve, 0)));
    if (tracing) metrics.push({ kind: 'rootPaint', elapsedMs: performance.now() - openedAt, bytes: 0 });
    tree.dataset.loaded = '1';
});

window.S0GitBrowser = {
    pending: () => pending,
    metrics,
    file: () => visibleFile,
    async replay() {
        if (!capture) throw new Error('browse responses were not captured');
        replaying = true;
        tree.replaceChildren();
        pane.replaceChildren();
        nextFile = null;
        await loadFolder(tree, '');
    },
    stats: () => read('stats', ''),
    close: () => id && request('/browse/session?' + new URLSearchParams({ id }), 'DELETE'),
};
addEventListener('pagehide', () => {
    if (id) fetch('/browse/session?' + new URLSearchParams({ id }), { method: 'DELETE', keepalive: true }).catch(() => {});
});
