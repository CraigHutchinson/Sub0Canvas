import { createHash, randomBytes, randomUUID, createHmac } from 'node:crypto';
import { mkdir, open, link, unlink, readFile } from 'node:fs/promises';
import { join } from 'node:path';

export class CatalogError extends Error {
    constructor(status, code, message) {
        super(message);
        this.status = status;
        this.code = code;
    }
}

export function requireView(condition, message, status = 400, code = 'bad-request') {
    if (!condition) throw new CatalogError(status, code, message);
}

function stable(value) {
    if (Array.isArray(value)) return value.map(stable);
    if (value && typeof value === 'object') {
        return Object.fromEntries(Object.keys(value).sort().map((key) => [key, stable(value[key])]));
    }
    return value;
}

export const revisionOf = (value) => createHash('sha256').update(JSON.stringify(stable(value))).digest('hex');
export const isViewId = (value) => typeof value === 'string' && /^[a-z0-9][a-z0-9_-]{0,79}$/.test(value);
export const isRevision = (value) => typeof value === 'string' && /^[0-9a-f]{64}$/.test(value);

const modelTypes = new Map([
    ['geometry-index', {
        valid(model) {
            return model.entries && typeof model.entries === 'object' && !Array.isArray(model.entries) &&
                Object.entries(model.entries).length <= 128 &&
                Object.entries(model.entries).every(([key, value]) => isViewId(key) && typeof value === 'string' && value.length <= 256);
        },
        diff(before, after) {
            const old = before?.entries ?? {}, next = after.entries;
            const value = (entries, key) => Object.hasOwn(entries, key) ? entries[key] : null;
            return [...new Set([...Object.keys(old), ...Object.keys(next)])].sort()
                .filter((key) => value(old, key) !== value(next, key))
                .map((key) => ({ field: 'model-entry', key, before: value(old, key), after: value(next, key) }));
        },
    }],
]);

export function compareModel(before, after) {
    return modelTypes.get(after?.type)?.diff?.(before?.type === after.type ? before : null, after) ?? [];
}

export function definition(input, parent) {
    requireView(input && input.format === 'canvas-view-1' && isViewId(input.id), 'Expected a canvas-view-1 definition and ID');
    requireView(['view', 'model'].includes(input.kind), 'Expected a view or a registered model');
    requireView(typeof input.name === 'string' && input.name.trim() && input.name.length <= 128, 'Invalid name');
    requireView(Array.isArray(input.tags) && input.tags.length <= 32 && input.tags.every(isViewId), 'Invalid tags');
    requireView(input.expression && typeof input.expression === 'object', 'Expected a selection expression');
    const model = input.kind === 'model' ? input.model : undefined;
    if (input.kind === 'model') {
        requireView(modelTypes.get(model?.type)?.valid(model), 'Expected a registered view input model');
    }
    const result = { format: input.format, id: input.id, kind: input.kind, parent, name: input.name.trim(),
        tags: [...new Set(input.tags)].sort(), expression: input.expression, ...(model && { model }) };
    requireView(JSON.stringify(result).length <= 24 * 1024, 'Definition exceeds its size limit', 413, 'too-large');
    return { ...result, revision: revisionOf(result) };
}

export const unavailable = () => new CatalogError(404, 'not-found', 'The resource is unavailable');

async function writePublication(directory, event) {
    const tmp = join(directory, randomUUID() + '.pending');
    try {
        const file = await open(tmp, 'wx', 0o600);
        try { await file.writeFile(JSON.stringify(event)); await file.sync(); }
        finally { await file.close(); }
        // A second writer can never replace an already committed publication.
        await link(tmp, join(directory, event.lamport + '.json'));
    } finally {
        await unlink(tmp).catch((error) => { if (error.code !== 'ENOENT') throw error; });
    }
}

export class ViewCatalog {
    #records = new Map();
    #heads = new Map();
    #events = [];
    #queue = Promise.resolve();
    #secret = randomBytes(32);
    #listeners = new Map();
    #changes = new Map();

    constructor(directory, replaySize = 128) {
        this.directory = directory;
        this.replaySize = replaySize;
    }

    async load() {
        await mkdir(this.directory, { recursive: true, mode: 0o700 });
        for (;;) {
            const next = this.#events.length + 1;
            let raw;
            try { raw = await readFile(join(this.directory, next + '.json'), 'utf8'); }
            catch (error) { if (error.code === 'ENOENT') return; throw error; }
            const event = JSON.parse(raw);
            if (event.lamport !== next || event.kind !== 'view.catalog@1' || event.writer?.writer !== 'local')
                throw new Error('Invalid saved-view catalog publication');
            this.#apply(event);
        }
    }

    #apply(event) {
        const { subject, payload, lamport } = event;
        for (const item of payload.definitions ?? []) this.#records.set(item.revision, item);
        this.#heads.set(subject, { revision: payload.revision, readers: payload.readers, owner: payload.owner });
        this.#events.push(event);
        if (!this.#changes.has(subject)) this.#changes.set(subject, []);
        this.#changes.get(subject).push(lamport);
        const listeners = new Set(this.#listeners.get(subject) ?? []);
        for (const linked of payload.linked ?? []) {
            this.#heads.set(linked.id, { revision: linked.revision, readers: payload.readers, owner: payload.owner });
            this.#changes.set(linked.id, [lamport]);
            for (const notify of this.#listeners.get(linked.id) ?? []) listeners.add(notify);
        }
        for (const notify of listeners) notify();
    }

    canRead(id, actor) {
        const head = this.#heads.get(id);
        return head && (head.owner === actor || head.readers === null || head.readers.includes(actor));
    }

    get(id, revision, actor) {
        if (!this.canRead(id, actor)) throw unavailable();
        const head = this.#heads.get(id);
        const found = this.#records.get(revision ?? head.revision);
        if (!found || found.id !== id || head.revision === null) throw unavailable();
        return found;
    }

    list(actor, query = {}) {
        const out = [];
        for (const id of this.#heads.keys()) {
            if (!this.canRead(id, actor) || this.#heads.get(id).revision === null) continue;
            const { revision, kind, name, tags } = this.get(id, null, actor);
            if ((query.tag && !tags.includes(query.tag)) || (query.name && !name.toLowerCase().includes(query.name.toLowerCase()))) continue;
            out.push({ id, revision, kind, name, tags });
        }
        return out.sort((a, b) => a.id.localeCompare(b.id));
    }

    publish(actor, input, validate, { seed = false } = {}) {
        const result = this.#queue.then(async () => {
            const previous = this.#heads.get(input.id);
            const head = previous?.revision ?? null;
            if (seed && previous) return this.#records.get(head);
            if (previous && previous.owner !== actor) throw unavailable();
            requireView(input.expected === head, 'Published head changed; refresh before publishing', 409, 'stale-head');
            requireView(this.#events.length < 2048, 'Local registry capacity reached', 413, 'too-large');
            const readers = input.readers === undefined ? previous?.readers ?? null : input.readers;
            requireView(readers === null || (Array.isArray(readers) && readers.length <= 32 && readers.every(isViewId)), 'Invalid readers');
            const item = input.withdraw ? null : definition(input.document, input.preserveParent ? input.document.parent : head);
            requireView(item || previous, 'Cannot withdraw an unknown resource');
            requireView(!item || item.id === input.id, 'Definition ID differs from the publication');
            const additions = new Map();
            const linked = new Map();
            if (item) {
                for (const imported of input.dependencies ?? []) {
                    requireView(additions.size < 64 && isRevision(imported.revision), 'Invalid dependency package');
                    const checked = definition(imported, imported.parent);
                    requireView(checked.revision === imported.revision, 'Definition digest mismatch');
                    requireView(checked.id !== item.id, 'An import cannot install its own history as dependencies');
                    if (this.#heads.has(checked.id)) {
                        requireView(this.canRead(checked.id, actor), 'A package dependency is unavailable', 404, 'not-found');
                        this.get(checked.id, checked.revision, actor);
                    } else {
                        requireView(!linked.has(checked.id) || linked.get(checked.id).revision === checked.revision,
                            'Register multiple revisions of a dependency before importing this package');
                        linked.set(checked.id, checked);
                    }
                    additions.set(checked.revision, checked);
                }
                if (input.preserveParent) requireView(item.revision === input.document.revision, 'Definition digest mismatch');
                const used = await validate(item, additions);
                requireView(!used || [...additions.keys()].every((revision) => used.has(revision)), 'Package contains unrelated definitions');
            }
            const event = { kind: 'view.catalog@1', writer: { namespace: 'view-catalog', writer: 'local' },
                lamport: this.#events.length + 1, subject: input.id, time: new Date().toISOString(),
                payload: { previous: head, revision: item?.revision ?? null, owner: actor, readers,
                    resource: item?.kind ?? this.#records.get(head)?.kind,
                    linked: [...linked.values()].map(({ id, revision, kind }) => ({ id, revision, resource: kind })), definitions: item ? [...additions.values(), item] : [] } };
            try { await writePublication(this.directory, event); }
            catch (error) {
                if (error.code !== 'EEXIST') throw error;
                await this.load();
                throw new CatalogError(409, 'stale-head', 'Another provider published; refresh before retrying');
            }
            this.#apply(event);
            return item;
        });
        this.#queue = result.catch(() => {});
        return result;
    }

    token(session, position = this.#events.length) {
        // Opaque to the client. Use a per-session token key and mask the dense sequence to avoid exposing other publishers' counts.
        const nonce = randomBytes(16).toString('hex');
        const mask = createHmac('sha256', this.#secret).update(session + nonce).digest().readUInt32BE();
        const data = nonce + '.' + ((position ^ mask) >>> 0).toString(16);
        return data + '.' + createHmac('sha256', this.#secret).update(session + data).digest('hex');
    }

    cursorPosition(session, after) {
        const [nonce, encoded, signature, ...rest] = String(after).split('.');
        const data = nonce + '.' + encoded;
        requireView(rest.length === 0 && /^[a-f0-9]{32}$/.test(nonce) && /^[a-f0-9]{1,8}$/.test(encoded) &&
            signature === createHmac('sha256', this.#secret).update(session + data).digest('hex'),
        'Subscription cursor is no longer available', 410, 'gone');
        const mask = createHmac('sha256', this.#secret).update(session + nonce).digest().readUInt32BE();
        return ((parseInt(encoded, 16) ^ mask) >>> 0);
    }

    changes(session, actor, ids, after, known = new Set()) {
        const first = this.cursorPosition(session, after);
        const latest = this.#events.length;
        requireView(first >= Math.max(0, latest - this.replaySize) && first <= latest, 'Replay window expired', 410, 'gone');

        const entries = [];
        let coalesced = false;
        for (const id of ids) {
            const history = this.#changes.get(id) ?? [];
            if (!history.length || history.at(-1) <= first) continue;
            if (!this.canRead(id, actor)) {
                if (known.has(id)) entries.push({ id, unavailable: true });
                continue;
            }
            const event = this.#events[history.at(-1) - 1];
            const { revision, previous, resource } = event.subject === id ? event.payload :
                event.payload.linked.find((entry) => entry.id === id);
            const skipped = history.length > 1 && history.at(-2) > first;
            coalesced ||= skipped;
            entries.push({ id, resource, revision, ...(skipped || !previous ? {} : { previous }),
                publication: revisionOf([id, event.lamport]), ...(skipped && { coalesced: true }) });
        }
        return { entries, coalesced, cursor: this.token(session, latest) };
    }

    watch(ids, notify) {
        for (const id of ids) {
            if (!this.#listeners.has(id)) this.#listeners.set(id, new Set());
            this.#listeners.get(id).add(notify);
        }
        return () => {
            for (const id of ids) {
                const listeners = this.#listeners.get(id);
                listeners.delete(notify);
                if (!listeners.size) this.#listeners.delete(id);
            }
        };
    }
}
