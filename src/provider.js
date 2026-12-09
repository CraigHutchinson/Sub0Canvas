'use strict';

const liveTextPhases = new Set(['waiting', 'thinking', 'answering', 'ended']);
const maxFeedReads = 4;

function emptyLiveText(ref) {
    return {
        ...ref, phase: 'waiting', thinking: { next: 0, chunks: [] }, answer: { next: 0, chunks: [] },
    };
}

function appendLiveText(channel, page, encoder) {
    if (page === undefined) return channel;
    const { offset, text, cut } = page;
    const omitted = offset - channel.next;
    if (!Number.isSafeInteger(offset) || typeof text !== 'string' || omitted < 0
        || (omitted > 0 ? cut !== true : cut === true)) {
        throw new Error('Invalid live text offset or cut.');
    }
    if (!text && !omitted) return channel;
    const next = offset + encoder.encode(text).byteLength;
    if (!Number.isSafeInteger(next)) throw new Error('Live text exceeded the supported byte offset.');
    const chunk = omitted ? { offset, omitted, text } : { offset, text };
    return { next, chunks: [...channel.chunks, chunk] };
}

function hiddenFeed(error) {
    return ['not-found', 'forbidden'].includes(error?.code) || [401, 403, 404].includes(error?.status);
}

/** Whether a source answered that what was read may not be read now: refused, or a snapshot it no longer serves. A lost connection is not one. */
function isRefusal(error) {
    return hiddenFeed(error) || error?.field === 'pin' || (error?.code === 'gone' && error.field === 'sequence');
}

async function readLiveText(provider, stream, signal) {
    if (stream.complete) return stream;
    try {
        const reply = await provider.live({
            key: stream.key, offsets: { thinking: stream.thinking.next, answer: stream.answer.next }, signal,
        });
        if (signal.aborted) return stream;
        if (reply.key !== stream.key) throw new Error('Live text response has a different key.');
        const { phase } = reply;
        const record = reply.record ?? stream.record;
        const usage = reply.usage ?? stream.usage;
        if (!liveTextPhases.has(phase) || (stream.phase === 'ended' && phase !== 'ended')) {
            throw new Error('Invalid live text phase.');
        }
        if (record !== undefined && (phase !== 'ended' || record.key !== stream.key
            || typeof record.document !== 'string' || !record.document || typeof record.layer !== 'string' || !record.layer
            || (stream.record && (stream.record.document !== record.document || stream.record.layer !== record.layer)))) {
            throw new Error('Live text record does not match the stream.');
        }

        if (usage && (!Number.isSafeInteger(usage.used) || usage.used < 0 || !Number.isSafeInteger(usage.limit) || usage.limit < 0)) {
            throw new Error('Invalid live text usage.');
        }
        if (reply.more !== undefined && typeof reply.more !== 'boolean') throw new Error('Invalid live text completion.');
        const encoder = new TextEncoder();
        const thinking = appendLiveText(stream.thinking, reply.thinking, encoder);
        const answer = appendLiveText(stream.answer, reply.answer, encoder);
        const complete = phase === 'ended' && !!record && reply.more !== true;
        const confirmedRecord = stream.record ?? record;
        const confirmedUsage = usage?.used === stream.usage?.used && usage?.limit === stream.usage?.limit ? stream.usage : usage;
        if (!stream.error && phase === stream.phase && confirmedRecord === stream.record && confirmedUsage === stream.usage
            && complete === stream.complete && thinking === stream.thinking && answer === stream.answer) return stream;
        return { ...stream, thinking, answer, phase, record: confirmedRecord, usage: confirmedUsage, complete, error: undefined };
    } catch (error) {
        if (signal.aborted) return stream;
        // Authorization can change between the manifest and a feed read.
        const source = hiddenFeed(error) ? emptyLiveText({
            key: stream.key, kind: stream.kind, label: stream.label,
        }) : stream;
        return { ...source, error: error?.message ?? String(error) };
    }
}

async function readTranscriptPage(provider, key, previous, signal) {
    const base = previous ?? emptyLiveText({ key });
    const reply = await provider.transcript({
        key, offsets: { thinking: base.thinking.next, answer: base.answer.next }, signal,
    });
    if (reply.key !== key || typeof reply.title !== 'string' || typeof reply.version !== 'string' || !reply.version
        || (reply.more !== undefined && typeof reply.more !== 'boolean') || reply.thinking?.cut || reply.answer?.cut) {
        throw new Error('Invalid saved transcript response.');
    }
    if (base.version && base.version !== reply.version) throw new Error('Saved transcript changed. Reopen it to read the new version.');
    const encoder = new TextEncoder();
    return {
        key, title: reply.title, version: reply.version, more: reply.more === true,
        thinking: appendLiveText(base.thinking, reply.thinking, encoder),
        answer: appendLiveText(base.answer, reply.answer, encoder),
    };
}

function createReplayTranscriptProvider(records = [], bodies = {}) {
    const id = /^[0-9a-f]{40}$/;
    if (!Array.isArray(records) || !bodies || typeof bodies !== 'object' || Array.isArray(bodies)
        || !Object.entries(bodies).every(([key, value]) => id.test(key) && typeof value === 'string')) {
        throw new Error('Invalid saved transcript data in the replay file.');
    }
    const index = new Map();
    for (const item of records) {
        if (typeof item?.key !== 'string' || !item.key || index.has(item.key) || typeof item.title !== 'string'
            || typeof item.version !== 'string' || !item.version || (item.unavailable !== undefined && typeof item.unavailable !== 'boolean')
            || ![item.thinkingTextId, item.answerTextId].every((body) => body === undefined || (typeof body === 'string' && id.test(body)))
            || (!item.unavailable && !item.thinkingTextId && !item.answerTextId)) {
            throw new Error('Invalid transcript reference in the replay file.');
        }
        index.set(item.key, item);
    }
    let active;
    const encoded = new Map();
    const encoder = new TextEncoder();
    // Keep the BOM as content so the returned text takes the same number of bytes.
    const decoder = new TextDecoder('utf-8', { fatal: true, ignoreBOM: true });
    const maxPageBytes = 64 * 1024;

    function channel(body, offset) {
        if (body === undefined) {
            if (offset !== 0) throw new Error('Offset is beyond the saved transcript channel.');
            return undefined;
        }
        if (!Object.hasOwn(bodies, body)) throw new Error('Saved text unavailable in this replay file.');
        if (!encoded.has(body)) encoded.set(body, encoder.encode(bodies[body]));
        const bytes = encoded.get(body);
        const continuation = (index) => (bytes[index] & 0xc0) === 0x80;
        if (!Number.isSafeInteger(offset) || offset < 0 || offset > bytes.length || continuation(offset))
            throw new Error('Offset does not name a saved transcript character boundary.');
        let end = Math.min(bytes.length, offset + maxPageBytes);
        while (end < bytes.length && continuation(end)) --end;
        return { offset, text: decoder.decode(bytes.subarray(offset, end)), more: end < bytes.length };
    }

    return {
        records: [...index.values()].map(({ key, title }) => ({ key, title })),
        async transcript({ key, offsets }) {
            const item = index.get(key);
            if (!item) throw new Error('Saved transcript unavailable in this replay file.');
            if (item.unavailable) throw new Error('Saved text unavailable in this replay file.');
            const reply = { key, title: item.title, version: item.version };
            if (!offsets) return reply;
            if (active !== key) {
                active = key;
                encoded.clear();
            }
            const thinking = channel(item.thinkingTextId, offsets.thinking ?? 0);
            const answer = channel(item.answerTextId, offsets.answer ?? 0);
            return { ...reply, thinking, answer, more: Boolean(thinking?.more || answer?.more) };
        },
    };
}

// The provider owns authorization and the Fabric frontier. The viewer treats both the frontier and
// page tokens as receipts. Snapshot sequences are version tokens independent of a document's turn.
function validateLayerCut(candidate) {
    if (candidate === null) return null;
    const { document, sequence, version, layers } = candidate;
    if (typeof document !== 'string' || typeof sequence !== 'string' || typeof version !== 'string' || !version ||
        !layers || typeof layers !== 'object' || Array.isArray(layers) ||
        !Object.values(layers).every((items) => Array.isArray(items) && items.every((item) => item && typeof item.id === 'string' &&
            Array.isArray(item.anchors) && item.anchors.every((anchor) => anchor && typeof anchor === 'object'))))
        throw new Error('Invalid provider layer cut.');
    return candidate;
}

function createProviderReader(provider, { commit, updateFeeds = () => {}, pin }) {
    const lifetime = new AbortController();
    const { signal } = lifetime;
    let frontier = '{"format":"frontier-1","writers":[]}';
    let documents = null;
    let previousPosition;
    let layerCut;
    let layerProblem;
    let pinnedPublication;
    let hasExtensions = false;
    let pending;
    let feeds = [];

    function snapshotRefs(refs) {
        const result = new Map();
        for (const { id, sequence } of refs) {
            if (typeof id !== 'string' || !id || !(typeof sequence === 'string' && sequence || Number.isSafeInteger(sequence))
                || result.has(id)) throw new Error('Invalid provider snapshot reference.');
            result.set(id, sequence);
        }
        return result;
    }

    function receipt(value) {
        let decoded;
        try { if (typeof value === 'string') decoded = JSON.parse(value); }
        catch { /* Fall through to the missing receipt error. */ }
        if (decoded?.format !== 'frontier-1' || !Array.isArray(decoded.writers)) {
            throw new Error('Provider changes did not return a completed frontier.');
        }
        return value;
    }

    async function changeCut(from, layerVersion) {
        for (let attempt = 0; ; ++attempt) {
            let cursor = null;
            const tokens = new Set();
            const events = [];
            try {
                do {
                    const page = await provider.changes({ frontier: from, cursor, signal, ...(layerVersion ? { layerVersion } : {}) });
                    if (signal.aborted) return null;
                    for (const event of page.entries) events.push(event);
                    if (page.next === null) {
                        return { events, frontier: receipt(page.frontier), documents: page.documents, feeds: page.feeds, extensions: page.extensions,
                            pin: page.pin, at: page.at, layerCut: page.layerCut, layerProblem: page.layerProblem };
                    }
                    if (typeof page.next !== 'string' || !page.next || tokens.has(page.next)) {
                        throw new Error('Invalid provider continuation.');
                    }
                    tokens.add(page.next);
                    cursor = page.next;
                } while (cursor);
            } catch (error) {
                // The server rotated its cut while this page was in flight. Retry with the
                // original frontier and discard every event from the incomplete attempt.
                if (attempt || !cursor || error.code !== 'gone' || error.field !== 'cursor') throw error;
            }
        }
    }

    async function manifestCut() {
        const manifest = await provider.manifest({ signal, ...(pin ? { pin } : {}) });
        if (signal.aborted) return null;
        if (!Array.isArray(manifest.documents)) throw new Error('Provider manifest is missing documents.');
        if (pin && manifest.pin !== pin) throw new Error('The provider did not open the requested pin.');
        return {
            documents: manifest.documents, feeds: manifest.feeds ?? [], pin: manifest.pin, extensions: manifest.extensions,
            layerCut: manifest.layerCut, layerProblem: manifest.layerProblem,
            frontier: manifest.frontier === undefined ? undefined : receipt(manifest.frontier),
        };
    }

    function publishFeeds(next) {
        if (next.length === feeds.length && next.every((feed, index) => feed === feeds[index])) return;
        feeds = next;
        updateFeeds(next);
    }

    function reconcileFeeds(refs, reset) {
        const known = new Map(reset ? [] : feeds.map((feed) => [feed.key, feed]));
        const keys = new Set();
        const next = [];
        for (const ref of refs) {
            if (ref?.kind !== 'text@1') continue;
            const { key, label } = ref;
            if (!provider.live || typeof key !== 'string' || !key || typeof label !== 'string' || !label || keys.has(key)) {
                throw new Error('Invalid provider text feed declaration.');
            }
            keys.add(key);
            const previous = known.get(key);
            next.push(previous && previous.label === label ? previous : previous ? { ...previous, label } : emptyLiveText({ key, label, kind: ref.kind }));
        }
        publishFeeds(next);
    }

    async function fetchDocument(id, sequence) {
        const files = await provider.document({ id, sequence, signal });
        if (signal.aborted) return undefined;
        if (!Array.isArray(files) || files.some((file) => typeof file?.path !== 'string' || typeof file.text !== 'string'))
            throw new Error('Invalid snapshot entries from the provider.');
        return files;
    }

    async function readDocument(id, sequence) {
        const snapshot = documents?.get(id);
        if (!snapshot || signal.aborted) return undefined;
        if (snapshot.sequence === sequence) return snapshot.files;
        return fetchDocument(id, sequence);
    }

    async function read() {
        let manifest = documents ? null : await manifestCut();
        if (signal.aborted) return;
        const from = manifest?.frontier ?? frontier;
        let changes = { events: [], frontier: from };
        let reset = false;
        if (provider.changes) {
            try { changes = await changeCut(from, manifest ? manifest.layerCut?.version : layerCut?.version); }
            catch (error) {
                if (error.code !== 'gone' || error.field !== 'frontier') throw error;
                manifest = await manifestCut();
                if (signal.aborted) return;
                if (!manifest.frontier) throw error;
                changes = await changeCut(manifest.frontier, manifest.layerCut?.version);
                reset = true;
            }
        }
        if (signal.aborted) return;
        const refs = changes.documents ?? manifest?.documents;
        const feedRefs = changes.feeds ?? manifest?.feeds;
        // A replacement manifest is authoritative, including when its extension set is empty.
        let extensions = changes.extensions;
        if (extensions === undefined && manifest) {
            extensions = manifest.extensions;
            if (extensions === undefined && hasExtensions) extensions = [];
        }
        if (feedRefs !== undefined) reconcileFeeds(feedRefs, reset);

        let next = documents;
        let entries;
        if (refs !== undefined) {
            next = new Map();
            const wanted = snapshotRefs(refs);
            for (const [id, sequence] of wanted) {
                let snapshot = reset ? undefined : documents?.get(id);
                if (snapshot?.sequence !== sequence) {
                    const files = await fetchDocument(id, sequence);
                    if (files === undefined) return;
                    snapshot = { sequence, files };
                }
                next.set(id, snapshot);
            }
            const changed = reset || !documents || next.size !== documents.size || [...next].some(([id, snapshot]) => documents.get(id) !== snapshot);
            if (changed) {
                entries = [];
                const paths = new Set();
                for (const { files } of next.values()) {
                    for (const file of files) {
                        if (paths.has(file.path)) throw new Error('Provider documents share a snapshot path.');
                        paths.add(file.path);
                        entries.push(file);
                    }
                }
            }
        }
        const layerReply = changes.layerCut === undefined ? manifest : changes;
        const validatedCut = layerReply ? validateLayerCut(layerReply.layerCut ?? null) : layerCut;
        const sameLayerCut = validatedCut?.version === layerCut?.version && validatedCut?.document === layerCut?.document &&
            validatedCut?.sequence === layerCut?.sequence;
        const nextLayers = validatedCut && next?.get(validatedCut.document)?.sequence === validatedCut.sequence
            ? sameLayerCut ? layerCut : validatedCut : null;
        const problem = layerReply ? layerReply.layerProblem : layerProblem;
        const nextLayerProblem = typeof problem === 'string' ? problem : '';
        const layersChanged = nextLayers !== (layerCut ?? null) || nextLayerProblem !== (layerProblem ?? '');
        const position = changes.at === undefined ? undefined : JSON.stringify(changes.at);
        // The pin names the cut shown. Completed changes say what it is now; ones that carry the documents and no pin say that there is none.
        const publication = changes.pin ?? (manifest ? manifest.pin : changes.documents === undefined ? pinnedPublication : undefined);
        if (entries !== undefined || layersChanged || extensions !== undefined || changes.events.length || changes.frontier !== frontier || position !== previousPosition) {
            commit({
                entries, events: changes.events, frontier: changes.frontier,
                ...(layersChanged ? { layerCut: nextLayers, layerProblem: nextLayerProblem } : {}),
                ...(publication ? { pin: publication } : {}),
                ...(extensions === undefined ? {} : { extensions }),
            });
        }
        if (extensions !== undefined) hasExtensions = Array.isArray(extensions) && extensions.length > 0;
        pinnedPublication = publication;
        previousPosition = position;
        documents = next;
        layerCut = nextLayers;
        layerProblem = nextLayerProblem;
        frontier = changes.frontier;

        if (feeds.some((feed) => !feed.complete)) {
            const updated = [];
            // Leave queue capacity for changes and activity while several calls stream at once.
            for (let i = 0; i < feeds.length; i += maxFeedReads) {
                const batch = feeds.slice(i, i + maxFeedReads);
                updated.push(...await Promise.all(batch.map((feed) => readLiveText(provider, feed, signal))));
                if (signal.aborted) return;
            }
            publishFeeds(updated);
        }
    }

    function refresh() {
        if (signal.aborted) return Promise.resolve();
        pending ??= read().catch((error) => {
            if (signal.aborted) return;
            if (isRefusal(error)) {
                documents = null;
                publishFeeds([]);
                if (layerCut) {
                    layerCut = null;
                    layerProblem = '';
                    commit({ events: [], frontier, pin: pinnedPublication, layerCut, layerProblem });
                }
            }
            throw error;
        }).finally(() => { pending = undefined; });
        return pending;
    }

    return {
        refresh, readDocument, hasDocument: (id) => documents?.has(id) === true, close: () => lifetime.abort(),
    };
}

// The same source read at one pinned cut (docs/QUERY.md, "Pins"): every read of it carries the pin. A growing text is no part of a cut.
function pinnedProvider(provider, pin) {
    const at = {};
    for (const op of ['manifest', 'document', 'changes', 'state', 'transcript'])
        if (provider[op]) at[op] = (options) => provider[op]({ ...options, pin });
    return at;
}

// A host supplies the endpoint and schema. Operations share Fabric's request envelope.
// A frontier crosses this binding as serialized JSON so 64-bit Lamport values stay exact.
// `members` go in every request: what a server needs to find the source (`{source: 'live'}` for the local server's `/rpc`).
function createHttpProvider(url, { schema, members, fetch: request = globalThis.fetch } = {}) {
    if (typeof schema !== 'string' || !schema) throw new Error('The HTTP provider needs a protocol schema.');
    let nextId = 0;
    async function call(op, { signal, ...params } = {}) {
        const id = String(++nextId);
        const response = await request(url, {
            method: 'POST',
            mode: 'same-origin',
            credentials: 'same-origin',
            redirect: 'error',
            headers: { 'content-type': 'application/json' },
            body: JSON.stringify({ ...params, ...members, schema, op, id }),
            signal,
        });
        let reply;
        try { reply = await response.json(); }
        catch { throw Object.assign(new Error(`Provider HTTP ${response.status} returned no JSON response.`), { status: response.status }); }
        if (reply?.schema !== schema || reply.id !== id || reply.op !== op) {
            // A server may refuse before it reads the request (its guard): the status still says so.
            if (!response.ok) throw Object.assign(new Error(reply?.error?.message ?? `Provider HTTP ${response.status}.`), { status: response.status });
            throw new Error('Provider response does not match the request.');
        }
        if (reply.ok === false && reply.error && typeof reply.error.message === 'string') {
            const { code, field, message } = reply.error;
            throw Object.assign(new Error(message), { code, field, status: response.status });
        }
        if (!response.ok || reply.ok !== true || !reply.at || typeof reply.at !== 'object') {
            throw new Error(`Invalid provider response (HTTP ${response.status}).`);
        }
        return reply;
    }

    return {
        manifest: (options) => call('manifest', options),
        document: async (options) => {
            const { id, ...rest } = options;
            const reply = await call('document', { ...rest, document: id });
            if (reply.document !== options.id || reply.sequence !== options.sequence) throw new Error('Provider returned a different snapshot.');
            return reply.entries;
        },
        changes: (options) => call('changes', options),
        state: (options) => call('state', options),
        live: (options) => call('live', options),
        transcript: (options) => call('transcript', options),
    };
}

// ---- a pinned repository, read on demand (docs/QUERY.md section 10) ------------------------------------------------------------------------------
// The functions a repository source supplies: docs/clean/provider-seam/spec.md section 5.

// What the shell reads of one: every page of a folder or a file, and each text once by its content id. A working tree may change while a file is read:
// a reply that names another content id starts the file again, so a text and its blocks are always of one version.
const maxFileReads = 3;

function createRepositoryReader(source, { signal } = {}) {
    const texts = new Map();
    // A later page that the file no longer reaches: it is shorter, or a character now spans the offset.
    const outgrown = (error) => error.code === 'bad-cursor' || (error.code === 'bad-request' && error.field === 'offset');
    /** Every page of `op` on `path`, or null when the blocks changed under it: a page of another text than `textId`, or none where one was. */
    async function pages(op, path, textId) {
        const entries = [];
        let first, cursor;
        do {
            let reply;
            try { reply = await source[op]({ path, signal, ...(cursor === undefined ? {} : { cursor }) }); }
            catch (error) {
                if (op === 'blocks' && cursor !== undefined && outgrown(error)) return null;
                throw error;
            }
            if (textId !== undefined && reply.textId !== undefined && reply.textId !== textId) return null;
            first ??= reply;
            entries.push(...reply.entries);
            cursor = reply.next ?? undefined;
        } while (cursor !== undefined);
        return { ...first, entries };
    }
    /** The text of `path`, or null when the file changed between its pages. */
    async function content(path, textId) {
        if (textId !== undefined && texts.has(textId)) return texts.get(textId);
        const reply = await source.file({ path, signal });
        // `textId` is the id of what was read: a working tree's file may have changed since it was listed.
        const id = reply.textId ?? textId;
        let text = reply.text ?? '';
        for (let offset = reply.next; offset !== undefined && offset !== null;) {
            let more;
            try { more = await source.file({ path, offset, signal }); }
            catch (error) {
                if (outgrown(error)) return null;
                throw error;
            }
            if (more.textId !== undefined && more.textId !== id) return null;
            text += more.text;
            offset = more.next;
        }
        const read = { text, textId: id, binary: Boolean(reply.binary), oversized: Boolean(reply.oversized) };
        if (id !== undefined) texts.set(id, read);
        return read;
    }
    // The tree and a file being opened below it may ask for one folder at once.
    const listing = new Map();
    return {
        folder(path) {
            if (!listing.has(path)) listing.set(path, pages('tree', path).then((reply) => reply.entries).finally(() => listing.delete(path)));
            return listing.get(path);
        },
        async file(path, textId) {
            for (let attempt = 0; attempt < maxFileReads; ++attempt) {
                const read = await content(path, attempt ? undefined : textId);
                if (!read) continue;
                const list = read.binary || read.oversized ? { entries: [] } : await pages('blocks', path, read.textId);
                if (list) return { ...read, language: list.language, support: list.support, blocks: list.entries };
            }
            throw new Error(`${path} kept changing while it was read.`);
        },
    };
}

// The repository source over the local server (`POST /rpc`, docs/QUERY.md section 10): a session of its own holding one view pinned at a commit. The
// server closes what is used least when many are open, so a request that finds its session or view gone opens them again at the same commit.
// `onExchange` hears each exchange's times and size, for the walk benchmark (tools/k0/git-walk.mjs).
function createBrowseProvider({ repo = 'self', rev = 'HEAD', backend = 'cli', fetch: request = (...args) => globalThis.fetch(...args), onExchange } = {}) {
    let connected, info;
    const post = (body, options) => request('/rpc', { method: 'POST', body: JSON.stringify(body), headers: { 'content-type': 'application/json' },
        mode: 'same-origin', credentials: 'same-origin', redirect: 'error', ...options });
    async function exchange(body, signal) {
        const started = Date.now(), clock = globalThis.performance;
        const from = clock?.now() ?? started;
        const response = await post(body, { signal });
        let reply, payload, received;
        try {
            payload = await response.text();
            received = clock?.now() ?? Date.now();
            reply = JSON.parse(payload);
        } catch { throw Object.assign(new Error(`Server HTTP ${response.status} returned no JSON response.`), { status: response.status }); }
        onExchange?.({ kind: body.op, elapsedMs: received - from, parseMs: (clock?.now() ?? Date.now()) - received,
            bytes: Number(response.headers?.get('content-length') ?? 0),
            serverMs: Number(response.headers?.get('server-timing')?.split('dur=')[1] ?? 0) });
        if (!response.ok || reply?.ok === false) {
            throw Object.assign(new Error(reply?.error?.message ?? `Server HTTP ${response.status}.`),
                { status: response.status, code: reply?.error?.code, field: reply?.error?.field });
        }
        return reply;
    }
    const control = (op, members) => exchange({ schema: 'session-1', op, ...members });
    const end = (session) => post({ schema: 'session-1', op: 'close', session }, { keepalive: true }).catch(() => {});
    function connect() {
        connected ??= control('open').then(async ({ session }) => {
            try {
                // A commit stays the one first opened; the working tree is opened as the working tree again.
                const reply = await control('view.open', { session, repo, pin: rev === 'worktree' ? rev : info?.revisionId ?? rev, backend });
                info = reply.info;
                return { session, view: reply.view };
            } catch (error) {
                end(session);
                throw error;
            }
        }).catch((error) => { connected = undefined; throw error; });
        return connected;
    }
    /** Sends what `message` makes of the session and view, opening another when the server has closed them. */
    const onView = async (message, signal) => {
        for (let attempt = 0; ; ++attempt) {
            const current = connect();
            const at = await current;
            try { return await exchange(message(at), signal); }
            catch (error) {
                if (attempt || error.code !== 'not-found' || (error.field !== 'view' && error.field !== 'session')) throw error;
                if (connected === current) {
                    connected = undefined;
                    if (error.field === 'view') end(at.session);
                }
            }
        }
    };
    const operation = (op) => ({ signal, ...params } = {}) => onView((at) => ({ schema: 'query-1', op, ...at, ...params }), signal);
    return {
        open: async () => { await connect(); return info; },
        info: operation('info'), tree: operation('tree'), file: operation('file'), blocks: operation('blocks'),
        // The commands the server offers on this view (src/commands.js does one). A confirmation is for the session it was prepared in.
        commands: async () => (await onView((at) => ({ schema: 'session-1', op: 'commands', session: at.session }))).commands,
        prepare: (command, requestId, request) => onView((at) => ({ schema: 'session-1', op: 'prepare', ...at, command, requestId, request })),
        run: (requestId, confirmation, request) => onView((at) => ({ ...request, ...at, requestId, confirmation })),
        // Where this reader is, told for at most half a minute at a time, and who else is here. A server started for nobody refuses both.
        presence: (where) => onView((at) => ({ schema: 'session-1', op: 'presence', ...at, ...where })),
        peers: async () => {
            const { peers, claimsProblem } = await onView((at) => ({ schema: 'session-1', op: 'peers', ...at }));
            return { peers, problem: claimsProblem };
        },
        // A root is folded over this view's repository; a file is folded from the text sent.
        fold: async ({ signal, ...params }) => (params.root === undefined ? await exchange({ schema: 'session-1', op: 'fold', request: params }, signal)
            : await onView((at) => ({ schema: 'session-1', op: 'fold', ...at, request: params }), signal)).result,
        close() {
            connected?.then(({ session }) => end(session), () => {});
            connected = undefined;
        },
    };
}

// A repository source for the walk benchmark: `prefetch` reads the next file of a folder when one is opened, and `capture` keeps every reply so that
// after `replay()` the same walk runs with no request.
function createWalkProvider(source, { capture = false, prefetch = false } = {}) {
    const saved = capture ? new Map() : null;
    const ahead = new Map(), following = new Map(), lastFile = new Map();
    let replaying = false;
    const keyOf = (op, { signal, ...params }) => JSON.stringify([op, params]);
    const operation = (op) => async (params) => {
        const key = keyOf(op, params);
        if (replaying) {
            if (!saved.has(key)) throw new Error('missing captured browse response');
            return saved.get(key);
        }
        const early = ahead.get(key);
        ahead.delete(key);
        const reply = await early ?? await source[op](params);
        saved?.set(key, reply);
        if (op === 'tree') {
            for (const entry of reply.entries.filter((e) => e.kind === 'file')) {
                const path = params.path ? `${params.path}/${entry.name}` : entry.name;
                if (lastFile.has(params.path)) following.set(lastFile.get(params.path), path);
                lastFile.set(params.path, path);
            }
        } else if (op === 'blocks' && prefetch && following.has(params.path)) {
            const path = following.get(params.path);
            for (const next of ['file', 'blocks']) ahead.set(keyOf(next, { path }), source[next]({ path }).catch(() => null));
        }
        return reply;
    };
    return {
        ...source,
        tree: operation('tree'), file: operation('file'), blocks: operation('blocks'),
        replay() {
            if (!saved) throw new Error('browse responses were not captured');
            replaying = true;
        },
        // The viewer that is replaced during a replay closes its source: the session stays for the next one.
        close: () => { if (!replaying) source.close?.(); },
    };
}

const canvasProviders = { createWalkProvider, createRepositoryReader, createBrowseProvider, createProviderReader, pinnedProvider, isRefusal, validateLayerCut, createHttpProvider, readTranscriptPage, createReplayTranscriptProvider };
if (typeof module === 'object' && module.exports) module.exports = canvasProviders;
else window.S0CanvasProviders = canvasProviders;
