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

// The provider owns authorization and the Fabric frontier. The viewer treats both the frontier and
// page tokens as receipts. Snapshot sequences are version tokens independent of a document's turn.
function createProviderReader(provider, { commit, updateFeeds = () => {}, pin }) {
    const lifetime = new AbortController();
    const { signal } = lifetime;
    let frontier = '{"format":"frontier-1","writers":[]}';
    let documents = null;
    let previousPosition;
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

    async function changeCut(from) {
        for (let attempt = 0; ; ++attempt) {
            let cursor = null;
            const tokens = new Set();
            const events = [];
            try {
                do {
                    const page = await provider.changes({ frontier: from, cursor, signal });
                    if (signal.aborted) return null;
                    for (const event of page.entries) events.push(event);
                    if (page.next === null) {
                        return { events, frontier: receipt(page.frontier), documents: page.documents, feeds: page.feeds, extensions: page.extensions, at: page.at };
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

    async function read() {
        let manifest = documents ? null : await manifestCut();
        if (signal.aborted) return;
        const from = manifest?.frontier ?? frontier;
        let changes = { events: [], frontier: from };
        let reset = false;
        if (provider.changes) {
            try { changes = await changeCut(from); }
            catch (error) {
                if (error.code !== 'gone' || error.field !== 'frontier') throw error;
                manifest = await manifestCut();
                if (signal.aborted) return;
                if (!manifest.frontier) throw error;
                changes = await changeCut(manifest.frontier);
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
            if (extensions === undefined && reset && hasExtensions) extensions = [];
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
                    const files = await provider.document({ id, sequence, signal });
                    if (signal.aborted) return;
                    if (!Array.isArray(files) || files.some((file) => typeof file?.path !== 'string' || typeof file.text !== 'string')) {
                        throw new Error('Invalid snapshot entries from the provider.');
                    }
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
        const position = changes.at === undefined ? undefined : JSON.stringify(changes.at);
        const publication = manifest ? manifest.pin : pinnedPublication;
        if (entries !== undefined || extensions !== undefined || changes.events.length || changes.frontier !== frontier || position !== previousPosition) {
            commit({
                entries, events: changes.events, frontier: changes.frontier,
                ...(publication ? { pin: publication } : {}),
                ...(extensions === undefined ? {} : { extensions }),
            });
        }
        if (extensions !== undefined) hasExtensions = Array.isArray(extensions) && extensions.length > 0;
        pinnedPublication = publication;
        previousPosition = position;
        documents = next;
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
            if (hiddenFeed(error)) {
                documents = null;
                publishFeeds([]);
            }
            throw error;
        }).finally(() => { pending = undefined; });
        return pending;
    }

    return { refresh, close: () => lifetime.abort() };
}

// A host supplies the endpoint and schema. Operations share Fabric's request envelope.
// A frontier crosses this binding as serialized JSON so 64-bit Lamport values stay exact.
function createHttpProvider(url, { schema, fetch: request = globalThis.fetch } = {}) {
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
            body: JSON.stringify({ ...params, schema, op, id }),
            signal,
        });
        let reply;
        try { reply = await response.json(); }
        catch { throw Object.assign(new Error(`Provider HTTP ${response.status} returned no JSON response.`), { status: response.status }); }
        if (reply?.schema !== schema || reply.id !== id || reply.op !== op) throw new Error('Provider response does not match the request.');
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
        command: (options) => call('command', options),
    };
}

const canvasProviders = { createProviderReader, createHttpProvider, readTranscriptPage };
if (typeof module === 'object' && module.exports) module.exports = canvasProviders;
else window.S0CanvasProviders = canvasProviders;
