// Sub0Canvas model: the layered document as data, and the queries the viewer asks of it. Pure (no DOM, no I/O), so Node tests load it directly.
//
// Input is a set of files from one or more attempt directories, as a Canvas producer writes them:
//   <attempt>/layers/turn-N.json   one `layered-doc-1` snapshot per turn (files, live blocks, retired ids, id events, layers)
//   <attempt>/canvas.json          the revision log {files:{path:rev}, log:[{path,by,revision,base,from,to,delta}]}
//   <attempt>/canvas/<path>.r<N>   every revision's text, the path with '%' as '%25' and '/' as '%2F'
// Layers are freeform: whatever keys `layers` holds. "code" is not a layer of the file; it is the files and blocks themselves.
//
// One shape is read (docs/LAYERED_DOCUMENT.md). A file names its revision (`revision`, a number, and `revisionId`, the producer's opaque name) and its text by
// content id (`textId`), which some turn's `texts` table carries, each text once per attempt. A turn holds the events since the one before, from position
// `eventsFrom` of the log. Every layer item has an `id`. `policies` and `layerMeta` stand beside the layers; unknown fields are allowed.
//
// Works as a classic browser script (window.S0Model) and as a CommonJS module (require('./model.js')).

(function (root, factory) {
    const api = factory();
    if (typeof module === 'object' && module.exports) module.exports = api;
    else root.S0Model = api;
})(typeof globalThis !== 'undefined' ? globalThis : this, function () {
    'use strict';

    const SCHEMA = 'layered-doc-1';
    const CARRIES = ['kept', 'resigned', 'renamed', 'revived', 'added', 'retired', 'merged'];
    const CONFIDENCES = ['exact', 'suspect', 'none'];
    const isRecord = (value) => value !== null && typeof value === 'object' && !Array.isArray(value);

    /** What to say of a file entry that no tree-sitter grammar reads (`support`, R-BLK-16); null for any other. */
    function outlinerNote(file) {
        return file?.support === 'legacy' ? 'legacy outliner' : file?.support === 'none' ? 'no outliner' : null;
    }

    // ---- validation -------------------------------------------------------------------------------------------------------------------------------

    /** The problems with one parsed turn file, as readable strings; [] when it is a usable `layered-doc-1` snapshot. Unknown fields are allowed. */
    function validateTurn(t) {
        const errors = [];
        const need = (cond, msg) => { if (!cond) errors.push(msg); };
        if (!t || typeof t !== 'object') return ['not an object'];
        need(t.schema === SCHEMA, `schema is ${JSON.stringify(t.schema)}, expected "${SCHEMA}"`);
        need(Number.isInteger(t.turn), 'turn is not an integer');
        need(t.files && typeof t.files === 'object', 'files is missing');
        for (const [p, f] of Object.entries(t.files || {})) {
            need(typeof f?.textId === 'string', `files["${p}"] has no textId`);
            need(Number.isInteger(f?.revision), `files["${p}"] has no revision number`);
            need(typeof f?.revisionId === 'string', `files["${p}"] has no revisionId`);
            need(f?.text === undefined, `files["${p}"] has an inline text: texts travel by id in "texts"`);
        }
        need(t.texts === undefined || (t.texts && typeof t.texts === 'object' && !Array.isArray(t.texts)), 'texts is not an object');
        need(Number.isInteger(t.eventsFrom) && t.eventsFrom >= 0, 'eventsFrom is not a non-negative integer');
        need(t.policies === undefined || (t.policies && typeof t.policies === 'object' && !Array.isArray(t.policies)), 'policies is not an object');
        need(t.layerMeta === undefined || (t.layerMeta && typeof t.layerMeta === 'object' && !Array.isArray(t.layerMeta)), 'layerMeta is not an object');
        need(Array.isArray(t.blocks), 'blocks is not an array');
        const ids = new Set();
        for (const b of t.blocks || []) {
            need(typeof b.id === 'string' && b.id !== '', 'a block has no id');
            need(!ids.has(b.id), `block id ${b.id} is live twice`);
            ids.add(b.id);
            need(Number.isInteger(b.first) && Number.isInteger(b.last) && b.first <= b.last, `block ${b.id} has bad lines ${b.first}-${b.last}`);
            need(!t.files || t.files[b.path] !== undefined, `block ${b.id} names unknown file ${b.path}`);
        }
        for (const r of t.retired || []) {
            need(!ids.has(r.id), `block ${r.id} is both live and retired`);
            need(r.mergedInto === undefined || typeof r.mergedInto === 'string', `retired ${r.id} has a non-string mergedInto`);
        }
        for (const e of t.events || []) {
            need(CARRIES.includes(e.carry), `event for ${e.id} has unknown carry "${e.carry}"`);
            need(e.hunks === undefined || (Array.isArray(e.hunks) && e.hunks.every((h) => Array.isArray(h) && h.length === 4 && h.every(Number.isInteger))),
                `event for ${e.id} has malformed hunks (want [[oldStart, oldLen, newStart, newLen], ...])`);
        }
        need(t.diffHunks === undefined || (t.diffHunks && Number.isInteger(t.diffHunks.total) && Number.isInteger(t.diffHunks.outside)
            && (t.diffHunks.unshown === undefined || Number.isInteger(t.diffHunks.unshown))), 'diffHunks is not {total, outside, unshown?}');
        need(t.layers === undefined || (t.layers && typeof t.layers === 'object' && !Array.isArray(t.layers)), 'layers is not an object');
        for (const [name, items] of Object.entries(t.layers || {})) {
            if (!Array.isArray(items)) { errors.push(`layer "${name}" is not an array`); continue; }
            items.forEach((it, i) => {
                if (!isRecord(it)) { errors.push(`${name}[${i}] is not an object`); return; }
                need(typeof it.id === 'string' && it.id !== '', `${name}[${i}] has no id`);
                need(Array.isArray(it.anchors), `${name}[${i}] has no anchors array`);
                if (!Array.isArray(it.anchors)) return;
                for (const a of it.anchors) {
                    if (!isRecord(a)) { errors.push(`${name}[${i}] has an anchor that is not an object`); continue; }
                    need(a.confidence === undefined || CONFIDENCES.includes(a.confidence), `${name}[${i}] anchor has unknown confidence "${a.confidence}"`);
                }
            });
        }
        return errors;
    }

    // ---- loading ----------------------------------------------------------------------------------------------------------------------------------

    /**
     * Group a flat list of {path, text} entries (from a folder picker, a drop, or the bundled demo) into documents, one per attempt directory.
     * Returns {docs: [Doc], problems: [string]}. Files that are not part of the format are ignored.
     */
    function loadEntries(entries) {
        const groups = new Map();
        const problems = [];
        const group = (key) => {
            if (!groups.has(key)) groups.set(key, { key, turns: [], canvas: null, revisionFiles: [] });
            return groups.get(key);
        };
        for (const { path, text } of entries) {
            const p = path.replace(/\\/g, '/');
            let m;
            if ((m = p.match(/^(.*?)(?:^|\/)?layers\/turn-(\d+)\.json$/)) || (m = p.match(/^(.*?)(?:^|\/)?turn-(\d+)\.json$/))) {
                let t;
                try { t = JSON.parse(text); } catch (e) { problems.push(`${p}: ${e.message}`); continue; }
                const errs = validateTurn(t);
                if (errs.length) { problems.push(...errs.map((e) => `${p}: ${e}`)); if (t?.schema !== SCHEMA) continue; }
                group(trimSlash(m[1])).turns.push(normaliseTurn(t));
            } else if ((m = p.match(/^(.*?)\/?canvas\.json$/))) {
                try { group(trimSlash(m[1])).canvas = JSON.parse(text); } catch (e) { problems.push(`${p}: ${e.message}`); }
            } else if ((m = p.match(/^(.*?)\/?canvas\/([^/]+)\.r(\d+)$/))) {
                group(trimSlash(m[1])).revisionFiles.push({ flat: m[2], revision: Number(m[3]), text });
            }
        }
        const docs = [...groups.values()].filter((g) => g.turns.length).map((g) => buildDoc(g, problems));
        docs.sort((a, b) => a.name.localeCompare(b.name, undefined, { numeric: true }));
        return { docs, problems };
    }

    const trimSlash = (s) => s.replace(/\/+$/, '');

    function normaliseLayers(layers, scoped = false) {
        return Object.fromEntries(Object.entries(layers).map(([name, items]) => [name, (Array.isArray(items) ? items : []).filter(isRecord).map((it, i) => ({
            ...it,
            number: Number.isInteger(it.number) ? it.number : i + 1,
            tags: Array.isArray(it.tags) ? it.tags.filter((tag) => typeof tag === 'string') : [],
            links: Array.isArray(it.links) ? it.links.filter((link) => typeof link?.kind === 'string' && typeof link.key === 'string') : [],
            anchors: [
                ...(Array.isArray(it.anchors) ? it.anchors : []).filter(isRecord).map((a) => ({ blockId: a.blockId || '', path: a.path || '', line: a.line || 0, confidence: a.confidence || 'none', ...a })),
                ...(Array.isArray(it.sourceAnchors) ? it.sourceAnchors : [])
                    .flatMap((a, index) => typeof a?.document === 'string' && a.document && typeof a.source?.path === 'string' && a.source.path
                        ? [{ document: a.document, source: a.source, path: a.source.path, line: a.source.line || 0, column: a.source.column || 0,
                            placement: scoped && Array.isArray(it.sourcePlacements) ? it.sourcePlacements[index] : null }]
                        : []),
            ],
        }))]));
    }

    function normaliseTurn(t) {
        const layers = normaliseLayers(t.layers || {});
        const layerMeta = Object.fromEntries(Object.entries(t.layerMeta || {}).map(([name, meta]) => [
            name, {
                label: typeof meta?.label === 'string' ? meta.label : '',
                description: typeof meta?.description === 'string' ? meta.description : '',
                producer: typeof meta?.producer === 'string' ? meta.producer : '',
            },
        ]));
        return { ...t, files: t.files || {}, blocks: t.blocks || [], retired: t.retired || [], events: t.events || [], layers, layerMeta };
    }

    /** A document: the turns of one attempt in order, with indexes built once so every query below is a lookup. */
    function buildDoc(g, problems = []) {
        const turns = g.turns.sort((a, b) => a.turn - b.turn);
        resolveTexts(turns, problems, g.key);
        checkEventOrder(turns, problems, g.key);
        const paths = new Set(turns.flatMap((t) => Object.keys(t.files)));
        if (g.canvas?.files) for (const p of Object.keys(g.canvas.files)) paths.add(p);
        // Revision texts: map each file name back to a path.
        const revisions = {};
        const pathOfName = new Map([...paths].map((p) => [p.replace(/%/g, '%25').replace(/\//g, '%2F'), p]));
        for (const r of g.revisionFiles) {
            const path = pathOfName.get(r.flat) ?? r.flat;
            (revisions[path] ??= {})[r.revision] = r.text;
        }
        for (const t of turns) for (const [p, f] of Object.entries(t.files)) (revisions[p] ??= {})[f.revision] ??= f.text;
        const doc = {
            name: g.key || '(attempt)',
            turns,
            turnNumbers: turns.map((t) => t.turn),
            log: g.canvas?.log || [],
            layerMeta: Object.fromEntries(turns.flatMap((t) => Object.entries(t.layerMeta))),
            policies: turns.length ? turns[turns.length - 1].policies || {} : {},
            events: turns.flatMap((t) => t.events),   // the whole log
            revisions,
            paths: [...paths].sort(),
        };
        doc.index = buildIndex(doc);
        return doc;
    }

    /**
     * Texts by content id: every file's text, from the `texts` table of any turn of the attempt (a turn carries only the texts the earlier ones did not). A file
     * whose id no turn carries is reported and shown empty, never fatal.
     */
    function resolveTexts(turns, problems, key) {
        const table = new Map(turns.flatMap((t) => Object.entries(t.texts || {})));
        for (const t of turns) {
            const files = {};
            for (const [p, f] of Object.entries(t.files)) {
                let text = table.get(f.textId);
                if (text === undefined) { problems.push(`${key ? key + '/' : ''}turn ${t.turn}: no turn carries the text ${f.textId} of ${p}`); text = ''; }
                files[p] = { ...f, text };
            }
            t.files = files;
        }
    }

    /** Each turn's events start where the turn before ended. A gap or an overlap (a missing turn file, say) is reported, never fatal. */
    function checkEventOrder(turns, problems, key) {
        let end = 0;
        for (const t of turns) {
            if (Number.isInteger(t.eventsFrom) && t.eventsFrom !== end)
                problems.push(`${key ? key + '/' : ''}turn ${t.turn}: its events start at ${t.eventsFrom}, the turns before it end at ${end}`);
            end = (t.eventsFrom ?? end) + t.events.length;
        }
    }

    // ---- the index ----------------------------------------------------------------------------------------------------------------------------------

    /**
     * Per turn: live blocks by id, retired by id, and every anchor by the block id it RESOLVES to (through merges), so "what is attached to b4" is one
     * lookup. Per id across turns: the turns it appears in. Item keys tie a layer item to itself across turns.
     */
    function buildIndex(doc) {
        const perTurn = new Map();
        const ids = new Map();   // id -> {names:Set, paths:Set}
        const note = (id, name, path) => {
            if (!id) return;
            if (!ids.has(id)) ids.set(id, { names: new Set(), paths: new Set() });
            if (name) ids.get(id).names.add(name);
            if (path) ids.get(id).paths.add(path);
        };
        for (const t of doc.turns) {
            const live = new Map(t.blocks.map((b) => [b.id, b]));
            const retired = new Map(t.retired.map((r) => [r.id, r]));
            // Ids whose block still stands but whose kind the document's identity policy no longer carries (R-BLK-12).
            const held = new Set((t.index?.reconciliations ?? []).flatMap((m) => m.unplaced ?? []));
            const byPath = new Map();
            for (const b of t.blocks) {
                note(b.id, b.name, b.path);
                if (!byPath.has(b.path)) byPath.set(b.path, []);
                byPath.get(b.path).push(b);
            }
            for (const list of byPath.values()) list.sort((a, b) => a.first - b.first || b.last - a.last);
            for (const r of t.retired) note(r.id, r.name, r.path);
            for (const e of t.events) note(e.id, e.name, e.path);
            const entry = { turn: t, live, retired, held, byPath, itemsById: new Map(), attached: new Map(), mergedInto: new Map() };
            for (const r of t.retired) if (r.mergedInto) {
                if (!entry.mergedInto.has(r.mergedInto)) entry.mergedInto.set(r.mergedInto, []);
                entry.mergedInto.get(r.mergedInto).push(r.id);
            }
            perTurn.set(t.turn, entry);
            indexLayerItems(entry);
        }
        return { perTurn, ids };
    }

    function indexLayerItems(entry) {
        for (const [layer, items] of Object.entries(entry.turn.layers))
            for (const item of items) {
                entry.itemsById.set(item.id, entry.itemsById.has(item.id) ? null : { layer, item });
                item.anchors.forEach((anchor, anchorIndex) => {
                    const r = resolveAnchorIn(entry, anchor);
                    if (r.status === 'unplaced') return;
                    const key = r.block ? r.block.id : r.status === 'source-orphan' ? 'orphan:source' :
                        r.orphanId ? `orphan:${r.orphanId}` : `line:${r.path}`;
                    if (!entry.attached.has(key)) entry.attached.set(key, []);
                    entry.attached.get(key).push({ layer, item, anchor, anchorIndex, resolved: r });
                });
            }
    }

    // ---- a document read on demand ------------------------------------------------------------------------------------------------------------------

    /**
     * A repository (a commit, or with `worktree` the working tree on it) as a document of one turn that starts empty: folders and texts are added as they are read (docs/QUERY.md section 10). It has no
     * layers and no history, and its files carry no `revision` number.
     */
    function lazyDoc(name, revisionId, { worktree = false } = {}) {
        const turn = { turn: 0, files: {}, blocks: [], retired: [], events: [], layers: {}, layerMeta: {} };
        const doc = { name, turns: [turn], turnNumbers: [0], log: [], layerMeta: {}, policies: {}, events: [], revisions: {}, paths: [],
            lazy: { revisionId, worktree, folders: new Map() } };
        doc.index = buildIndex(doc);
        return doc;
    }

    /** Records the listing of one folder (`''` is the root): its entries as the source ordered them. */
    function addFolder(doc, folder, entries) {
        const dirs = [], files = [];
        for (const entry of entries) {
            const path = folder ? `${folder}/${entry.name}` : entry.name;
            if (entry.kind === 'folder') dirs.push(path);
            else {
                files.push(path);
                doc.turns[0].files[path] ??= { textId: entry.textId, revisionId: entry.revisionId };
            }
        }
        doc.lazy.folders.set(folder, { dirs, files });
    }

    /** Adds a listed file's content, once: `{text, binary, oversized, language, support, blocks}`. */
    function addContent(doc, path, { blocks, ...content }) {
        const entry = doc.index.perTurn.get(0);
        const file = entry.turn.files[path];
        if (!file || file.text !== undefined) return;
        Object.assign(file, content);
        const added = blocks.map((block) => ({ ...block, path })).sort((a, b) => a.first - b.first || b.last - a.last);
        for (const block of added) {
            entry.turn.blocks.push(block);
            entry.live.set(block.id, block);
            doc.index.ids.set(block.id, { names: new Set(block.name ? [block.name] : []), paths: new Set([path]) });
        }
        entry.byPath.set(path, added);
    }

    /** Drops a file's content, so that it is read again: it changed to the text `textId`. */
    function forgetContent(doc, path, textId) {
        const entry = doc.index.perTurn.get(0);
        const file = entry.turn.files[path];
        if (!file) return;
        for (const name of ['text', 'binary', 'oversized', 'language', 'support']) delete file[name];
        file.textId = textId;
        file.revisionId = 'worktree';
        entry.turn.blocks = entry.turn.blocks.filter((block) => block.path !== path);
        for (const block of entry.byPath.get(path) ?? []) entry.live.delete(block.id);
        entry.byPath.delete(path);
    }

    /** Apply the authorized store cut to the tip while sharing source text and block indexes. */
    function overlayLayers(doc, layers) {
        const sourceTurn = doc.turns.at(-1);
        const turn = { ...sourceTurn, layers: { ...sourceTurn.layers, ...normaliseLayers(layers, true) } };
        const perTurn = new Map(doc.index.perTurn);
        const entry = { ...perTurn.get(turn.turn), turn, itemsById: new Map(), attached: new Map() };
        indexLayerItems(entry);
        perTurn.set(turn.turn, entry);
        return { ...doc, turns: [...doc.turns.slice(0, -1), turn], index: { ...doc.index, perTurn } };
    }

    // ---- resolution -------------------------------------------------------------------------------------------------------------------------------

    /** Follow an id through merges at one turn: {block, via:[ids followed], status: live|merged|orphan|unknown}. */
    function resolveIdIn(entry, id) {
        const via = [];
        let cur = id;
        for (let guard = 0; guard < 64; ++guard) {
            const b = entry.live.get(cur);
            if (b) return { block: b, via, status: via.length ? 'merged' : 'live' };
            const r = entry.retired.get(cur);
            if (!r) return { block: null, via, status: via.length ? 'orphan' : 'unknown', orphanId: cur };
            if (!r.mergedInto) return { block: null, via, status: 'orphan', orphanId: cur, retired: r };
            via.push(cur);
            cur = r.mergedInto;
        }
        return { block: null, via, status: 'orphan', orphanId: id };
    }

    /**
     * Where an anchor lands at a turn. A block anchor resolves through merges to the block's CURRENT lines (an exact line inside the block is kept
     * when it still falls in it); a block-less anchor is a path and line of the revision it was found in.
     */
    function resolveAnchorIn(entry, anchor) {
        if (anchor.document) {
            const p = anchor.placement;
            const original = { block: null, via: [], status: 'unplaced', path: anchor.path, line: anchor.line };
            if (p?.outcome === 'orphaned') return { ...original, status: 'source-orphan', detail: p.detail };
            if ((p?.outcome !== 'resolved' && p?.outcome !== 'moved') ||
                typeof p.path !== 'string' || !Object.hasOwn(entry.turn.files, p.path) || !Number.isInteger(p.line) || p.line < 1)
                return original;
            const block = p.blockId ? entry.live.get(p.blockId) : null;
            if (p.blockId && (!block || block.path !== p.path || p.line < block.first || p.line > block.last)) return original;
            return { block, via: [], status: p.outcome === 'resolved' ? 'source-resolved' : 'source-moved', path: p.path,
                first: block?.first ?? p.line, last: block?.last ?? p.line, line: p.line, column: p.column, detail: p.detail };
        }
        if (anchor.blockId) {
            const r = resolveIdIn(entry, anchor.blockId);
            if (!r.block && !r.retired && entry.held?.has(r.orphanId))
                return { block: null, via: r.via, status: 'line', held: true, path: anchor.path, first: anchor.line, last: anchor.line, line: anchor.line,
                    within: blockAtIn(entry, anchor.path, anchor.line) };
            if (r.block) {
                const b = r.block;
                const line = r.status === 'live' && anchor.line >= b.first && anchor.line <= b.last ? anchor.line : b.first;
                return { ...r, path: b.path, first: b.first, last: b.last, line };
            }
            return { ...r, path: anchor.path, first: anchor.line, last: anchor.line, line: anchor.line };
        }
        const holder = blockAtIn(entry, anchor.path, anchor.line);
        return { block: null, via: [], status: 'line', path: anchor.path, first: anchor.line, last: anchor.line, line: anchor.line, within: holder };
    }

    /** The innermost live block of `path` holding `line` at that turn, or null. */
    function blockAtIn(entry, path, line) {
        let best = null;
        for (const b of entry.byPath.get(path) || [])
            if (line >= b.first && line <= b.last && (!best || b.last - b.first <= best.last - best.first)) best = b;
        return best;
    }

    const entryOf = (doc, turn) => {
        const e = doc.index.perTurn.get(turn);
        if (!e) throw new Error(`no turn ${turn}`);
        return e;
    };

    // ---- queries the viewer asks ------------------------------------------------------------------------------------------------------------------

    /** Every layer name over all turns, in first-seen order (freeform: nothing is assumed about the set). */
    function layerNames(doc) {
        const seen = [];
        for (const t of doc.turns) for (const name of Object.keys(t.layers)) if (!seen.includes(name)) seen.push(name);
        return seen;
    }

    const turnOf = (doc, turn) => entryOf(doc, turn).turn;
    const itemAt = (doc, turn, id) => entryOf(doc, turn).itemsById.get(id);
    const resolveId = (doc, turn, id) => resolveIdIn(entryOf(doc, turn), id);
    const blockAt = (doc, turn, path, line) => blockAtIn(entryOf(doc, turn), path, line);
    const blocksOf = (doc, turn, path) => entryOf(doc, turn).byPath.get(path) || [];

    /** The lines of a file at a turn (1-based access via [n - 1]). */
    function fileLines(doc, turn, path) {
        const f = turnOf(doc, turn).files[path];
        return f?.text !== undefined ? splitLines(f.text) : [];
    }
    function splitLines(text) {
        const l = text.split('\n');
        if (l.length && l[l.length - 1] === '') l.pop();
        return l;
    }

    /**
     * Code -> layers: every item of every layer anchored to block `id` at `turn`, including items still naming ids that were merged into it.
     * Each hit is {layer, item, anchor, anchorIndex, resolved}. Items anchored more than once to the block appear once per anchor.
     */
    function attachedTo(doc, turn, id) {
        return entryOf(doc, turn).attached.get(id) || [];
    }

    /** Items whose anchors resolve to no live block (their block was retired without a successor). */
    function orphans(doc, turn) {
        const out = [];
        for (const [key, hits] of entryOf(doc, turn).attached) if (key.startsWith('orphan:')) out.push(...hits);
        return out;
    }

    /** Items anchored to a path and line outside every block. */
    function lineAnchored(doc, turn) {
        const out = [];
        for (const [key, hits] of entryOf(doc, turn).attached) if (key.startsWith('line:')) out.push(...hits);
        return out;
    }

    /** Per block id at a turn: {layer: count} of attached anchors, for the code view's badges. */
    function attachmentCounts(doc, turn) {
        const counts = new Map();
        for (const [key, hits] of entryOf(doc, turn).attached) {
            const c = {};
            for (const h of hits) c[h.layer] = (c[h.layer] || 0) + 1;
            counts.set(key, c);
        }
        return counts;
    }

    /**
     * Prose (or any layer) -> code: every anchor of an item resolved at `turn`, grouped by file in file order. The fan-out of a 1-N item.
     * Returns {anchors: [{anchor, anchorIndex, resolved}], files: [{path, anchors:[...]}], blocks: [ids], fileCount, blockCount}.
     */
    function fanOut(doc, turn, item) {
        const entry = entryOf(doc, turn);
        const anchors = item.anchors.map((anchor, anchorIndex) => ({ anchor, anchorIndex, resolved: resolveAnchorIn(entry, anchor) }));
        const files = new Map();
        for (const a of anchors) {
            const unplaced = a.resolved.status === 'unplaced' || a.resolved.status === 'source-orphan';
            const p = unplaced ? `${a.anchor.document} · ${a.resolved.path}` : a.resolved.path || '(no path)';
            if (!files.has(p)) files.set(p, []);
            files.get(p).push(a);
        }
        for (const list of files.values()) list.sort((x, y) => x.resolved.line - y.resolved.line || (x.anchor.column || 0) - (y.anchor.column || 0));
        const blocks = [...new Set(anchors.filter((a) => a.resolved.block).map((a) => a.resolved.block.id))];
        return {
            anchors: [...files.values()].flat(),
            files: [...files.entries()].map(([path, list]) => ({ path, anchors: list })),
            blocks,
            fileCount: files.size,
            blockCount: blocks.length,
        };
    }

    /** A stable key for an item across turns: its layer and its `id`. */
    const itemKey = (layer, item) => `${layer}#${item.id}`;
    const normaliseTitle = (s) => s.toLowerCase().replace(/[^a-z0-9_]+/g, ' ').trim();

    /** One item followed through every turn: [{turn, item|null, fan}] — when it appeared, changed anchors, or went away (fixed). */
    function itemTrace(doc, layer, item) {
        const key = itemKey(layer, item);
        return doc.turns.map((t) => {
            const found = (t.layers[layer] || []).find((it) => itemKey(layer, it) === key) || null;
            return { turn: t.turn, item: found, fan: found ? fanOut(doc, t.turn, found) : null };
        });
    }

    /**
     * The history of one block id over every turn: what happened to its identity, the revisions that touched it, and which layers held information
     * attached to it. Built from the per-turn index, so it costs one pass over the turns.
     *   {id, names, paths, mergedFrom:[ids], timeline:[{turn, status, block, name, events, revisions, changed, hunks, edit, layers:{layer:[item]}, mergedInto}]}
     * `hunks` are the block-relative [oldStart, oldLen, newStart, newLen] spans the turn's events carry; `edit` is 'rewrite', 'partial' or null (hunks unknown).
     */
    function blockHistory(doc, id) {
        const info = doc.index.ids.get(id) || { names: new Set(), paths: new Set() };
        const mergedFrom = new Set();
        const timeline = [];
        let prev = null;   // {turn, path, text} of the block at the last turn it was live
        let prevTurn = null;
        for (const t of doc.turns) {
            const entry = entryOf(doc, t.turn);
            const block = entry.live.get(id) || null;
            const retired = entry.retired.get(id) || null;
            const events = t.events.filter((e) => e.id === id || (e.carry === 'merged' && e.detail === id));
            for (const e of t.events) if (e.carry === 'merged' && e.detail === id) mergedFrom.add(e.id);
            for (const from of entry.mergedInto.get(id) || []) mergedFrom.add(from);
            const status = block ? 'live' : retired ? (retired.mergedInto ? 'merged' : 'retired') : 'absent';
            const text = block ? blockText(doc, t.turn, block) : null;
            const hunks = events.flatMap((e) => e.hunks || []);
            // A hunk that covers every line of the block at both revisions is a rewrite; any other hunk is a partial edit. No hunks: not measured, or no lines changed.
            const edit = !hunks.length || !block ? null : hunks.length === 1 && hunks[0][2] === 1 && hunks[0][3] === block.last - block.first + 1 ? 'rewrite' : 'partial';
            const changed = !!block && (!prev || prev.text !== text || prev.path !== block.path);
            // The canvas revisions of this block's file since the previous turn: what could have touched it.
            const path = block?.path || retired?.path || prev?.path || null;
            const revisions = path ? revisionsBetween(doc, path, prevTurn, t) : [];
            const layers = {};
            for (const h of attachedTo(doc, t.turn, id)) (layers[h.layer] ??= []).includes(h.item) || layers[h.layer].push(h.item);
            for (const h of entry.attached.get(`orphan:${id}`) || []) (layers[h.layer] ??= []).includes(h.item) || layers[h.layer].push(h.item);
            timeline.push({
                turn: t.turn, status, block, name: block?.name || retired?.name || null, events, revisions, changed, hunks, edit,
                mergedInto: retired?.mergedInto || '', layers,
            });
            if (block) prev = { path: block.path, text };
            prevTurn = t;
        }
        return { id, names: [...info.names], paths: [...info.paths], mergedFrom: [...mergedFrom], timeline };
    }

    /** The text of a block at a turn. */
    function blockText(doc, turn, block) {
        return fileLines(doc, turn, block.path).slice(block.first - 1, block.last).join('\n');
    }

    /** Canvas log entries for `path` with a revision after the previous turn's revision of it and up to this turn's. */
    function revisionsBetween(doc, path, prevTurn, turn) {
        const lo = prevTurn?.files[path]?.revision ?? 0;
        const hi = turn.files[path]?.revision ?? lo;
        return doc.log.filter((e) => e.path === path && e.revision > lo && e.revision <= hi);
    }

    /** Ids known to the document whose name or id contains `q` (case-insensitive): the history query box. */
    function findBlocks(doc, q) {
        const needle = q.trim().toLowerCase();
        const out = [];
        for (const [id, info] of doc.index.ids)
            if (!needle || id.toLowerCase() === needle || [...info.names].some((n) => n.toLowerCase().includes(needle)))
                out.push({ id, names: [...info.names], paths: [...info.paths] });
        return out.sort((a, b) => Number(a.id.slice(1)) - Number(b.id.slice(1)) || a.id.localeCompare(b.id));
    }

    // ---- 1-N workflows: duplicates, unified reports, batch fixes ----------------------------------------------------------------------------------

    const tokens = (s) => new Set(normaliseTitle(s).split(' ').filter((w) => w.length > 1));
    function jaccard(a, b) {
        if (!a.size && !b.size) return 1;
        let n = 0;
        for (const x of a) if (b.has(x)) ++n;
        return n / (a.size + b.size - n);
    }

    /**
     * Groups of items in one layer at one turn that look like the same finding: same kind, titles with token Jaccard >= `threshold` (0.4), and at least one
     * resolved block in common (or both block-less). The first step of merging duplicates into one unified report.
     */
    function duplicateGroups(doc, turn, layer, threshold = 0.4) {
        const items = turnOf(doc, turn).layers[layer] || [];
        const entry = entryOf(doc, turn);
        const info = items.map((it) => ({
            it,
            words: tokens(it.title || ''),
            blocks: new Set(it.anchors.filter((a) => !a.document).map((a) => resolveAnchorIn(entry, a)).map((r) => r.block?.id || `${r.path}:${r.line}`)),
        }));
        const parent = info.map((_, i) => i);
        const find = (i) => (parent[i] === i ? i : (parent[i] = find(parent[i])));
        for (let i = 0; i < info.length; ++i)
            for (let j = i + 1; j < info.length; ++j) {
                const a = info[i], b = info[j];
                if ((a.it.kind || '') !== (b.it.kind || '')) continue;
                if (jaccard(a.words, b.words) < threshold) continue;
                if (![...a.blocks].some((x) => b.blocks.has(x))) continue;
                parent[find(j)] = find(i);
            }
        const groups = new Map();
        info.forEach((x, i) => {
            const r = find(i);
            if (!groups.has(r)) groups.set(r, []);
            groups.get(r).push(x.it);
        });
        return [...groups.values()].filter((g) => g.length > 1);
    }

    /**
     * The unified report of several items: the first item's title, every detail, and the union of their anchors (an anchor at the same block, path,
     * line and column counts once). `mergedFrom` keeps the sources so a producer can record the merge.
     */
    function unify(layer, items) {
        const seen = new Set();
        const anchors = [];
        for (const it of items)
            for (const a of it.anchors) {
                const k = a.document ? JSON.stringify([a.document, a.source]) : `${a.blockId}|${a.path}|${a.line}|${a.column || 0}`;
                if (!seen.has(k)) { seen.add(k); anchors.push(a); }
            }
        return {
            id: `unified:${items.map((it) => it.id).join('+')}`,
            number: items[0].number,
            kind: items[0].kind,
            title: items[0].title,
            detail: items.map((it) => `#${it.number} ${it.title}\n${it.detail || ''}`).join('\n\n'),
            anchors,
            mergedFrom: items.map((it) => itemKey(layer, it)),
            fix: items.find((it) => it.fix)?.fix,
        };
    }

    /**
     * What an item's proposed fix would change at each anchor, without changing anything: [{path, line, before, after, anchorIndex, applies}].
     * Supports `{kind:"regex", pattern, replacement, flags}` on the anchor's line. An anchor's own `fix` overrides the item's. Lines are deduplicated:
     * a regex with the g flag fixes every site on a line at once, so several anchors on one line yield one change.
     */
    function previewFix(doc, turn, item) {
        const entry = entryOf(doc, turn);
        const out = [];
        const done = new Set();
        item.anchors.forEach((anchor, anchorIndex) => {
            const fix = anchor.fix || item.fix;
            if (!fix || anchor.document) return;
            const r = resolveAnchorIn(entry, anchor);
            const lines = fileLines(doc, turn, r.path);
            const line = r.status === 'live' || r.status === 'line' ? anchor.line : r.line;
            const key = `${r.path}:${line}`;
            if (done.has(key)) return;
            done.add(key);
            const before = lines[line - 1];
            if (before === undefined) { out.push({ path: r.path, line, before: '', after: '', anchorIndex, applies: false, reason: 'line not in file' }); return; }
            let after = before, reason = '';
            if (fix.kind === 'regex') {
                try { after = before.replace(new RegExp(fix.pattern, fix.flags ?? 'g'), fix.replacement ?? ''); } catch (e) { reason = e.message; }
            } else reason = `unsupported fix kind "${fix.kind}"`;
            out.push({ path: r.path, line, before, after, anchorIndex, applies: !reason && after !== before, reason: reason || (after === before ? 'no match on this line' : '') });
        });
        return out;
    }

    // A missing parameter is not turn 0: snapshot bundles number their turns from 0, so Number(null) would open every bundle on its base commit.
    const pickTurn = (turnNumbers, param) => {
        const t = param === null || param === undefined || param === '' ? NaN : Number(param);
        return turnNumbers.includes(t) ? t : turnNumbers[turnNumbers.length - 1];
    };

    return {
        outlinerNote,
        SCHEMA, pickTurn,
        validateTurn, loadEntries, overlayLayers, splitLines, lazyDoc, addFolder, addContent, forgetContent,
        layerNames, turnOf, itemAt, resolveId, blockAt, blocksOf, fileLines,
        attachedTo, orphans, lineAnchored, attachmentCounts, fanOut, itemKey, itemTrace, blockHistory, findBlocks,
        duplicateGroups, unify, previewFix,
    };
});
