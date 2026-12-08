// The folding lab's saved views (docs/VIEWS.md section 9): its sessions, their composition and review. The catalog itself (publications, access, references
// and changes) is `sub0canvas serve --views` (`saved-view-1`), which this file starts and vouches its actors to.
import { createHash, randomBytes } from 'node:crypto';
import { readFile } from 'node:fs/promises';
import { homedir } from 'node:os';
import { join } from 'node:path';
import { createLineWorker } from './line-worker.mjs';
import { json, invoke, readRequest } from './local-json.mjs';

class CatalogError extends Error {
    constructor(status, code, message) {
        super(message);
        this.status = status;
        this.code = code;
    }
}

function requireView(condition, message, status = 400, code = 'bad-request') {
    if (!condition) throw new CatalogError(status, code, message);
}

const unavailable = () => new CatalogError(404, 'not-found', 'The resource is unavailable');

function stable(value) {
    if (Array.isArray(value)) return value.map(stable);
    if (value && typeof value === 'object') return Object.fromEntries(Object.keys(value).sort().map((key) => [key, stable(value[key])]));
    return value;
}

const digestOf = (value) => createHash('sha256').update(JSON.stringify(stable(value))).digest('hex');
const isDigest = (value) => typeof value === 'string' && /^[0-9a-f]{64}$/.test(value);
const isRevision = (value) => typeof value === 'string' && /^[0-9a-f]{40}$/.test(value);   // a catalog revision
const isViewId = (value) => typeof value === 'string' && /^[a-z0-9][a-z0-9_-]{0,79}$/.test(value);

/** What differs between two revisions of a model, entry by entry. */
function compareModel(before, after) {
    if (after?.type !== 'geometry-index') return [];
    const old = (before?.type === after.type ? before.entries : null) ?? {}, next = after.entries;
    const value = (entries, key) => Object.hasOwn(entries, key) ? entries[key] : null;
    return [...new Set([...Object.keys(old), ...Object.keys(next)])].sort()
        .filter((key) => value(old, key) !== value(next, key))
        .map((key) => ({ field: 'model-entry', key, before: value(old, key), after: value(next, key) }));
}

/** Where this checkout's lab keeps its catalog, outside the checkout. */
export const catalogDirectory = (root) => process.env.SUB0CANVAS_VIEW_CATALOG ??
    join(homedir(), '.cache', 'sub0canvas', 'view-catalog', digestOf(root).slice(0, 24));

const statuses = { 'bad-request': 400, 'not-found': 404, 'stale-head': 409, 'too-large': 413, 'bad-cursor': 410, 'not-available': 503 };

function catalogClient(directory, executable) {
    let worker;
    return async (actor, op, fields = {}) => {
        const exe = executable();
        requireView(exe, 'Saved views need a local build', 503, 'not-available');
        if (!worker) {
            const mine = createLineWorker(exe, ['serve', '--views', directory, '--vouched', 'yes'],
                { name: 'catalog', most: 256, onClose() { if (worker === mine) worker = undefined; } });
            worker = mine;
        }
        const reply = JSON.parse(await worker.send({ ...fields, schema: 'saved-view-1', op, actor }));
        if (!reply.ok) throw new CatalogError(statuses[reply.error.code] ?? 500, reply.error.code, reply.error.message);
        return reply;
    };
}

const scope = (path, level = 'signatures') => ({ op: 'file', mount: 'sample', path, level });
const empty = { op: 'empty' };
const ref = (entry) => ({ op: 'ref', id: entry.id, revision: entry.revision });
const combine = (left, right, op = 'union') => ({ op, left, right });
const make = (id, kind, name, expression, model) => ({
    format: 'canvas-view-1', id, kind, name, tags: ['game'], expression, ...(model && { model }),
});
const bootstrapActor = 'sample-publisher';
const demoIds = new Set(['geometry-index', 'math-geometry']);

function readExpression(node, resolve, tick, depth = 0) {
    tick();
    requireView(depth < 33, "Selection expression is too deep");
    requireView(node && typeof node === 'object' && !Array.isArray(node), 'Invalid selection expression');
    const { op } = node;
    if (op === 'ref') {
        requireView(isViewId(node.id) && isRevision(node.revision), 'Invalid immutable reference');
        return resolve(node);
    }
    if (op === 'empty') return empty;
    if (['file', 'folder', 'block', 'range'].includes(op)) {
        requireView(node.mount === 'sample', 'Selected mount is unavailable', 404, 'not-found');
        const { mount, path, level, pin, target, first, last } = node;
        return { op, mount, path, level, pin, target, first, last };
    }
    const visit = (next) => readExpression(next, resolve, tick, depth + 1);
    if (op === 'stack') {
        requireView(Array.isArray(node.layers) && node.layers.length <= 128, 'Invalid layer stack');
        return { op, layers: node.layers.map((layer) => ({
            expression: visit(layer.expression), ...(layer.exclude && { exclude: visit(layer.exclude) }),
        })) };
    }
    if (op === 'complement') return { op, universe: visit(node.universe), right: visit(node.right) };
    requireView(['union', 'intersection', 'difference', 'symmetricDifference', 'patch'].includes(op), 'Unknown selection expression');
    return { op, left: visit(node.left), right: visit(node.right), ...(op === 'patch' && node.exclude && { exclude: visit(node.exclude) }) };
}

async function prepare(catalog, actor, expression, baseline, bindings = {}, additions = new Map()) {
    // The catalog says what each reference stands for, to this actor.
    const reached = await catalog(actor, 'closure', { expressions: [expression, ...(baseline ? [baseline] : [])], bindings,
        additions: [...additions.values()] });
    const byRevision = new Map(reached.definitions.map((item) => [item.revision, item]));
    const standing = new Map(reached.references.map((entry) => [entry.id + '@' + entry.asked, byRevision.get(entry.revision)]));
    const refs = Object.create(null);
    const dependencies = new Map();
    const visiting = new Set();
    const selectors = [];
    let count = 0;
    const tick = () => requireView(++count <= 4096, 'Selection exceeds the evaluation limit', 413, 'too-large');
    const resolve = (entry) => {
        const item = standing.get(entry.id + '@' + entry.revision);
        if (!item) throw unavailable();
        dependencies.set(item.revision, item);
        requireView(dependencies.size <= 128, 'Too many view dependencies', 413, 'too-large');
        if (Object.hasOwn(refs, item.revision)) return { op: 'ref', revision: item.revision };
        requireView(!visiting.has(item.revision) && visiting.size < 32, 'Cyclic or deep view references');
        visiting.add(item.revision);
        refs[item.revision] = readExpression(item.expression, resolve, tick);
        visiting.delete(item.revision);
        return { op: 'ref', revision: item.revision };
    };
    const current = readExpression(expression, resolve, tick);
    const old = baseline && readExpression(baseline, resolve, tick);
    const walk = (node) => {
        if (node.path !== undefined) selectors.push(node);
        for (const key of ['left', 'right', 'universe', 'exclude']) if (node[key]) walk(node[key]);
        for (const layer of node.layers ?? []) { walk(layer.expression); if (layer.exclude) walk(layer.exclude); }
    };
    walk(current);
    if (old) walk(old);
    for (const expression of Object.values(refs)) walk(expression);
    return { expression: current, baseline: old, refs, dependencies, selectors };
}

function union(expressions, first = 0, last = expressions.length) {
    if (first === last) return empty;
    if (last - first === 1) return expressions[first];
    const middle = first + Math.floor((last - first) / 2);
    return combine(union(expressions, first, middle), union(expressions, middle, last));
}

const levels = new Set(['line', 'names', 'signatures', 'declarations', 'full']);
const pathsIn = (spans) => [...new Set(spans.map(({ path }) => path))];
const rememberPaths = (state, spans) => { state.fileOrder = [...new Set([...state.fileOrder, ...pathsIn(spans)])]; };

function copyExpression(copy) {
    return union(copy.spans.map(({ mount, path, revision, first, last, level }) =>
        ({ op: 'range', mount, path, pin: revision, first, last, level })));
}

function normalizeCopies(source, copies) {
    requireView(Array.isArray(copies) && copies.length <= 32 && Buffer.byteLength(JSON.stringify(copies)) <= 20 * 1024,
        'Copied selections exceed the bookmark limit', 413, 'too-large');
    return copies.map((copy) => {
        requireView(isViewId(copy?.origin?.id) && isRevision(copy.origin.revision) && Array.isArray(copy.spans),
            'Invalid copied selection');
        const spans = copy.spans.map((span) => {
            const file = source.files.get(span?.path);
            requireView(file && span.mount === file.mount && span.revision === file.revision,
                'Copied selection source is unavailable', 422, 'unresolved');
            const { mount, path, revision, first, last, level } = span;
            requireView(Number.isInteger(first) && Number.isInteger(last) &&
                first >= 1 && last >= first && last <= file.lines && levels.has(level), 'Invalid copied source range');
            return { mount, path, revision, first, last, level };
        });
        return { origin: { id: copy.origin.id, revision: copy.origin.revision }, spans };
    });
}

function normalizeBase(source, base) {
    if (base == null) return null;
    const file = source.files.get(base.path);
    requireView(base.op === 'file' && file && base.mount === file.mount && base.pin === file.revision &&
        levels.has(base.level), 'Base file source is unavailable', 422, 'unresolved');
    return { ...scope(file.path, base.level), pin: file.revision };
}

function expressionOf(state) {
    const shared = union([...(state.base ? [state.base] : []), ...state.imports.map(ref), ...state.copies.map(copyExpression)]);
    const local = state.local ? combine(shared, state.local, 'patch') : shared;
    return state.exclude ? { op: 'patch', left: local, right: empty, exclude: state.exclude } : local;
}

function definitionDelta(before, after) {
    const changed = [];
    for (const field of ['name', 'tags', 'expression', 'model']) {
        if (digestOf(before?.[field] ?? null) !== digestOf(after?.[field] ?? null))
            changed.push({ field, before: before?.[field] ?? null, after: after?.[field] ?? null });
    }
    changed.push(...compareModel(before?.model, after?.model));
    return changed;
}

function maskedChanges(changes, effective) {
    const key = ({ mount, revision, path }) => JSON.stringify([mount, revision, path]);
    const byFile = new Map();
    for (const item of effective) {
        const id = key(item);
        if (!byFile.has(id)) byFile.set(id, []);
        byFile.get(id).push(item);
    }
    const offsets = new Map();
    const masked = [];
    for (const change of changes) {
        const id = key(change), remaining = byFile.get(id) ?? [];
        let i = offsets.get(id) ?? 0, first = change.first;
        while (i < remaining.length && remaining[i].last < first) i++;
        while (i < remaining.length && remaining[i].first <= change.last) {
            const overlap = remaining[i];
            if (first < overlap.first) masked.push({ ...change, first, last: overlap.first - 1 });
            if (overlap.last >= change.last) { first = change.last + 1; break; }
            first = Math.max(first, overlap.last + 1);
            i++;
        }
        if (first <= change.last) masked.push({ ...change, first });
        offsets.set(id, i);
    }
    return masked;
}

async function fixture(root) {
    const directory = join(root, 'fixtures', 'fold-lab');
    const { files } = JSON.parse(await readFile(join(directory, 'capabilities.json'), 'utf8'));
    const records = await Promise.all(files.map(async (path) => {
        const text = await readFile(join(directory, 'sample', path), 'utf8');
        return { mount: 'sample', path, revision: digestOf(text), lines: text ? text.replace(/\n$/, '').split('\n').length : 0, text };
    }));
    return { files: new Map(records.map((file) => [file.path, file])), pin: digestOf(records.map(({ path, revision }) => [path, revision])) };
}

function requestError(res, op, id, error) {
    const known = error instanceof CatalogError;
    if (!res.headersSent && !res.destroyed) json(res, known ? error.status : 500, {
        schema: 'saved-view-1', ok: false, op, id,
        error: { code: known ? error.code : 'not-available', message: known ? error.message : 'Saved views are temporarily unavailable' },
    });
}

export function savedViewRoutes(root, executable) {
    const catalog = catalogClient(catalogDirectory(root), executable);
    const sessions = new Map();
    const listeners = new Map();   // by resource id: the feeds to wake after a publication here
    const getDefinition = async (actor, resource, revision) => (await catalog(actor, 'get', { resource, revision })).document;
    let startup;
    const modeCall = (mode, fn, request, res) => {
        const python = mode === 'python';
        requireView(python || mode === 'cli', 'Unknown API mode');
        const command = python ? process.env.SUB0CANVAS_SDK_PYTHON : executable();
        requireView(command, 'This API mode needs a local build', 503, 'not-available');
        const args = python ? ['-c', 'import sys; from sub0canvas import ' + fn +
            '; sys.stdout.buffer.write(' + fn + '(sys.stdin.buffer.read().decode("utf-8")).encode("utf-8"))'] :
            fn === 'fold_json' ? ['fold', '--request'] : ['view'];
        return invoke(command, args, request, res).catch((error) => {
            throw new CatalogError(422, 'unresolved', error.message);
        });
    };
    function initialize() {
        if (!startup) startup = (async () => {
            const source = await fixture(root);
            const seed = async (document) => (await catalog(bootstrapActor, 'publish', { resource: document.id, seed: true, document })).document;
            const geometry = await seed(make('geometry-index', 'model', 'Geometry index', scope('game/geometry.cpp', 'full'),
                { type: 'geometry-index', entries: { dot: 'Vector dot product' } }));
            if (geometry) await seed(make('math-geometry', 'view', 'Maths & Geometry', ref(geometry)));
            return source;
        })().catch((error) => { startup = undefined; throw error; });
        return startup;
    }

    function requireSession(token) {
        const session = sessions.get(token);
        if (!session || session.expires < Date.now()) {
            sessions.delete(token);
            throw unavailable();
        }
        session.expires = Date.now() + 60 * 60 * 1000;
        return session;
    }

    async function evaluate(source, actor, expression, before, options, res) {
        const prepared = await prepare(catalog, actor, expression, before, options.bindings, options.additions);
        const files = new Map();
        const blocks = new Set();
        for (const selector of prepared.selectors) {
            if (selector.op === 'folder') {
                const prefix = selector.path ? selector.path + '/' : '';
                for (const [path, file] of source.files) if (path.startsWith(prefix)) files.set(path, file);
            } else {
                const file = source.files.get(selector.path);
                if (file) files.set(selector.path, file);
                if (selector.op === 'block' && file) blocks.add(selector.path);
            }
        }
        const pinned = await Promise.all([...files.values()].map(async ({ text, ...file }) => {
            if (!blocks.has(file.path)) return file;
            const outline = await modeCall(options.mode, 'fold_json', { path: file.path, text, level: 'declarations', symbols: true }, res);
            return { ...file, blocks: outline.symbols };
        }));
        const result = await modeCall(options.mode, 'evaluate_view_json', {
            files: pinned, expression: prepared.expression, baseline: prepared.baseline, refs: prepared.refs, domain: options.domain,
        }, res);
        return { ...result, dependencies: [...prepared.dependencies.values()] };
    }

    async function importsOf(actor, state) {
        const prepared = await prepare(catalog, actor, expressionOf(state), undefined, state.models);
        return new Map([...prepared.dependencies.values()].map((item) => [item.id, item]));
    }

    function watchKeys(session) {
        return new Set([...session.explicit, ...session.dependencies.keys()]);
    }

    /** A cursor a session holds: a name for a frontier of the catalog, which says nothing of other publishers' counts. */
    function mint(session, frontier) {
        const handle = randomBytes(24).toString('hex');
        session.cursors.set(handle, { frontier, order: ++session.minted });
        if (session.cursors.size > 64) {
            const stale = [...session.cursors.keys()].find((key) => key !== session.acknowledged);
            session.cursors.delete(stale);
        }
        return handle;
    }

    function cursorOf(session, handle) {
        const held = session.cursors.get(handle);
        requireView(held, 'Subscription cursor is no longer available', 410, 'gone');
        return held;
    }

    async function heads(session) {
        const reply = await catalog(session.actor, 'heads', { ids: [...watchKeys(session)], known: [...session.known] });
        const entries = reply.heads.map(({ id, name, revision, kind, unavailable }) => {
            if (unavailable) return { id, unavailable };
            session.known.add(id);
            return { id, name, revision, kind };
        });
        return { heads: entries, cursor: mint(session, reply.at.frontier) };
    }

    async function changesSince(session, after) {
        const { frontier } = cursorOf(session, after);
        const reply = await catalog(session.actor, 'changes', { ids: [...watchKeys(session)], since: frontier, known: [...session.known] });
        return { entries: reply.entries, coalesced: reply.coalesced, cursor: mint(session, reply.at.frontier) };
    }

    function watch(ids, notify) {
        for (const id of ids) {
            if (!listeners.has(id)) listeners.set(id, new Set());
            listeners.get(id).add(notify);
        }
        return () => {
            for (const id of ids) {
                const held = listeners.get(id);
                held.delete(notify);
                if (!held.size) listeners.delete(id);
            }
        };
    }

    function published(ids) {
        for (const notify of new Set(ids.flatMap((id) => [...listeners.get(id) ?? []]))) notify();
    }

    function install(session, state, dependencies) {
        session.state = state;
        session.dependencies = dependencies;
        session.generation++;
        session.rewire?.();
        session.signal?.();
    }

    function choose(session, updates) {
        const state = structuredClone(session.state);
        for (const item of updates) {
            const direct = state.imports.find((entry) => entry.id === item.id);
            if (direct) direct.revision = item.revision;
            else if (item.kind === 'model') state.models[item.id] = item.revision;
        }
        return state;
    }

    function authorizedProjection(source, session, state, mode, res) {
        return evaluate(source, session.actor, expressionOf(state), undefined, { mode, bindings: state.models }, res);
    }

    async function dependencyState(session, id) {
        const before = session.dependencies.get(id);
        if (!before) throw unavailable();
        const after = await getDefinition(session.actor, id);
        return { before, after };
    }

    function reviewPage(all, next) {
        const offset = next ?? 0;
        requireView(Number.isSafeInteger(offset) && offset >= 0, 'Invalid comparison page');
        const limit = 64;
        return { entries: all.slice(offset, offset + limit), next: offset + limit < all.length ? offset + limit : null };
    }

    async function preview(source, session, input, res) {
        const { before, after } = await dependencyState(session, input.resource);
        const generation = session.generation;
        const proposed = choose(session, [after]);
        const old = await authorizedProjection(source, session, session.state, input.mode, res);
        const next = await authorizedProjection(source, session, proposed, input.mode, res);
        const compare = (before, after) => modeCall(input.mode, 'evaluate_view_json', { coverage: { before, after } }, res);
        const { changes } = await compare(old.spans, next.spans);
        rememberPaths(proposed, next.spans);
        let masked = [];
        if (input.op === 'preview' && (session.state.local || session.state.exclude)) {
            const strip = (state) => ({ ...state, local: null, exclude: null });
            const rawOld = await authorizedProjection(source, session, strip(session.state), input.mode, res);
            const rawNext = await authorizedProjection(source, session, strip(proposed), input.mode, res);
            masked = maskedChanges((await compare(rawOld.spans, rawNext.spans)).changes, changes);
        }
        await importsOf(session.actor, proposed);
        await importsOf(session.actor, session.state);
        const latest = await getDefinition(session.actor, after.id);
        requireView(session.generation === generation && latest.revision === after.revision,
            'The publication or session moved; request a fresh preview', 409, 'stale-review');
        const fingerprint = digestOf([generation, after.id, before.revision, after.revision, source.pin,
            old.dependencies.map((item) => item.revision), next.dependencies.map((item) => item.revision)]);
        if (input.fingerprint) requireView(input.fingerprint === fingerprint, 'Review no longer matches its inputs', 409, 'stale-review');
        if (input.op === 'preview' && ['effective', 'masked'].includes(input.comparison)) {
            return { from: before.revision, to: after.revision, fingerprint,
                [input.comparison]: reviewPage(input.comparison === 'masked' ? masked : changes, input.next) };
        }
        const semantic = definitionDelta(before, after);
        return { from: before.revision, to: after.revision, fingerprint, definition: reviewPage(semantic, input.next),
            effective: reviewPage(changes), masked: reviewPage(masked),
            ...(input.op === 'accept' && { proposed, dependencies: await importsOf(session.actor, proposed), generation }) };
    }

    async function advanceAutomatically(source, session, mode, res) {
        const current = session.state;
        const updates = [];
        try {
            for (const [id, item] of await importsOf(session.actor, current)) {
                if (current.policies[id] !== 'auto') continue;
                const next = await getDefinition(session.actor, id);
                if (item.revision !== next.revision) updates.push(next);
            }
            if (!updates.length) return {};
            const proposed = choose(session, updates);
            const selection = await authorizedProjection(source, session, proposed, mode, res);
            rememberPaths(proposed, selection.spans);
            const dependencies = await importsOf(session.actor, proposed);
            for (const item of updates) {
                requireView((await getDefinition(session.actor, item.id)).revision === item.revision,
                    'A newer publication arrived during refresh', 409, 'stale-review');
            }
            requireView(current === session.state, 'Session changed during refresh', 409, 'stale-review');
            install(session, proposed, dependencies);
            return { followed: updates.map(({ id, revision }) => ({ id, revision })) };
        } catch (error) {
            if (!(error instanceof CatalogError)) throw error;
            return { blocked: error.code };
        }
    }

    async function openSession(source, input) {
        for (const [token, value] of sessions) if (value.expires < Date.now()) sessions.delete(token);
        requireView(sessions.size < 64, 'Local session limit reached', 429, 'too-large');
        requireView(input.identity === undefined || isDigest(input.identity), 'Invalid actor credential');
        const identity = input.identity ?? randomBytes(32).toString('hex');
        const token = randomBytes(24).toString('hex'), actor = 'actor-' + digestOf(identity).slice(0, 32);
        const session = { token, actor, feed: randomBytes(24).toString('hex'), generation: 0,
            dependencies: new Map(), explicit: new Set(), known: new Set(), delivered: new Set(), cursors: new Map(), minted: 0, expires: Date.now() + 60 * 60 * 1000,
            state: { imports: [], copies: [], base: null, fileOrder: [], local: null, exclude: null, models: {}, policies: {} } };
        if (input.watch) {
            requireView(Array.isArray(input.watch) && input.watch.length <= 32 && input.watch.every(isViewId), 'Invalid watch list');
            for (const id of input.watch) { await getDefinition(actor, id); session.explicit.add(id); }
        }
        const opened = await heads(session);
        sessions.set(token, session);
        session.acknowledged = opened.cursor;
        return { token, feed: session.feed, identity, actor, pin: source.pin, heads: opened.heads, cursor: session.acknowledged };
    }

    function delivered(session, batch) {
        session.delivered.add(batch.cursor);
        if (session.delivered.size > 32) session.delivered.delete(session.delivered.values().next().value);
        return batch;
    }

    async function inlineReview(session, batch) {
        if (batch.entries.length !== 1) return batch;
        const hint = batch.entries[0];
        const from = session.dependencies.get(hint.id);
        if (!from || hint.unavailable || !hint.revision) return batch;
        let to;
        try {
            to = await getDefinition(session.actor, hint.id, hint.revision);
            await prepare(catalog, session.actor, from.expression);
            await prepare(catalog, session.actor, to.expression);
        } catch (error) {
            if (!(error instanceof CatalogError)) throw error;
            return batch;
        }
        const entries = definitionDelta(from, to);
        if (entries.length <= 16 && JSON.stringify(entries).length <= 4096) {
            hint.delta = { from: from.revision, to: to.revision, entries };
        }
        return batch;
    }

    async function stream(req, res, url) {
        const session = requireSession(url.searchParams.get('session'));
        if (session.feed !== url.searchParams.get('key')) throw unavailable();
        requireView(!session.signal, 'This session already has a feed', 409, 'conflict');
        let cursor = req.headers['last-event-id'] || url.searchParams.get('cursor') || session.acknowledged;
        cursorOf(session, cursor);
        res.writeHead(200, { 'content-type': 'text/event-stream', 'cache-control': 'no-store', 'referrer-policy': 'no-referrer' });
        res.flushHeaders();
        let stop = () => {};
        let waiting = false, sending = false, again = false;
        const send = async () => {
            if (sending) { again = true; return; }
            if (waiting || res.destroyed) return;
            sending = true;
            try {
                do {
                    again = false;
                    const replay = await changesSince(session, cursor);
                    const batch = url.searchParams.get('inline') === '1' ? await inlineReview(session, replay) : replay;
                    cursor = batch.cursor;
                    if (!batch.entries.length || res.destroyed) continue;
                    delivered(session, batch);
                    waiting = !res.write('id: ' + cursor + '\nevent: changes\ndata: ' + JSON.stringify(batch) + '\n\n');
                    if (waiting) res.once('drain', () => { waiting = false; send(); });
                } while (again && !waiting);
            } catch (error) {
                res.end('event: reset\ndata: {}\n\n');
            } finally {
                sending = false;
            }
        };
        session.signal = send;
        session.rewire = () => { stop(); stop = watch([...watchKeys(session)], send); };
        session.rewire();
        const timer = setInterval(() => {
            if (session.expires < Date.now()) { res.end(); return; }
            if (!waiting && !res.destroyed && !res.write(': keepalive\n\n')) {
                waiting = true;
                res.once('drain', () => { waiting = false; send(); });
            }
        }, 15_000);
        res.once('close', () => {
            stop();
            clearInterval(timer);
            session.signal = session.rewire = undefined;
        });
        send();
    }

    return async function savedViews(req, url, res) {
        let input;
        try {
            const source = await initialize();
            if (req.method === 'GET' && url.pathname === '/fold-lab/views/events') { await stream(req, res, url); return; }
            requireView(req.method === 'POST' && url.pathname === '/fold-lab/views', 'Use POST for saved-view operations', 405);
            requireView(req.headers['content-type']?.split(';')[0].trim() === 'application/json', 'Expected application/json', 415);
            try { input = await readRequest(req); } catch (error) { throw new CatalogError(400, 'bad-request', error.message); }
            const { op, resource, mode = 'cli' } = input;
            requireView(typeof op === 'string' && (!input.schema || input.schema === 'saved-view-1'), 'Invalid saved-view envelope');
            input.mode = mode;
            const send = (data) => json(res, 200, { schema: 'saved-view-1', ok: true, op, id: input.id, ...data });
            if (op === 'open') return send(await openSession(source, input));
            const session = requireSession(req.headers.authorization?.replace(/^Bearer /, ''));
            const actor = session.actor;
            if (op === 'list') return send({ entries: (await catalog(actor, 'list', { tag: input.tag, name: input.name })).entries });
            if (op === 'get') {
                const document = await getDefinition(actor, resource, input.revision);
                await prepare(catalog, actor, document.expression);
                return send({ document });
            }
            if (op === 'heads') return send(delivered(session, await heads(session)));
            if (op === 'ack') {
                requireView(session.delivered.has(input.cursor) || session.acknowledged === input.cursor,
                    'Acknowledge a delivered batch', 400, 'bad-cursor');
                if (cursorOf(session, input.cursor).order > cursorOf(session, session.acknowledged).order) {
                    session.acknowledged = input.cursor;
                }
                return send({ cursor: session.acknowledged });
            }
            if (op === 'changes') {
                const batch = await changesSince(session, input.cursor ?? session.acknowledged);
                return send(delivered(session, input.inline ? await inlineReview(session, batch) : batch));
            }
            if (op === 'definition-delta') {
                requireView(isRevision(input.from) && isRevision(input.to), 'Compare two exact definition revisions');
                const from = await getDefinition(actor, resource, input.from), to = await getDefinition(actor, resource, input.to);
                await prepare(catalog, actor, from.expression);
                await prepare(catalog, actor, to.expression);
                return send({ from: from.revision, to: to.revision, definition: reviewPage(definitionDelta(from, to), input.next) });
            }
            if (op === 'watch') {
                requireView(isViewId(resource) && session.explicit.size < 32, 'Invalid watch');
                await getDefinition(actor, resource);
                session.explicit.add(resource);
                session.rewire?.();
                return send(await heads(session));
            }
            if (['publish', 'import-definition', 'withdraw', 'publish-example'].includes(op)) {
                const demo = op === 'publish-example';
                let document = input.document ?? input.package?.document;
                if (demo) {
                    requireView(demoIds.has(resource), 'Unknown worked-project publication');
                    const base = await getDefinition(actor, resource);
                    if (base.kind === 'model') {
                        const entries = { ...base.model.entries };
                        const narrow = base.expression.op !== 'range';
                        if (narrow) entries.projection = 'Project a vector onto an axis';
                        else delete entries.projection;
                        const full = scope('game/geometry.cpp', 'full');
                        const expression = narrow ? { ...full, op: 'range',
                            pin: source.files.get(full.path).revision, first: 5, last: 23 } : full;
                        document = { ...base, model: { ...base.model, entries }, expression };
                    } else {
                        document = { ...base, expression: base.expression.op === 'union' && base.expression.right.path === 'game/rendering.cpp' ?
                            base.expression.left : combine(base.expression, scope('game/rendering.cpp')) };
                    }
                }
                const withdraw = op === 'withdraw';
                const dependencies = input.package?.dependencies ?? [];
                const publisher = demo ? bootstrapActor : actor;
                // The catalog checks the publication; that it selects something in this source is the lab's to check.
                if (!withdraw && document?.expression) {
                    await evaluate(source, publisher, document.expression, undefined,
                        { mode, additions: new Map(dependencies.map((item) => [item.revision, item])) }, res);
                }
                const item = (await catalog(publisher, 'publish', { resource, expected: input.expected, dependencies,
                    ...(withdraw ? { withdraw } : { document }), readers: demo ? null : input.readers,
                    preserveParent: op === 'import-definition' })).document;
                published([resource, ...dependencies.map((entry) => entry.id)]);
                return send({ document: item });
            }
            if (op === 'export-definition') {
                const document = await getDefinition(actor, resource, input.revision);
                const dependencies = [...(await prepare(catalog, actor, document.expression)).dependencies.values()];
                return send({ package: { document, dependencies } });
            }
            if (['attach', 'append', 'patch', 'restore', 'policy'].includes(op)) {
                const generation = session.generation;
                let state = structuredClone(session.state);
                let copiedOrigin;
                if (op === 'attach' || op === 'append') {
                    const document = await getDefinition(actor, resource, input.revision);
                    requireView(document.kind === 'view', 'Select a saved view');
                    if (op === 'append' && input.base) {
                        requireView(!state.base && state.imports.length === 0 && state.copies.length === 0 && !state.local,
                            'The session already has a base selection', 409, 'conflict');
                        const file = source.files.get(input.base.path);
                        requireView(file && levels.has(input.base.level), 'Base file source is unavailable', 422, 'unresolved');
                        state.base = { ...scope(file.path, input.base.level), pin: file.revision };
                    }
                    if (op === 'append') {
                        requireView(input.as === 'copy' || input.as === 'reference', 'Append as copy or reference');
                        const before = await authorizedProjection(source, session, state, mode, res);
                        rememberPaths(state, before.spans);
                    }
                    if (op === 'append' && input.as === 'copy') {
                        const snapshot = await evaluate(source, actor, ref(document), undefined, { mode, bindings: state.models }, res);
                        const copy = { origin: { id: document.id, revision: document.revision }, spans: snapshot.spans };
                        if (!state.copies.some((entry) => digestOf(entry) === digestOf(copy))) state.copies.push(copy);
                        state.copies = normalizeCopies(source, state.copies);
                        copiedOrigin = ref(document);
                    } else {
                        const index = state.imports.findIndex((entry) => entry.id === resource);
                        if (index === -1) state.imports.push(ref(document));
                        else if (op === 'attach') state.imports[index] = ref(document);
                    }
                    requireView(state.imports.length <= 32, 'Too many view imports');
                } else if (op === 'patch') {
                    state.local = input.expression ?? null;
                    state.exclude = input.exclude ?? null;
                } else if (op === 'restore') {
                    const bookmark = input.bookmark;
                    requireView(bookmark?.format === 'canvas-bookmark-1' && bookmark.pin === source.pin,
                        'Bookmark source is unavailable', 422, 'unresolved');
                    requireView(Array.isArray(bookmark.imports) && bookmark.imports.length <= 32, 'Invalid bookmark');
                    const copies = normalizeCopies(source, bookmark.copies ?? []);
                    const fileOrder = bookmark.fileOrder ?? [];
                    const base = normalizeBase(source, bookmark.base);
                    requireView(Array.isArray(fileOrder) && fileOrder.length <= source.files.size &&
                        new Set(fileOrder).size === fileOrder.length && fileOrder.every((path) => source.files.has(path)),
                        'Invalid bookmark file order');
                    state = { imports: bookmark.imports, copies, base, fileOrder, local: bookmark.local, exclude: bookmark.exclude,
                        models: bookmark.models ?? {}, policies: {} };
                } else {
                    requireView(session.dependencies.has(resource) && ['review', 'auto'].includes(input.policy), 'Invalid update policy');
                    state.policies[resource] = input.policy;
                }
                const selection = await authorizedProjection(source, session, state, mode, res);
                rememberPaths(state, selection.spans);
                const dependencies = await importsOf(actor, state);
                if (copiedOrigin) await prepare(catalog, actor, copiedOrigin, undefined, state.models);
                requireView(generation === session.generation, 'Session changed; retry', 409, 'stale-review');
                install(session, state, dependencies);
                return send({ generation: session.generation, ...await heads(session) });
            }
            if (op === 'bookmark') {
                await importsOf(actor, session.state);
                const { imports, models, local, exclude, base, copies, fileOrder } = session.state;
                return send({ bookmark: { format: 'canvas-bookmark-1', pin: source.pin, imports, models, local, exclude,
                    ...(base && { base }), ...(copies.length && { copies }), ...(fileOrder.length && { fileOrder }) } });
            }
            if (op === 'preview' || op === 'accept') {
                requireView(op === 'preview' || isDigest(input.fingerprint), 'Acceptance requires the reviewed fingerprint');
                const result = await preview(source, session, input, res);
                if (op === 'accept') {
                    const latest = await getDefinition(actor, resource);
                    requireView(result.proposed && session.generation === result.generation && latest.revision === result.to,
                        'Request a fresh review', 409, 'stale-review');
                    install(session, result.proposed, result.dependencies);
                    delete result.proposed;
                    delete result.dependencies;
                    delete result.generation;
                }
                return send(result);
            }
            if (op === 'project-workspace') {
                const saved = session.state;
                const result = await authorizedProjection(source, session, saved, mode, res);
                const byPath = new Map();
                for (const span of result.spans) {
                    const file = source.files.get(span.path);
                    requireView(file && span.mount === file.mount && span.revision === file.revision,
                        'Workspace source pin is unavailable', 422, 'unresolved');
                    if (!byPath.has(span.path)) byPath.set(span.path, []);
                    byPath.get(span.path).push(span);
                }
                const order = [...new Set([...saved.fileOrder, ...byPath.keys()])].filter((path) => byPath.has(path));
                const others = input.otherActions ?? [];
                requireView(Array.isArray(others) && others.length <= source.files.size, 'Invalid workspace folding actions');
                const actions = new Map([[input.path, { requests: input.requests, requestOrders: input.requestOrders }]]);
                for (const item of others) {
                    requireView(item && source.files.has(item.path) && !actions.has(item.path), 'Invalid workspace action file');
                    actions.set(item.path, { requests: item.requests, requestOrders: item.requestOrders });
                }
                const documents = order.map((path) => ({ path, text: source.files.get(path).text, level: 'line',
                    selection: byPath.get(path), ...actions.get(path), autoExpandBodyLines: input.autoExpandBodyLines }));
                const rendered = await modeCall(mode, 'fold_json', { documents, budget: input.budget,
                    textFormat: input.textFormat, lineNumbers: input.lineNumbers }, res);
                requireView(saved === session.state, 'Session changed; refresh again', 409, 'stale-review');
                await importsOf(actor, saved);
                return send(rendered);
            }
            if (op === 'project') {
                const saved = session.state;
                const result = await authorizedProjection(source, session, saved, mode, res);
                const file = source.files.get(input.path);
                const selection = result.spans.filter((span) => span.path === input.path);
                if (!file || !selection.length) return send({ path: input.path, rendered: '', rows: [] });
                const rendered = await modeCall(mode, 'fold_json', { path: file.path, text: file.text,
                    level: 'line', selection, requests: input.requests, budget: input.budget, textFormat: input.textFormat, lineNumbers: input.lineNumbers,
                    autoExpandBodyLines: input.autoExpandBodyLines, budgetAudit: input.budgetAudit }, res);
                requireView(saved === session.state, 'Session changed; refresh again', 409, 'stale-review');
                await importsOf(actor, saved);
                return send(rendered);
            }
            if (op === 'evaluate' || op === 'refresh') {
                const follow = op === 'refresh' ? await advanceAutomatically(source, session, mode, res) : {};
                const chosen = session.state;
                const expression = input.expression ?? expressionOf(chosen);
                const result = await evaluate(source, actor, expression, input.baseline, { mode, domain: input.domain, bindings: chosen.models }, res);
                if (chosen !== session.state) throw new CatalogError(409, 'stale-review', 'Session changed; refresh again');
                return send({ ...result, dependencies: result.dependencies.map(({ id, revision, kind }) => ({ id, revision, kind })), ...follow });
            }
            throw new CatalogError(400, 'unknown-op', 'Unknown saved-view operation');
        } catch (error) { requestError(res, input?.op, input?.id, error); }
    };
}
