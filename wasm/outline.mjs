import '../src/local-session.js';
import { createReader, MAX_FRAME, WINDOW } from './reader.mjs';
import { openReference } from './reference.mjs';
import { openJSON } from './json.mjs';

export function sameOriginURL(value, page) {
    const url = new URL(value, page);
    if (url.origin !== new URL(page).origin || !['http:', 'https:'].includes(url.protocol)) throw new Error('the bundle must be served from this origin');
    return url;
}

export function fallbackURL(page) {
    const url = new URL('../index.html', page);
    const bundle = new URL(page).searchParams.get('bundle');
    if (bundle) url.searchParams.set('bundle', sameOriginURL(bundle, page).href);
    return url;
}

export async function readFrameResponse(response) {
    if (!response.ok || !response.body) throw new Error('could not load the block table');
    const stream = response.body.getReader();
    const chunks = [];
    let size = 0;
    try {
        for (;;) {
            const { value, done } = await stream.read();
            if (done) break;
            size += value.length;
            if (size > MAX_FRAME) { await stream.cancel(); throw new Error('the block table is too large'); }
            chunks.push(value);
        }
    } finally {
        stream.releaseLock();
    }
    const bytes = new Uint8Array(size);
    let index = 0;
    for (const chunk of chunks) { bytes.set(chunk, index); index += chunk.length; }
    return bytes;
}

async function start() {
    const q = (id) => document.getElementById(id);
    const page = new URL(location.href);
    const params = page.searchParams;
    const fallback = fallbackURL(page);
    q('snapshot').href = fallback.href;
    const mode = params.get('decoder');
    const source = params.get('frame') || (mode === 'json' ? '../out/wasm/outline.json' : '../out/wasm/outline.bin');
    const timing = {};
    let t = performance.now();
    const response = await S0Session.fetch(sameOriginURL(source, page), { redirect: 'error' });
    const server = response.headers.get('server-timing');
    if (server?.startsWith('git-outline;dur=')) timing.gitProducerMs = Number(server.slice('git-outline;dur='.length));
    const bytes = await readFrameResponse(response);
    timing.responseBytes = bytes.length;
    timing.fetchMs = performance.now() - t;
    let reader, count;
    if (mode === 'js' || mode === 'json') {
        t = performance.now();
        reader = mode === 'json' ? openJSON(bytes) : openReference(bytes);
        timing.validateMs = performance.now() - t;
        count = reader.count;
    } else {
        t = performance.now();
        reader = await createReader();
        timing.moduleMs = performance.now() - t;
        t = performance.now();
        reader.copy(bytes);
        timing.copyMs = performance.now() - t;
        t = performance.now();
        count = reader.validate();
        timing.validateMs = performance.now() - t;
    }

    const status = q('status'), list = q('blocks'), previous = q('previous'), next = q('next');
    let first = 0, selected = -1;
    const render = () => {
        const rows = reader.window(first, Math.min(WINDOW, count - first));
        const fragment = document.createDocumentFragment();
        for (const [i, row] of rows.entries()) {
            const item = document.createElement('li'), button = document.createElement('button');
            const ordinal = first + i;
            button.type = 'button';
            button.textContent = row.name;
            button.setAttribute('aria-pressed', String(ordinal === selected));
            button.addEventListener('click', () => {
                selected = ordinal;
                list.querySelector('[aria-pressed="true"]')?.setAttribute('aria-pressed', 'false');
                button.setAttribute('aria-pressed', 'true');
            });
            item.append(button, document.createTextNode(' ' + row.path + ' · ' + row.first + '–' + row.last));
            fragment.append(item);
        }
        list.start = first + 1;
        list.replaceChildren(fragment);
        previous.disabled = first === 0;
        next.disabled = first + rows.length >= count;
        status.textContent = count ? 'Blocks ' + (first + 1) + '–' + (first + rows.length) + ' of ' + count : 'No blocks in this table';
    };
    previous.addEventListener('click', () => { first -= WINDOW; render(); });
    next.addEventListener('click', () => { first += WINDOW; render(); });
    addEventListener('pagehide', (event) => { if (!event.persisted) reader.release?.(); });
    t = performance.now();
    render();
    timing.firstWindowMs = performance.now() - t;
    requestAnimationFrame(() => setTimeout(() => {
        timing.firstPaintMs = performance.now();
        status.dataset.timing = JSON.stringify(timing);
    }, 0));
}

if (typeof document !== 'undefined') {
    start().catch((error) => {
        document.getElementById('status').textContent = error.message;
        try {
            const fallback = fallbackURL(location.href);
            if (fallback.searchParams.has('bundle')) location.replace(fallback.href);
        } catch { /* keep the standard viewer link available */ }
    });
}
