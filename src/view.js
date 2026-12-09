// Sub0Canvas view: renders a layered document and lets you interrogate it. Plain DOM, no framework; every state change re-renders from `state`,
// and an optional URL adapter lets a view be linked and reloaded.
//
//   centre   which layer the main pane shows: "code", or any key of `layers` (never a fixed list)
//   block    the selected block id: the inspector shows what is attached to it and its history
//   item     the open layer item (`layer#id`): its callout shows the code at anchor `a` and steps through the fan-out
'use strict';

function mountCanvasViewer(host, options = {}) {
    const { demo, route, bundle, provider, repository, providerPollMs = 1000, presenceMs = 10000, activity = false, followDwellMs = 1000 } = options;
    const request = options.fetch ?? ((...args) => browser.fetch(...args));
    const document = host.ownerDocument;
    const browser = document.defaultView;
    const M = browser.S0Model;
    const Ref = browser.S0BlockRef;
    const Fold = browser.S0Fold;
    const Markdown = browser.S0Markdown;
    const compileExtensions = browser.S0CanvasExtensions.compile;
    const hostExtensions = compileExtensions(options.extensions ?? []);
    let extensions = hostExtensions;
    const parts = {};
    for (const name of ['app', 'nav', 'centre', 'inspector', 'turns', 'doc-select', 'problems', 'drop', 'pick-dir', 'pick-files', 'load-demo']) {
        parts[name] = host.querySelector(`[data-canvas-part="${name}"]`);
        if (!parts[name]) throw new Error(`Canvas viewer host is missing the "${name}" part.`);
    }
    const part = (name) => parts[name];
    const providerPart = host.querySelector('[data-canvas-part="provider"]');
    const streamsPart = host.querySelector('[data-canvas-part="streams"]');
    const activitySlot = host.querySelector('[data-canvas-part="activity"]');
    const activityPart = activity && provider?.state ? activitySlot : null;
    const lifetime = new browser.AbortController();
    const on = (target, event, callback) => target.addEventListener(event, callback, { signal: lifetime.signal });
    const routeHash = () => route?.read() ?? '';
    const isContextRoute = (params) => params.has('document') || params.has('frontier');
    const hasContextRoute = () => isContextRoute(new URLSearchParams(routeHash().slice(1)));
    const replayFromRoute = () => new URLSearchParams(routeHash().slice(1)).get('replay');
    part('load-demo').hidden = !demo;
    part('drop').hidden = true;

    const documentView = () => ({ turn: 0, centre: 'code', file: '', block: '', item: '', a: 0, fix: '', trace: '', unified: '', fold: '', foldApply: 'target', folds: [], reading: false, raw: '', root: 'file', rootPath: '', rootBase: '', rootBudget: 0, rootSets: [] });
    let contextProblem = '';
    const state = { docs: [], doc: null, docIdx: 0, page: '', ...documentView(), open: new Set(), connection: null, events: [], streams: [] };

    // ---- tiny DOM helper --------------------------------------------------------------------------------------------------------------------------

    const rendered = new WeakMap();
    const h = (tag, attrs, ...children) => ({ tag, attrs: attrs ?? {}, key: attrs?.key, children });
    const svg = (tag, attrs, ...children) => ({ ...h(tag, attrs, ...children), namespace: 'http://www.w3.org/2000/svg' });
    const present = (value) => value !== undefined && value !== null && value !== false;

    function setAttribute(node, name, value) {
        if (name === 'key') return;
        if (name.startsWith('on')) node[name] = value ?? null;
        else if (name === 'value' && (node.tagName === 'INPUT' || node.tagName === 'TEXTAREA')) {
            const next = String(value ?? '');
            if (node.value !== next) node.value = next;
        } else if (present(value)) node.setAttribute(name, value === true ? '' : String(value));
        else node.removeAttribute(name);
    }

    function patchNode(node, next) {
        if (!next.tag) {
            const text = String(next);
            if (!node) return document.createTextNode(text);
            if (node.data !== text) node.data = text;
            return node;
        }
        node ??= next.namespace ? document.createElementNS(next.namespace, next.tag) : document.createElement(next.tag);
        const previous = rendered.get(node)?.attrs;
        for (const name of Object.keys(previous ?? {})) {
            if (!Object.hasOwn(next.attrs, name)) setAttribute(node, name);
        }
        for (const [name, value] of Object.entries(next.attrs)) {
            if (name === 'value' || value !== previous?.[name]) setAttribute(node, name, value);
        }
        rendered.set(node, { tag: next.tag, key: next.key, attrs: next.attrs, namespace: next.namespace });
        put(node, ...next.children);
        return node;
    }

    function matchesNode(node, child) {
        if (!child.tag) return node?.nodeType === 3;
        const previous = rendered.get(node);
        return previous?.tag === child.tag && previous.key === child.key && previous.namespace === child.namespace;
    }

    /** Keep matching DOM nodes in place so the browser owns scroll, focus, and any typed text. Keys are local to siblings. */
    function put(el, ...children) {
        if (!el.firstChild && !children.length) return;
        const next = children.flat(Infinity).filter(present);
        if (!el.firstChild) {
            for (const child of next) el.append(patchNode(undefined, child));
            return;
        }
        const old = [...el.childNodes];
        if (old.length === next.length && next.every((child, index) => matchesNode(old[index], child))) {
            for (let index = 0; index < next.length; ++index) patchNode(old[index], next[index]);
            return;
        }

        const keyed = new Map();
        const unkeyed = [];
        for (const node of old) {
            const key = rendered.get(node)?.key;
            if (key === undefined) unkeyed.push(node);
            else keyed.set(key, node);
        }

        let unkeyedIndex = 0;
        const retained = new Set();
        const matches = next.map((child) => {
            const node = child.key === undefined ? unkeyed[unkeyedIndex++] : keyed.get(child.key);
            if (!matchesNode(node, child) || retained.has(node)) return undefined;
            retained.add(node);
            return node;
        });
        for (const node of old) if (!retained.has(node)) node.remove();

        let cursor = el.firstChild;
        for (const [index, child] of next.entries()) {
            const node = patchNode(matches[index], child);
            if (node !== cursor) el.insertBefore(node, cursor);
            cursor = node.nextSibling;
        }
    }

    // ---- colours: one per layer, by its first-seen position in the document -------------------------------------------------------------------------

    const PALETTE = 8;
    const layerClass = (layer) => {
        if (layer === 'code') return 'lc-code';
        const i = state.doc ? M.layerNames(state.doc).indexOf(layer) : 0;
        return `lc-${((i % PALETTE) + PALETTE) % PALETTE}`;
    };
    const chip = (layer, text, attrs = {}) => h('span', { class: `chip ${layerClass(layer)} ${attrs.class || ''}`, ...attrs, }, text ?? layer);

    // ---- state <-> hash ---------------------------------------------------------------------------------------------------------------------------

    // ---- a repository, read on demand -------------------------------------------------------------------------------------------------------------

    let repo;                              // the open source: its reader, what is being read and what failed
    let repoOpening = Promise.resolve();

    function connectRepository(source) {
        const mine = repo = { source, reader: browser.S0CanvasProviders.createRepositoryReader(source, { signal: lifetime.signal }),
            pending: new Map(), failed: new Map(), folds: new Map(), message: 'Opening the repository…' };
        render();
        repoOpening = (async () => {
            const { revisionId, at } = await source.open({ signal: lifetime.signal });
            const doc = M.lazyDoc(revisionId.slice(0, 12), revisionId, { worktree: Boolean(at?.worktree) });
            M.addFolder(doc, '', await mine.reader.folder(''));
            if (repo !== mine) return;
            state.docs = [doc];
            readHash();
            render();
            // Others may be working in the same tree.
            if (at?.worktree && source.peers) {
                mine.peers = [];
                lookAround(mine);
            }
            // A working tree's server may offer to change it.
            if (at?.worktree && source.commands) {
                const offered = await source.commands();
                if (repo !== mine) return;
                mine.editable = offered.some((command) => command.id === 'document.edit' && command.available);
                render();
            }
        })().catch((error) => {
            if (repo !== mine) return;
            mine.message = error.message;
            render();
        });
    }

    // Presence: says where this reader is and asks who else is here, again every `presenceMs` and soon after the open file changes. Nothing of it is
    // recorded, and closing the source withdraws it.
    const whereAmI = () => {
        const edit = repo?.editing;
        if (edit) return edit.to < edit.from ? { path: edit.path } : { path: edit.path, from: edit.from, to: edit.to };
        return state.file ? { path: state.file } : {};
    };

    function lookAround(mine) {
        if (repo !== mine || !mine.peers || mine.looking) return;
        browser.clearTimeout(mine.lookTimer);
        const where = whereAmI();
        mine.told = JSON.stringify(where);
        mine.looking = (async () => {
            try {
                await mine.source.presence(where);
                const { peers, problem } = await mine.source.peers();
                if (repo !== mine) return;
                const changed = JSON.stringify(peers) !== JSON.stringify(mine.peers) || problem !== mine.peersProblem;
                mine.peers = peers;
                mine.peersProblem = problem;
                if (changed) render();
            } catch (error) {
                if (repo !== mine) return;
                const problem = error.code === 'not-offered' ? undefined : error.message;
                const changed = mine.peers.length > 0 || problem !== mine.peersProblem;
                mine.peers = error.code === 'not-offered' ? undefined : [];   // a server started for nobody is not asked again
                mine.peersProblem = problem;
                if (changed) render();
            }
        })().finally(() => {
            mine.looking = undefined;
            if (repo !== mine || !mine.peers) return;
            if (mine.told !== JSON.stringify(whereAmI())) lookAround(mine);
            else if (presenceMs > 0) mine.lookTimer = browser.setTimeout(() => lookAround(mine), presenceMs);
        });
    }

    function peerBar() {
        const problem = repo?.peers && repo.peersProblem;
        if (!repo?.peers?.length && !problem) return null;
        return h('div', { key: 'peers', class: 'foldbar peers' }, problem && h('span', { class: 'muted', title: problem }, 'Who else is here cannot be fully read. '),
            repo.peers.length > 0 && h('span', { class: 'muted' }, 'Also here: '),
            repo.peers.map((peer) => {
                const lines = peer.from ? `:${peer.from}${peer.to > peer.from ? `-${peer.to}` : ''}` : '';
                const what = `${peer.actor} · ${peer.path ?? peer.target}${lines}${peer.source === 'claim' ? ` · claimed to ${peer.mode}` : ''}`;
                return h('button', { class: 'btn small', disabled: !peer.path, title: peer.source === 'claim' ? 'A live claim in the review log' : 'Open in another session now',
                    onclick: () => set({ file: peer.path, reading: false }) }, what);
            }));
    }

    function disconnectRepository() {
        browser.clearTimeout(repo?.lookTimer);
        repo?.source.close?.();
        repo = undefined;
    }

    /** Reads once and renders when it arrives. A failure stays until the reader asks again. */
    function readOnce(key, work) {
        const mine = repo;
        if (!mine || mine.pending.has(key) || mine.failed.has(key)) return;
        mine.pending.set(key, work(mine.reader)
            .catch((error) => { mine.failed.set(key, error.message); })
            .finally(() => {
                mine.pending.delete(key);
                if (repo === mine) render();
            }));
    }

    async function listFolder(reader, doc, folder) {
        if (!doc.lazy.folders.has(folder)) M.addFolder(doc, folder, await reader.folder(folder));
    }
    const needFolder = (folder) => { const doc = state.doc; readOnce(`dir:${folder}`, (reader) => listFolder(reader, doc, folder)); };
    function needFile(path) {
        const doc = state.doc;
        readOnce(`file:${path}`, async (reader) => {
            const parts = path.split('/');
            for (let i = 1; i < parts.length; ++i) await listFolder(reader, doc, parts.slice(0, i).join('/'));
            const file = doc.turns[0].files[path];
            if (!file) throw new Error(`The commit has no file ${path}`);
            if (file.text === undefined) M.addContent(doc, path, await reader.file(path, file.textId));
        });
    }

    // Editing a working tree (src/commands.js). `repo.editing` is the one change being written: its lines and the text typed, the confirmation the server
    // asks for while there is one, and what it answered.
    function startEdit(path, from, to) {
        const lines = M.fileLines(state.doc, state.turn, path);
        const original = lines.slice(from - 1, to).map((line) => line.replace(/\r$/, '')).join('\n');
        repo.editing = { path, from, to, textId: turn().files[path].textId, original, draft: original, asked: null, busy: false, message: '' };
        set({ file: path, reading: false });
    }

    async function reviewEdit() {
        const mine = repo, edit = mine.editing, doc = state.doc;
        edit.busy = true;
        edit.message = '';
        render();
        const request = browser.S0Commands.replaceLines(edit.path, edit.textId, edit.from, edit.to, edit.draft);
        try {
            const answer = await browser.S0Commands.perform(mine.source, 'document.edit', request, (summary) => new Promise((answered) => {
                edit.asked = { title: summary.title, answer: (yes) => { edit.asked = null; answered(yes); render(); } };
                render();
            }));
            if (repo !== mine || mine.editing !== edit) return;
            if (answer?.written === false) {
                edit.message = 'Recorded, but the file changed before it could be written, and was left as it is. Reload to see it.';
            } else if (answer) {
                M.forgetContent(doc, answer.path, answer.textId);
                mine.folds.clear();
                mine.editing = null;
                mine.saved = answer.path;
                for (const path of answer.recovered ?? []) M.forgetContent(doc, path);
            }
        } catch (error) {
            edit.message = error.message;
        } finally {
            edit.busy = false;
            if (repo === mine) render();
        }
    }

    function editPanel(edit) {
        const where = edit.to < edit.from ? `before line ${edit.from}` : edit.from === edit.to ? `line ${edit.from}` : `lines ${edit.from}-${edit.to}`;
        const cancel = () => {
            edit.asked?.answer(false);
            repo.editing = null;
            render();
        };
        const parts = [h('h3', { key: 'what' }, `Change ${where} of ${edit.path}`)];
        if (edit.asked) {
            parts.push(h('p', { key: 'ask', role: 'alert' }, edit.asked.title),
                h('p', { key: 'was', class: 'muted' }, 'It holds:'), h('pre', { key: 'before' }, edit.original),
                h('p', { key: 'will', class: 'muted' }, 'It will hold:'), h('pre', { key: 'after' }, edit.draft),
                h('div', { key: 'confirm', class: 'foldbar' },
                    h('button', { class: 'btn', onclick: () => edit.asked.answer(true) }, 'Apply'),
                    h('button', { class: 'btn', onclick: () => edit.asked.answer(false) }, 'Back')));
        } else {
            parts.push(h('textarea', { key: 'draft', 'aria-label': `New text of ${where}`, spellcheck: 'false', rows: Math.min(30, edit.draft.split('\n').length + 1),
                    value: edit.draft, oninput: (e) => { edit.draft = e.currentTarget.value; } }),
                h('div', { key: 'actions', class: 'foldbar' },
                    h('button', { class: 'btn', disabled: edit.busy, onclick: reviewEdit }, 'Review change'),
                    h('button', { class: 'btn', onclick: cancel }, 'Cancel')));
        }
        if (edit.message) parts.push(h('p', { key: 'message', role: 'status' }, edit.message));
        return h('section', { key: 'edit', class: 'editpanel' }, parts);
    }

    /** Resolves when the repository is open and nothing it was asked for is still being read. */
    async function settled() {
        await repoOpening;
        while (repo?.pending.size || repo?.looking) await Promise.all([...repo.pending.values(), repo.looking]);
    }

    // Folding (src/fold-model.js): the source plans the view; `state.folds` is the reader's actions on it, per file. A level of '' is the plain source.
    const foldLevels = [['', 'full'], ['declarations', 'declarations'], ['signatures', 'context'], ['names', 'names'], ['line', 'one line']];
    const scopeLevels = [['line', 'Line'], ['names', 'Names'], ['signatures', 'Context'], ['declarations', 'Decls'], ['full', 'Full']];
    const applyScopes = [['target', 'the scope'], ['children', 'its children'], ['subtree', 'all inside it']];
    const actionsOn = (path) => state.folds.filter((entry) => entry.path === path);

    /** The open file folded by the source, or null with what to say while there is none. */
    function foldedView(path, level = state.fold) {
        const mine = repo;
        const actions = actionsOn(path).map((entry) => entry.action);
        const key = `fold:${JSON.stringify([path, level, actions])}`;
        if (mine.folds.has(key)) return { view: mine.folds.get(key) };
        const { text } = turn().files[path];
        readOnce(key, async () => {
            mine.folds.set(key, await mine.source.fold({ path, text, level, structure: true,
                requests: actions.map((action) => Fold.foldActionInput(path, action)), signal: lifetime.signal }));
        });
        return { view: null, message: mine.failed.get(key) ?? 'Folding…' };
    }

    function addFold(path, view, action) {
        if (actionsOn(path).length >= 64) return;   // what one folding request takes
        set({ folds: [...state.folds, { path, action, range: Fold.rangeFor(view, action.target), parents: Fold.parentTargets(view, action.target) }] });
    }

    function keepFolds(path, kept) {
        set({ folds: [...state.folds.filter((entry) => entry.path !== path), ...kept] });
    }

    const choice = (label, entries, selected, onchange) => h('select', { 'aria-label': label, onchange: (e) => onchange(e.currentTarget.value) },
        entries.map(([value, text]) => h('option', { key: value, value, selected: value === selected }, text)));

    function foldBar(path) {
        const actions = actionsOn(path);
        return h('div', { key: 'foldbar', class: 'foldbar' },
            h('label', null, 'Show ', choice('Folding level', foldLevels, state.fold, (fold) => set({ fold, folds: [] }))),
            state.fold ? [
                h('label', null, ' Apply a level to ', choice('Apply a level to', applyScopes, state.foldApply, (foldApply) => set({ foldApply }))),
                h('button', { class: 'btn small', title: 'Undo the last folding change', disabled: !actions.length,
                    onclick: () => keepFolds(path, Fold.foldBackActions(actions, actions.length - 1, path)) }, 'Undo'),
                h('button', { class: 'btn small', title: 'Fold the file back to its summary', disabled: !actions.length,
                    onclick: () => keepFolds(path, Fold.foldBackFileActions(actions, path)) }, 'Fold back')] : null);
    }

    function foldedRows(path, view, sel) {
        const setLevel = (target, level, scope) => addFold(path, view, { kind: 'setFoldLevel', target, level, scope });
        const reveal = (target) => addFold(path, view, { kind: 'revealSourceRange', target });
        return Fold.foldRows(view).map((entry, i) => {
            if (entry.kind === 'notice') return h('p', { key: `notice:${i}`, class: 'muted' }, entry.text);
            const { control, first, last, holder } = entry;
            const block = M.blockAt(state.doc, state.turn, path, first);
            const open = () => (control?.kind === 'level' ? setLevel(control.target, 'full', 'target') : reveal(entry.range));
            const menu = (event) => {
                if (String(window.getSelection())) return;
                const revision = turn().files[path]?.revisionId;
                Ref.menu(event, [{ label: 'Copy block reference', run: () => Ref.copy(Ref.reference(path, holder.target, holder.first, holder.last, revision)) }]);
            };
            return h('div', { key: `${entry.kind}:${first}-${last}`, class: `line foldline ${block && block.id === sel.block?.id ? 'sel' : ''}`,
                    'data-line': first, oncontextmenu: menu },
                h('span', { class: 'ln' }, entry.label), h('span', { class: 'gut' }, ''),
                entry.kind === 'fold' ? h('button', { class: 'foldrow', title: `Open lines ${entry.lines}`, onclick: open }, `▸ ${entry.text || entry.row.target}`)
                    : h('code', { onclick: block ? () => set({ block: block.id }) : undefined }, entry.text || ' '),
                control?.kind === 'level' ? choice(`Summary level for ${control.name}`, scopeLevels, control.level,
                    (level) => setLevel(control.target, level, state.foldApply)) : null);
        });
    }

    // The root of the view (docs/FOLDING.md 11.2a): this file, a folder or the whole project. A folder or the project is one folded canvas anchored there, the
    // library's root fold over the files this page has listed, drawn as folder rows, file rows and each shown file's own numbered lines. The raw view is the text
    // of the same request: what an agent is given.
    const roots = [['file', 'This file'], ['folder', 'Folder'], ['project', 'Whole project']];
    const rawBudgets = [['0', 'None'], ['16384', '16 KiB'], ['65536', '64 KiB'], ['262144', '256 KiB']];
    const rootBases = [['', 'Auto'], ['names', 'Names'], ['signatures', 'Context'], ['declarations', 'Decls'], ['full', 'Full']];
    const rowLevels = [['', 'Auto'], ...scopeLevels];
    // One request holds at most 4096 documents and 1 MiB (the tool's limits); texts take 600 KiB of it. Reading and listing go on a step at a time.
    const rootMaxFiles = 4096, rootTextBytes = 600 * 1024, rootStep = { files: 48, folders: 64 };

    /** The text of the open file as the agent reads it, or what to say instead while there is none. */
    function rawFile(path, t) {
        const file = t.files[path];
        if (file?.binary) return { note: 'Binary file: no text to show.' };
        if (file?.oversized) return { note: 'This file is too large to show.' };
        if (repo?.failed.get(`file:${path}`)) return { note: repo.failed.get(`file:${path}`) };
        if (file?.text === undefined) return { note: 'Not read yet.', unread: true };
        if (state.doc.lazy && repo?.source.fold) {
            const folded = foldedView(path, state.fold || 'full');
            if (!folded.view) return { note: folded.message };
            return { text: folded.view.rendered ?? M.fileLines(state.doc, state.turn, path).join('\n') };
        }
        return { text: M.fileLines(state.doc, state.turn, path).join('\n') };
    }

    const rootActive = () => Boolean(state.doc?.lazy && repo?.source.fold && state.root !== 'file');
    /** The folder the view is anchored at, without a trailing slash; `''` is the project. */
    const rootAt = () => (state.root === 'project' ? '' : state.rootPath);
    const parentOf = (path) => path.slice(0, Math.max(0, path.lastIndexOf('/')));
    const rootPrefix = () => (rootAt() ? rootAt() + '/' : '');

    const utf8 = new TextEncoder();
    const textStamps = new WeakMap();
    let textSerial = 0;
    /** What a file's text costs in a request (its JSON, in UTF-8 bytes) and a serial that changes with the text, so a cache key never mistakes one text for another. */
    function textStamp(file) {
        let stamp = textStamps.get(file);
        if (stamp?.text !== file.text) textStamps.set(file, stamp = { text: file.text, bytes: utf8.encode(JSON.stringify(file.text)).length, serial: ++textSerial });
        return stamp;
    }

    /** The listed files under the root, as the request's documents: a read file with its text (while the request has room), the rest by name alone.
     *  `dropped` counts the listed files past what one request holds, `stamps` names the texts sent. */
    function rootDocuments(t) {
        const prefix = rootPrefix();
        let bytes = 0;
        const listed = Object.keys(t.files).filter((path) => path.startsWith(prefix)).sort();
        const stamps = [];
        const documents = listed.slice(0, rootMaxFiles).map((path) => {
            const file = t.files[path];
            const stamp = typeof file.text === 'string' && !file.binary && !file.oversized ? textStamp(file) : null;
            if (stamp && bytes + stamp.bytes <= rootTextBytes) {
                bytes += stamp.bytes;
                stamps.push([path, stamp.serial]);
                return { path, text: file.text };
            }
            stamps.push([path]);
            return { path };
        });
        return { documents, stamps, dropped: listed.length - documents.length };
    }

    /** The folders under the root that a listing named and this page has not listed yet. */
    function rootUnlisted() {
        const lazy = state.doc.lazy, prefix = rootPrefix();
        return [...lazy.folders.values()].flatMap((listing) => listing.dirs).filter((dir) => !lazy.folders.has(dir) && (dir + '/').startsWith(prefix));
    }

    /**
     * The root's folded answer, or the last one while files and folders it asked for are being read (so a burst of reads is one request after them, not one each).
     * `rootLast` keeps what was drawn, for the same root only; a request that failed shows its message, never the last answer.
     */
    function rootView(t) {
        const mine = repo, root = rootAt();
        const { documents, stamps, dropped } = rootDocuments(t);
        const key = 'root:' + JSON.stringify([root, state.rootBase, state.rootSets, state.rootBudget, stamps]);
        if (mine.folds.has(key)) return { answer: (mine.rootLast = { root, answer: mine.folds.get(key) }).answer, dropped };
        const reading = [...mine.pending.keys()].some((name) => name.startsWith('file:') || name.startsWith('dir:'));
        if (!reading) {
            const request = Fold.rootRequest({ root, base: state.rootBase, sets: state.rootSets, documents, budget: state.rootBudget });
            readOnce(key, async () => { mine.folds.set(key, await mine.source.fold({ ...request, signal: lifetime.signal })); });
        }
        const failed = mine.failed.get(key);
        return { answer: !failed && mine.rootLast?.root === root ? mine.rootLast.answer : null, message: failed ?? 'Folding…', dropped };
    }

    /** Reads the listed files the answer asked for and lists the folders under the root, within what this page has so far allowed (a step more with Read more). Returns what is still held back. */
    function readForRoot(t, answer) {
        const mine = repo;
        const files = (mine.rootFiles ??= new Set()), dirs = (mine.rootDirs ??= new Set());
        mine.rootCap ??= { ...rootStep };
        const wanted = Fold.unreadPaths(answer).filter((path) => t.files[path] && t.files[path].text === undefined && !t.files[path].binary && !t.files[path].oversized);
        const folders = rootUnlisted();
        if (!state.doc.lazy.folders.has(rootAt())) needFolder(rootAt());
        for (const path of wanted) if (!files.has(path) && files.size < mine.rootCap.files) { files.add(path); needFile(path); }
        for (const dir of folders) if (!dirs.has(dir) && dirs.size < mine.rootCap.folders) { dirs.add(dir); needFolder(dir); }
        return { files: wanted.filter((path) => !files.has(path)).length, folders: folders.filter((dir) => !dirs.has(dir)).length };
    }

    function moreForRoot() {
        repo.rootCap = { files: (repo.rootCap?.files ?? 0) + rootStep.files, folders: (repo.rootCap?.folders ?? 0) + rootStep.folders };
        render();
    }

    /** One level on a folder or a file, or a range of a file: it joins the reader's own levels, which later ones override. */
    function setRoot(entry) {
        set({ rootSets: Fold.setRootLevel(state.rootSets, entry) });
    }

    function rootRows(answer, t, sel) {
        const mine = repo, top = rootAt() ? rootAt().split('/').length : 0;
        const explicit = (target) => state.rootSets.find((entry) => entry.target === target)?.fold ?? '';
        const levelChoice = (path, apply) => choice(`Level for ${path}`, rowLevels, explicit(path),
            (level) => setRoot({ target: path, fold: level, ...(apply ? { apply } : {}) }));
        return Fold.rootEntries(answer).map((entry, i) => {
            const pad = `padding-left:${Math.max(0, entry.depth - top) * 14}px`;
            const key = `${entry.kind}:${i}:${entry.path}`;
            if (entry.kind === 'notice') return h('p', { key, class: 'muted', style: pad }, entry.text);
            if (entry.kind === 'run' || entry.kind === 'more') return h('div', { key, class: 'line foldline rootrun', 'data-path': entry.path },
                h('span', { class: 'ln' }, ''), h('span', { class: 'gut' }, ''), h('code', { class: 'muted', style: pad }, entry.text));
            if (entry.kind === 'unread') {
                const file = t.files[entry.path];
                const why = file?.binary ? 'binary file' : file?.oversized ? 'too large to show' : mine.failed.get(`file:${entry.path}`)
                    ?? (file?.text !== undefined ? 'left out: this request holds 600 KiB of text' : 'not read yet');
                return h('div', { key, class: 'line foldline rootunread', 'data-path': entry.path }, h('span', { class: 'ln' }, ''), h('span', { class: 'gut' }, ''),
                    h('code', { class: 'muted', style: pad }, `(${why})`));
            }
            if (entry.kind === 'folder' || entry.kind === 'file') {
                const folder = entry.kind === 'folder', isRoot = entry.path === './';
                const toggle = () => setRoot({ target: entry.path, fold: entry.open ? 'line' : folder ? 'names' : 'full' });
                return h('div', { key, class: `line foldline root${entry.kind}`, 'data-path': entry.path },
                    h('span', { class: 'ln' }, ''), h('span', { class: 'gut' }, ''),
                    h('button', { class: 'foldrow', style: pad, title: entry.open ? 'Fold this back' : 'Open this', ...(isRoot ? { disabled: true } : { onclick: toggle }) },
                        `${entry.open ? '▾' : '▸'} ${folder ? entry.text : entry.name}`),
                    h('span', { class: 'rootctl' },
                        isRoot ? null : h('button', { class: 'btn small', title: folder ? 'Make this folder the root of the view' : 'Open this file as the root',
                            onclick: () => (folder ? set({ root: 'folder', rootPath: entry.path.slice(0, -1) }) : set({ root: 'file', file: entry.path, reading: false })) }, 'Root'),
                        levelChoice(entry.path, folder ? 'subtree' : undefined)));
            }
            const first = entry.kind === 'source' ? entry.line : entry.first;
            const block = M.blockAt(state.doc, state.turn, entry.path, first);
            const selected = block && block.id === sel.block?.id ? 'sel' : '';
            if (entry.kind === 'fold') {
                // The fold of a whole file names the file; one inside it names a scope, which a request qualifies by the file.
                const named = entry.target === entry.path ? entry.path : entry.target.startsWith(entry.path + '#') ? entry.target : `${entry.path}#${entry.target}`;
                const reveal = () => setRoot(Fold.rangePattern.test(entry.target) || !entry.target ? { reveal: `${entry.path}#${entry.first}-${entry.last}` } : { target: named, fold: 'full' });
                return h('div', { key, class: `line foldline ${selected}`, 'data-path': entry.path, 'data-line': entry.first },
                    h('span', { class: 'ln' }, entry.first === entry.last ? String(entry.first) : `${entry.first}–${entry.last}`), h('span', { class: 'gut' }, ''),
                    h('button', { class: 'foldrow', style: pad, title: `Open lines ${entry.first}-${entry.last}`, onclick: reveal }, `▸ ${entry.text || entry.target}`));
            }
            return h('div', { key, class: `line foldline ${selected}`, 'data-path': entry.path, 'data-line': entry.line },
                h('span', { class: 'ln' }, entry.line), h('span', { class: 'gut' }, ''),
                h('code', { style: pad, onclick: block ? () => set({ file: entry.path, block: block.id }) : undefined }, entry.text || ' '));
        });
    }

    /** The folded canvas of the root, or the text of the same request when the reader asked for the raw view. */
    function rootPane(t, sel) {
        const { answer, message, dropped } = rootView(t);
        if (!answer) return [h('p', { key: 'folding', class: 'muted', role: 'status' }, message)];
        const held = readForRoot(t, answer);
        const bar = held.files || held.folders ? h('div', { key: 'rootmore', class: 'foldbar' },
            h('span', { class: 'muted' }, `${held.files} files not read yet, ${held.folders} folders not listed.`),
            h('button', { class: 'btn small', onclick: moreForRoot }, 'Read more')) : null;
        const over = dropped ? h('p', { key: 'rootover', class: 'muted', role: 'status' },
            `${dropped} listed files are left out: one view holds ${rootMaxFiles}. Choose a folder as the root to see them.`) : null;
        const shown = state.raw ? [h('section', { key: 'rootraw', class: 'rawfile', 'data-root': rootAt() || '.' }, h('pre', { class: 'rawcanvas' }, answer.rendered ?? ''))]
            : rootRows(answer, t, sel);
        return [bar, over, ...shown];
    }

    /** What the Copy button puts on the clipboard: the text of what the view shows. */
    function rawText(t) {
        if (rootActive()) return rootView(t).answer?.rendered ?? '';
        return rawFile(state.file, t).text ?? '';
    }

    /** Canvas or raw, then the root of the view (this file, a folder, the project) with its base level and budget: one bar at the top of the code pane. */
    function viewBar(t) {
        const pressed = (on) => ({ 'aria-pressed': String(on) });
        const rooted = state.doc.lazy && repo?.source.fold;
        const folderRoot = rootActive();
        const choose = (value) => {
            if (value === 'folder') set({ root: 'folder', rootPath: state.rootPath || parentOf(state.file || '') });
            else set({ root: value });
        };
        return h('div', { key: 'viewbar', class: 'foldbar viewbar' },
            h('span', { class: 'seg', role: 'group', 'aria-label': 'Presentation' },
                h('button', { class: `btn small ${state.raw ? '' : 'on'}`, ...pressed(!state.raw), title: 'Blocks, folds and layers', onclick: () => set({ raw: '' }) }, 'Canvas'),
                h('button', { class: `btn small ${state.raw ? 'on' : ''}`, ...pressed(Boolean(state.raw)), title: 'The canvas as text, as an agent reads it',
                    onclick: () => set({ raw: '1' }) }, 'Raw')),
            rooted ? h('span', { class: 'seg', role: 'group', 'aria-label': 'Root of the view' }, roots.map(([value, label]) =>
                h('button', { key: value, class: `btn small ${state.root === value ? 'on' : ''}`, ...pressed(state.root === value), title: 'The root of the folded canvas',
                    onclick: () => choose(value) }, label))) : null,
            folderRoot && state.root === 'folder' ? [h('code', { key: 'at', class: 'muted', title: 'The folder the view is anchored at' }, rootAt() + '/'),
                h('button', { key: 'up', class: 'btn small', title: 'Anchor at the folder above',
                    onclick: () => (parentOf(rootAt()) ? set({ rootPath: parentOf(rootAt()) }) : set({ root: 'project' })) }, 'Up')] : null,
            folderRoot ? [h('label', { key: 'base', class: 'muted' }, ' Everything at ', choice('Level of everything under the root', rootBases, state.rootBase, (rootBase) => set({ rootBase }))),
                h('label', { key: 'budget', class: 'muted' }, ' Budget ', choice('Project budget', rawBudgets, String(state.rootBudget), (value) => set({ rootBudget: Number(value) })))] : null,
            state.raw ? h('button', { class: 'btn small', title: 'Copy this text', onclick: () => browser.navigator?.clipboard?.writeText(rawText(t)) }, 'Copy') : null);
    }

    /** The raw canvas text of the open file. */
    function rawPane(path, t) {
        const one = rawFile(path, t);
        return [h('section', { key: `raw:${path}`, class: 'rawfile', 'data-file': path },
            one.text !== undefined ? h('pre', { class: 'rawcanvas' }, one.text) : h('p', { class: 'muted', role: 'status' }, one.note))];
    }

    /** What the code pane says instead of lines, for a repository's file. */
    function fileNote(path) {
        if (!path) return 'Open a file from the tree.';
        const failed = repo?.failed.get(`file:${path}`);
        if (failed) return failed;
        const file = turn().files[path];
        if (file?.binary) return 'Binary file: no text to show.';
        if (file?.oversized) return 'This file is too large to show.';
        return file?.text === undefined ? 'Loading…' : '';
    }

    function writeHash() {
        if (!route) return;
        const p = new URLSearchParams();
        if (hasContextRoute() && state.doc) p.set('document', state.doc.name);
        else if (state.docIdx) p.set('doc', state.docIdx);
        p.set('turn', state.turn);
        if (focusMode === 'pinned' && cutPin) p.set('pin', cutPin);
        const exactSource = focusSource ?? pendingFocusSource;
        if (exactSource && (focusMode === 'held' || focusMode === 'pinned')) {
            p.set('sourceDocument', exactSource.id);
            p.set('sourceVersion', exactSource.version);
        }
        if (focusMode === 'following' || focusMode === 'held') {
            p.set('follow', JSON.stringify(focusSelector));
            if (focusMode === 'held') p.set('held', '1');
        }
        p.set('centre', state.centre);
        if (state.page) p.set('page', state.page);
        if (savedTranscript) p.set('transcript', savedTranscript.key);
        const touch = replay?.lanes[replay.lane]?.[replay.position];
        if (replay?.bookmark) p.set('replay', replay.bookmark);
        else if (touch) p.set('replay', `${replay.publication}/${touch.id}`);
        else if (replay) p.set('replay', replay.publication);
        if (state.file) p.set('file', state.file);
        if (state.block) p.set('block', state.block);
        if (state.item) p.set('item', state.item);
        if (state.item && state.a) p.set('a', state.a);
        if (state.fix) p.set('fix', state.fix);
        if (state.trace) p.set('trace', state.trace);
        if (state.unified) p.set('unified', state.unified);
        if (state.raw) p.set('raw', '1');
        if (state.raw && state.root === 'file' && state.fold) p.set('level', state.fold);
        if (state.root !== 'file') {   // the root of the view and what shapes its text: the folder, the level of everything, the reader's levels and the budget
            p.set('root', state.root);
            if (state.root === 'folder' && state.rootPath) p.set('at', state.rootPath);
            if (state.rootBase) p.set('base', state.rootBase);
            if (state.rootBudget) p.set('budget', state.rootBudget);
            if (state.rootSets.length) p.set('sets', JSON.stringify(state.rootSets));
        }
        const next = '#' + p.toString();
        if (routeHash() !== next) route.replace(next);
    }

    function contextLink() {
        // A repository's document holds what has been read, so its link names the file and block, not a document to check it against.
        if (state.doc.lazy) return '#' + new URLSearchParams({ turn: 0, ...(state.file ? { file: state.file } : {}), ...(state.block ? { block: state.block } : {}) });
        const p = new URLSearchParams({ document: state.doc.name, turn: state.turn });
        if (focusMode === 'pinned' && cutPin) {
            p.set('pin', cutPin);
            if (focusSource) {
                p.set('sourceDocument', focusSource.id);
                p.set('sourceVersion', focusSource.version);
            }
        }
        const block = state.block && M.resolveId(state.doc, state.turn, state.block);
        if (block?.status === 'live') {
            p.set('block', block.block.id);
            p.set('file', block.block.path);
        } else if (state.file && Object.hasOwn(turn().files, state.file)) p.set('file', state.file);
        const item = findItem(state.item);
        if (item && !item.virtual) {
            p.set('item', state.item);
            if (state.centre === 'code') p.set('centre', 'code');
        } else if (state.centre !== 'code' && Object.hasOwn(turn().layers, state.centre)) p.set('centre', state.centre);
        return '#' + p.toString();
    }

    function validateContext(p) {
        const pin = p.get('pin');
        if (p.has('frontier') || (p.has('pin') && (!pin || pin !== cutPin))) return 'Pin unavailable';
        if (p.has('sourceDocument') || p.has('sourceVersion')) {
            const source = sourceReceipt(p.get('sourceDocument'), p.get('sourceVersion'));
            const current = pendingFocusSource ?? focusSource;
            if (!source || source.id !== current?.id || source.version !== current.version) return 'Source publication unavailable';
        }
        if (!state.doc) return 'Document unavailable';
        const number = p.get('turn');
        if (number !== null && (!/^(0|[1-9][0-9]*)$/.test(number) || !state.doc.turnNumbers.includes(Number(number))))
            return 'Turn unavailable';
        if (p.has('file') && !Object.hasOwn(turn().files, state.file)) return 'File unavailable';
        if (p.has('block')) {
            const resolved = M.resolveId(state.doc, state.turn, state.block);
            if (resolved.status !== 'live') return 'Block unavailable';
            if (state.file && state.file !== resolved.block.path) return 'Block unavailable in the named file';
            state.file = resolved.block.path;
        }
        if (p.has('item')) {
            // Two items of one layer with the same id share a key: opening either would be a guess.
            if (Object.keys(turn().layers).some((layer) => layerItems(layer).filter((it) => M.itemKey(layer, it) === state.item).length > 1))
                return 'Item ambiguous';
            const selected = findItem(state.item);
            if (!selected || selected.virtual || (p.has('centre') && state.centre !== 'code' && state.centre !== selected.layer))
                return 'Item unavailable';
            if (!p.has('centre')) state.centre = selected.layer;
        }
        if (state.centre !== 'code' && !Object.hasOwn(turn().layers, state.centre)) return 'Layer unavailable';
        return '';
    }

    function readHash() {
        const p = new URLSearchParams(routeHash().slice(1));
        const named = isContextRoute(p);
        contextProblem = '';
        const document = p.get('document');
        state.docIdx = named ? state.docs.findIndex((doc) => doc.name === document)
            : Math.min(Number(p.get('doc') || 0), Math.max(0, state.docs.length - 1));
        state.doc = state.docs[state.docIdx] || null;
        state.page = named ? '' : p.get('page') || '';
        state.turn = state.doc ? M.pickTurn(state.doc.turnNumbers, p.get('turn')) : 0;
        state.centre = p.get('centre') || 'code';
        state.file = p.get('file') || '';
        state.block = p.get('block') || '';
        state.item = p.get('item') || '';
        state.a = Number(p.get('a') || 0);
        state.fix = p.get('fix') || '';
        state.trace = p.get('trace') || '';
        state.unified = named ? '' : p.get('unified') || '';
        state.raw = p.get('raw') === '1' ? '1' : '';
        if (state.raw) {
            const level = p.get('level') || '';
            state.fold = foldLevels.some(([value]) => value === level) ? level : '';
        }
        state.root = roots.some(([value]) => value === p.get('root')) ? p.get('root') : 'file';
        state.rootPath = state.root === 'folder' && Fold.validFolder(p.get('at')) ? p.get('at') : '';
        state.rootBase = rootBases.some(([value]) => value && value === p.get('base')) ? p.get('base') : '';
        state.rootBudget = state.root !== 'file' && rawBudgets.some(([value]) => value === p.get('budget')) ? Number(p.get('budget')) : 0;
        state.rootSets = state.root !== 'file' ? Fold.parseRootSets(p.get('sets')) : [];
        if (named) {
            contextProblem = state.docs.findLastIndex((doc) => doc.name === document) !== state.docIdx
                ? 'Document ambiguous' : validateContext(p);
            if (contextProblem) Object.assign(state, documentView(), { doc: null, docIdx: -1 });
        }
    }

    function set(patch, fromActivity = false) {
        if (!fromActivity) {
            holdFocus();
            stopReplay();
        }
        if ('centre' in patch) state.page = '';
        Object.assign(state, patch);
        if ('docIdx' in patch) state.doc = state.docs[state.docIdx];
        render();
    }

    /** Select a block and open the file it lives in at this turn (through merges), so choosing it anywhere shows it in the code. */
    /** The context menu of a block of this turn. Selected text keeps the browser's own menu. */
    function blockMenu(event, block) {
        if (String(window.getSelection())) return;
        const path = block.path;
        const target = Ref.targetOf(M.blocksOf(state.doc, state.turn, path), block);
        const items = [{ label: 'Copy block reference', run: () => Ref.copy(block.reference ?? Ref.reference(path, target, block.first, block.last, turn().files[path]?.revisionId)) }];
        const link = new URLSearchParams({ ...(state.doc.lazy ? {} : { document: state.doc.name }), turn: state.turn, block: block.id, file: path });
        if (route) items.push({ label: 'Copy link to block', run: () => Ref.copy(new URL('#' + link, window.location.href).href) });
        if (state.doc.lazy && repo?.editable) items.push({ label: 'Edit these lines…', run: () => startEdit(path, block.first, block.last) });
        Ref.menu(event, items);
    }

    function selectBlock(id) {
        const r = M.resolveId(state.doc, state.turn, id);
        set(r.block ? { block: id, file: r.block.path } : { block: id });
    }

    // ---- loading ----------------------------------------------------------------------------------------------------------------------------------

    const replayPath = /(?:^|\/)canvas-replay\.json$/;
    const replayId = /^[0-9a-f]{40}$/;
    const maxReplayBytes = 64 * 1024 * 1024;
    let replay;
    let replayTimer;

    function replayRecording(file) {
        if ((file.size ?? file.text.length) > maxReplayBytes) throw new Error('Replay file exceeds 64 MiB.');
        const data = JSON.parse(file.text);
        const sourceEntries = (entries) => Array.isArray(entries)
            && entries.every((entry) => typeof entry?.path === 'string' && typeof entry.text === 'string');
        const history = data?.history ?? [];
        const sourceVersions = data?.sourceVersions;
        if (data?.schema !== 'canvas-replay-1' || typeof data.publication !== 'string' || !replayId.test(data.publication)
            || !sourceEntries(data.entries) || !Array.isArray(history) || !history.every(sourceEntries)
            || !Array.isArray(data.touches) || (sourceVersions !== undefined &&
                (!Array.isArray(sourceVersions) || sourceVersions.length !== history.length + 1
                    || !sourceVersions.every((reference) => sourceReceipt(reference?.id, reference?.version)))))
            throw new Error('Invalid Canvas replay file.');
        const lanes = new Map();
        const ids = new Set();
        for (const row of data.touches) {
            const event = row?.event;
            const payload = event?.payload;
            if (typeof row?.id !== 'string' || !replayId.test(row.id) || ids.has(row.id) || event?.kind !== 'activity.touch@1'
                || typeof event.writer?.namespace !== 'string' || typeof event.writer?.writer !== 'string'
                || typeof payload?.part !== 'string' || !Number.isSafeInteger(payload.attempt) || payload.attempt < 1
                || (payload.section !== undefined && typeof payload.section !== 'string')
                || typeof payload.verb !== 'string' || !Array.isArray(payload.targets) || payload.targets.length === 0
                || !payload.targets.every((target) => target && typeof target === 'object' && !Array.isArray(target))) {
                throw new Error('Invalid activity touch in the Canvas replay file.');
            }
            ids.add(row.id);
            const key = laneKey(event);
            if (!lanes.has(key)) lanes.set(key, []);
            lanes.get(key).push(row);
        }
        const transcripts = browser.S0CanvasProviders.createReplayTranscriptProvider(data.transcripts, data.bodies);
        const layerCut = browser.S0CanvasProviders.validateLayerCut(data.layerCut ?? null);
        if (layerCut && (layerCut.sequence !== sourceVersions?.[0]?.version || layerCut.document !== sourceVersions[0].id))
            throw new Error('Replay layers do not match the archived source.');
        return { entries: data.entries, history, sourceVersions, layerCut,
            layerProblem: typeof data.layerProblem === 'string' ? data.layerProblem : '',
            replay: { publication: data.publication, lanes: [...lanes.values()], lane: 0, position: 0, message: '', transcripts } };

    }

    function load(entries, source = 'the host') {
        if (lifetime.signal.aborted) return;
        const recordings = entries.filter((entry) => replayPath.test(entry.path));
        let recording, loaded;
        try {
            if (recordings.length > 1) throw new Error('Open one Canvas replay file at a time.');
            if (recordings.length) recording = replayRecording(recordings[0]);
            loaded = M.loadEntries(recording?.entries ?? entries);
        } catch (error) {
            showProblems([error.message]);
            return;
        }
        const { problems } = loaded;
        const docs = docsWithLayers(loaded.docs, recording?.layerCut);
        if (recording?.layerProblem) problems.push(recording.layerProblem);
        if (!docs.length && !recording) problems.unshift(`No layers/turn-N.json found in ${source} (${entries.length} files read).`);
        showProblems(problems);
        if (!docs.length && !recording) return;
        disconnectRepository();
        disconnectProvider();
        stopReplay();
        replay = recording?.replay;
        if (replay) {
            replay.sources = [{ docs }, ...recording.history.map((entries) => ({ entries }))];
            recording.sourceVersions?.forEach((reference, index) => { replay.sources[index].reference = reference; });
            replay.matches = new Map();
        }
        const openingSharedContext = !state.docs.length && hasContextRoute();
        state.docs = docs;
        if (!recording && route && !openingSharedContext && source !== 'hash' && source !== 'demo' && source !== 'bundle') route.replace('');
        readHash();
        if (replay) readTranscriptRoute();
        if (replay && !readReplayRoute() && !hasContextRoute() && replay.lanes.length) seekReplay(0, 0);
        else render();
        if (replay && savedTranscript) return syncTranscript();
    }

    function showProblems(problems) {
        const box = part('problems');
        box.hidden = !problems.length;
        put(box, ...problems.slice(0, 20).map((p) => h('div', null, p)), problems.length > 20 ? h('div', null, `… and ${problems.length - 20} more`) : null);
    }

    let providerReader;
    let providerTimer;
    let providerPending;
    let providerEverOpened = false;
    let providerFailures = 0;   // reads in a row that failed, for a source nothing polls
    let savedTranscript;
    let transcriptNeedsProbe = false;

    let focusMode = 'free';
    let focusSelector = null;
    let focusLabel = '';
    let focusRows = [];
    let focusCandidate;
    let focusApplied;
    let focusObserved;
    let focusUpdates = 0;
    let focusSkipped = 0;
    let focusMessage = '';
    let focusLastMove = -Infinity;
    let activityDirty = true;
    let activityEpoch = 0;
    let tipDocs = [];
    let tipSourceDocs = [];
    let tipLayerCut;
    let layerProblem = '';
    const sourcesWithoutLayers = new WeakMap();

    function docsWithLayers(docs, cut) {
        // Apply placements only to the single source that supplied this cut.
        if (docs.length !== 1 || !cut || !Object.keys(cut.layers).length) return docs;
        const layered = M.overlayLayers(docs[0], cut.layers);
        sourcesWithoutLayers.set(layered, docs[0]);
        return [layered];
    }

    function clearMissingLayerSelection() {
        if (!state.doc || state.centre === 'code') return;
        const layers = M.turnOf(state.doc, state.turn).layers;
        if (!Object.hasOwn(layers, state.centre)) Object.assign(state, { centre: 'code', item: '', fix: '', trace: '', unified: '' });
        else if (state.item && !(layers[state.centre] || []).some((item) => M.itemKey(state.centre, item) === state.item))
            Object.assign(state, { item: '', fix: '', trace: '', unified: '' });
    }
    let focusSource;
    let pendingFocusSource;
    let currentFrontier;
    let cutPin;
    const pinFromRoute = () => new URLSearchParams(routeHash().slice(1)).get('pin');
    let requestedPin;
    // What is read: the provider, or one pinned cut of it (`readerPin`).
    let source = provider;
    let readerPin = null;
    let stagedCut;
    let stagedStreams;
    let pinnedUpdates = 0;
    let unpinnedUpdates = 0;
    let showPinnedUpdates = false;

    function setFocus(selector, label = '', mode = selector ? 'following' : 'free', write = true) {
        focusMode = mode;
        focusSelector = selector;
        focusLabel = label;
        focusCandidate = undefined;
        focusApplied = undefined;
        focusObserved = undefined;
        focusUpdates = 0;
        focusSkipped = 0;
        unpinnedUpdates = 0;
        focusMessage = '';
        focusLastMove = -Infinity;
        activityDirty = true;
        ++activityEpoch;
        if (mode === 'free') clearFocusSource();
        else if (mode === 'following') pendingFocusSource = undefined;
        if (activityPart && write && state.doc && !lifetime.signal.aborted) writeHash();
        renderActivity();
    }

    function readFocusRoute() {
        if (!activityPart) return;
        const route = new URLSearchParams(routeHash().slice(1));
        try {
            const value = JSON.parse(route.get('follow') ?? 'null');
            if (value && typeof value === 'object' && !Array.isArray(value)) {
                setFocus(value, value.part || value.actor || 'Latest', route.get('held') === '1' ? 'held' : 'following', false);
                return;
            }
        } catch { /* An unavailable selector leaves the viewer free. */ }
        setFocus(null, '', 'free', false);
    }

    function holdFocus() {
        if (focusMode !== 'following') return;
        focusMode = 'held';
        if (state.doc) writeHash();
        renderActivity();
    }

    const laneKey = (event) => JSON.stringify([event.writer.namespace, event.writer.writer, event.payload.part, event.payload.attempt, event.payload.section ?? '']);

    function pinFocus() {
        setFocus(null, '', 'pinned');
        pinnedUpdates = 0;
        showPinnedUpdates = false;
        if (extensions.hasLiveMarks) render();
        else if (state.doc) renderNav();
        renderActivity();
    }

    function unpinFocus() {
        requestedPin = null;
        if (readerPin) {   // only the cut was read: join the source again
            disconnectProvider();
            providerEverOpened = false;
            providerFailures = 0;
            Object.assign(state, documentView(), { docs: [], doc: null, docIdx: 0, page: '' });
            route?.replace('#');
            connectProvider(null);
            return;
        }
        const cut = stagedCut;
        const streams = stagedStreams;
        const updates = pinnedUpdates;
        stagedCut = stagedStreams = undefined;
        setFocus(null);
        if (cut) acceptProviderCut(cut);
        if (streams) acceptStreams(streams);
        if (state.doc) set({ turn: state.doc.turnNumbers.at(-1) });
        unpinnedUpdates = updates;
        renderActivity();
        refreshProvider();
    }

    function requestActivity() {
        const epoch = activityEpoch;
        if (!providerPending) return refreshProvider();
        return providerPending.then(() => {
            if (epoch === activityEpoch && activityDirty && providerReader) return refreshProvider();
        });
    }

    function renderActivity() {
        if (!activityPart) return;
        activityPart.hidden = !state.connection ||
            (!focusRows.length && focusMode === 'free' && !focusMessage && !(currentFrontier && state.doc));
        const action = (id, label, run) => h('button', { key: id, class: 'btn small', 'data-action': id, onclick: run }, label);
        put(activityPart,
            h('span', { role: 'status' }, focusMode === 'held' ? `Held · ${focusLabel}${focusUpdates ? ` · ${focusUpdates} focus update${focusUpdates === 1 ? '' : 's'}` : ''}`
                : focusMode === 'following' ? `Following · ${focusLabel}` : focusMode === 'pinned' ? cutPin ? 'Pinned' : 'Pinned for this session' : ''),
            focusMode === 'pinned' ? action('unpin-focus', 'Unpin', unpinFocus) :
                focusRows.length || focusMode !== 'free' ? action('follow-latest', 'Latest', () => { setFocus({}, 'Latest'); requestActivity(); }) : null,
            focusMode === 'pinned' ? action('pinned-changes', 'Check changes', () => { showPinnedUpdates = true; renderActivity(); })
                : currentFrontier && state.doc ? action('pin-focus', 'Pin', pinFocus) : null,
            focusMode === 'pinned' && showPinnedUpdates ? h('span', { class: 'muted' }, `${pinnedUpdates} visible change${pinnedUpdates === 1 ? '' : 's'} since pin`) : null,
            focusMode === 'free' && unpinnedUpdates ?
                h('span', { class: 'muted' }, `${unpinnedUpdates} visible change${unpinnedUpdates === 1 ? '' : 's'} received while pinned`) : null,
            focusMode === 'held' ? action('resume-follow', 'Resume', () => {
                focusMode = 'following';
                if (pendingFocusSource) clearFocusSource();
                focusUpdates = 0;
                focusLastMove = -Infinity;
                if (state.doc) writeHash();
                requestActivity();
            }) : null,
            (focusMode === 'following' || focusMode === 'held') ? action('unfollow', 'Unfollow', () => setFocus(null)) : null,
            focusMessage ? h('span', { class: 'muted' }, focusMessage) : null,
            focusMode === 'following' && focusSkipped ?
                h('span', { class: 'muted' }, `Skipped ${focusSkipped} focus update${focusSkipped === 1 ? '' : 's'}`) : null,
            focusMode === 'held' && focusUpdates && focusCandidate?.event.subject ?
                h('span', { class: 'muted' }, `Last focus · ${focusCandidate.event.subject}`) : null,
            focusMode === 'pinned' || !focusRows.length ? null : h('details', { key: 'active-now' }, h('summary', null, 'Active now'),
                focusRows.map(({ event }) => {
                    const { actor, part, conversation, verb } = event.payload;
                    return h('button', { key: laneKey(event), class: 'btn small', 'data-lane': part, title: event.time, onclick: () => {
                        const selector = { run: event.writer.namespace, writer: event.writer.writer, part, actor: actor.id,
                            section: event.payload.section ?? '' };
                        if (event.payload.attempt) selector.attempt = event.payload.attempt;
                        if (conversation?.session) selector.session = conversation.session;
                        setFocus(selector, part);
                        requestActivity();
                    } }, `${part} · ${verb}${event.subject ? ` · ${event.subject}` : ''}`);
                })));
    }

    function resolveFocus(target, documents, historical) {
        if (historical && !target.item && !target.revision && !target.textId) return null;
        const matches = [];
        for (const [docIdx, doc] of documents.entries()) {
            if (target.document && doc.name !== target.document) continue;
            for (let i = doc.turns.length - 1; i >= 0; --i) {
                const turn = doc.turns[i];
                if (target.item) {
                    for (const [layer, items] of Object.entries(turn.layers)) {
                        for (const found of items.filter((item) => item.id === target.item || M.itemKey(layer, item) === target.item))
                            matches.push({ ...documentView(), docIdx, turn: turn.turn, centre: layer, item: M.itemKey(layer, found) });
                    }
                    if (matches.some((match) => match.docIdx === docIdx)) break;
                    continue;
                }
                const file = Object.hasOwn(turn.files, target.path) ? turn.files[target.path] : undefined;
                if (!file || (target.revision && target.revision !== file.revisionId)
                    || (target.textId && target.textId !== file.textId)) continue;
                if (target.to && target.to > M.fileLines(doc, turn.turn, target.path).length) continue;
                if (target.blockId && !turn.blocks.some((block) => block.id === target.blockId && block.path === target.path)) continue;
                matches.push({ ...documentView(), docIdx, turn: turn.turn, file: target.path, block: target.blockId || '', focusLine: target.from });
                break;
            }
        }
        return matches.length === 1 ? matches[0] : null;
    }

    function stopReplay() {
        if (replayTimer === undefined) return;
        browser.clearTimeout(replayTimer);
        replayTimer = undefined;
    }

    function matchReplay(row) {
        if (replay.matches.has(row.id)) return replay.matches.get(row.id);
        let match;
        for (const target of row.event.payload.targets) {
            const ref = sourceReceipt(target.sourceDocument, target.sourceVersion);
            if (!ref && (target.sourceDocument || target.sourceVersion)) continue;
            for (const source of replay.sources) {
                if (ref && (ref.id !== source.reference?.id || ref.version !== source.reference?.version)) continue;
                if (!source.docs) {
                    try {
                        source.docs = M.loadEntries(source.entries).docs;
                    } catch {
                        source.docs = [];
                    }
                    source.entries = undefined;
                }
                const move = resolveFocus(target, source.docs, true);
                if (move) {
                    match = { move, docs: source.docs };
                    break;
                }
            }
            if (match) break;
        }
        replay.matches.set(row.id, match);
        return match;
    }

    function focusCodeLine(line) {
        if (Number.isSafeInteger(line) && line > 0)
            part('centre').querySelector(`[data-line="${line}"]`)?.scrollIntoView({ block: 'nearest' });
    }

    function seekReplay(lane, position) {
        const row = replay.lanes[lane]?.[position];
        if (!row) return;
        Object.assign(replay, { lane, position, bookmark: undefined });
        const matched = matchReplay(row);
        const move = matched?.move;
        replay.match = matched;
        replay.message = move ? '' : 'Recorded target unavailable';
        if (move) {
            state.docs = matched.docs;
            set(move, true);
            focusCodeLine(move.focusLine);
        } else renderReplay();
        writeHash();
    }

    function readReplayRoute() {
        const value = replayFromRoute();
        if (!value || value === replay.publication) return false;
        const [publication, id] = value.split('/');
        if (publication === replay.publication && value === `${publication}/${id}`) {
            for (const [lane, rows] of replay.lanes.entries()) {
                const position = rows.findIndex((row) => row.id === id);
                if (position < 0) continue;
                seekReplay(lane, position);
                return true;
            }
        }
        replay.bookmark = value;
        replay.message = 'Replay bookmark unavailable in this recording';
        state.doc = null;
        return true;
    }

    function playReplay() {
        const lane = replay.lanes[replay.lane];
        if (replay.position + 1 >= lane.length) {
            stopReplay();
            renderReplay();
            return;
        }
        replayTimer = browser.setTimeout(() => {
            seekReplay(replay.lane, replay.position + 1);
            playReplay();
        }, 750);
        renderReplay();
    }

    function renderReplay() {
        if (!activitySlot) return;
        if (!replay) {
            if (!providerReader) {
                put(activitySlot);
                activitySlot.hidden = true;
            }
            return;
        }
        activitySlot.hidden = false;
        const rows = replay.lanes[replay.lane] ?? [];
        const current = rows[replay.position]?.event;
        const step = (offset) => {
            stopReplay();
            seekReplay(replay.lane, replay.position + offset);
        };
        const nextTurn = () => {
            stopReplay();
            const starting = replay.match;
            for (let pos = replay.position + 1; pos < rows.length; ++pos) {
                const matched = matchReplay(rows[pos]);
                const move = matched?.move;
                const from = starting?.move;
                if (move && (!from || matched.docs[move.docIdx].name !== starting.docs[from.docIdx].name || move.turn !== from.turn)) {
                    seekReplay(replay.lane, pos);
                    return;
                }
            }
            replay.message = 'No later source turn in this lane';
            renderReplay();
        };
        const action = (id, title, disabled, onclick) =>
            h('button', { key: id, class: 'btn small', 'data-action': id, disabled, onclick }, title);
        put(activitySlot, h('span', null, 'Replay'),
            current ? h('select', { 'aria-label': 'Replay lane', onchange: (event) => {
                stopReplay();
                seekReplay(Number(event.target.value), 0);
            } }, replay.lanes.map(([{ event }], i) => {
                const { part, section, attempt } = event.payload;
                return h('option', { key: i, value: i, selected: i === replay.lane },
                    `${part}${section ? ' / ' + section : ''} · ${event.writer.namespace}/${event.writer.writer} · attempt ${attempt}`);
            })) : null,
            current ? action('previous-replay-touch', 'Previous touch', replay.position === 0, () => step(-1)) : null,
            current ? action('next-replay-touch', 'Next touch', replay.position >= rows.length - 1, () => step(1)) : null,
            current ? action('next-replay-turn', 'Next turn', replay.position >= rows.length - 1, nextTurn) : null,
            current ? action('play-replay', replayTimer === undefined ? 'Play' : 'Pause', replay.position >= rows.length - 1, () => {
                if (replayTimer === undefined) playReplay();
                else { stopReplay(); renderReplay(); }
            }) : null,
            replay.transcripts?.records.length ? h('select', { 'aria-label': 'Saved transcript', onchange: (event) => {
                if (!event.target.value) return closeTranscript();
                stopReplay();
                replay.bookmark = undefined;
                return openTranscript(event.target.value);
            } }, h('option', { value: '', selected: !savedTranscript }, 'Saved transcripts'),
            replay.transcripts.records.map(({ key, title }) =>
                h('option', { key, value: key, selected: savedTranscript?.key === key }, title))) : null,
            h('span', { role: 'status', class: 'muted' }, current
                ? `${replay.position + 1} / ${rows.length}${replay.message ? ' · ' + replay.message : ' · ' + current.payload.verb}`
                : replay.message || 'No recorded activity'));
    }

    function clearFocusSource() {
        if (!focusSource && !pendingFocusSource) return;
        focusSource = pendingFocusSource = undefined;
        const previous = state.doc?.name;
        state.docs = tipDocs;
        state.docIdx = Math.max(0, tipDocs.findIndex((doc) => doc.name === previous));
        state.doc = tipDocs[state.docIdx] ?? null;
        if (state.doc) state.turn = M.pickTurn(state.doc.turnNumbers, state.turn);
        render();
    }

    function sourceReceipt(id, version) {
        if (typeof id !== 'string' || !id || id.length > 256 || id.includes('\0') || typeof version !== 'string' || !/^[0-9a-f]{40}$/.test(version)) return null;
        return { id, version };
    }

    function focusDocuments(source) {
        return source.id === tipLayerCut?.document && source.version === tipLayerCut.sequence ? tipDocs : source.docs;
    }

    function readFocusSourceRoute() {
        const params = new URLSearchParams(routeHash().slice(1));
        pendingFocusSource = params.has('pin') || params.get('held') === '1'
            ? sourceReceipt(params.get('sourceDocument'), params.get('sourceVersion')) ?? undefined
            : undefined;
    }

    async function restoreFocusSource(reader) {
        const receipt = pendingFocusSource;
        if (!receipt || (focusMode !== 'held' && focusMode !== 'pinned')) return;
        const current = () => pendingFocusSource === receipt && reader === providerReader;
        try {
            const files = await reader.readDocument(receipt.id, receipt.version);
            if (!current()) return;
            if (files) {
                const { docs } = M.loadEntries(files);
                if (docs.length) {
                    focusSource = { ...receipt, docs };
                    pendingFocusSource = undefined;
                    state.docs = focusDocuments(focusSource);
                    readHash();
                    render();
                    return;
                }
            }
        } catch {
            if (!current()) return;
        }
        focusMessage = 'Recorded source unavailable';
        state.doc = null;
        render();
    }

    async function applyFocus(reader) {
        const candidate = focusCandidate;
        if (focusMode !== 'following' || !candidate || candidate.id === focusApplied) {
            renderActivity();
            return;
        }
        const now = browser.performance?.now() ?? Date.now();
        if (!focusSelector.writer && now - focusLastMove < followDwellMs) {
            focusMessage = 'New focus waiting';
            renderActivity();
            return;
        }
        const epoch = activityEpoch;
        const stillFollowing = () => reader === providerReader && epoch === activityEpoch &&
            focusMode === 'following' && focusCandidate === candidate;
        for (const target of candidate.event.payload.targets ?? []) {
            let source;
            if (target.sourceVersion || target.sourceDocument) {
                const ref = sourceReceipt(target.sourceDocument, target.sourceVersion);
                if (!ref || !reader.hasDocument(ref.id)) continue;
                const { id, version } = ref;
                if (focusSource?.id === id && focusSource.version === version) source = focusSource;
                else {
                    try {
                        const files = await reader.readDocument(id, version);
                        if (!stillFollowing()) return;
                        if (files) source = { id, version, docs: M.loadEntries(files).docs };
                    } catch {
                        if (!stillFollowing()) return;
                    }
                }
                if (!source) continue;
            }
            const documents = source ? focusDocuments(source) : tipDocs;
            const move = resolveFocus(target, documents, Boolean(source));
            if (!move) continue;
            focusSource = source;
            state.docs = documents;
            focusApplied = candidate.id;
            focusLastMove = now;
            focusMessage = '';
            set(move, true);
            focusCodeLine(move.focusLine);
            renderActivity();
            return;
        }
        focusMessage = 'Recorded target unavailable';
        renderActivity();
    }

    function activityRows(reply) {
        if (!Array.isArray(reply?.entries) || !Array.isArray(reply.touchIds) || reply.entries.length !== reply.touchIds.length)
            throw new Error('The provider did not return activity identities.');
        return reply.entries.map((event, index) => ({ event, id: reply.touchIds[index] }));
    }

    async function syncActivity(reader) {
        if (!activityPart) return;
        await restoreFocusSource(reader);
        if (providerReader !== reader) return;
        if (focusSource && !reader.hasDocument(focusSource.id)) {
            if (focusMode === 'pinned') {
                focusSource = undefined;
                state.docs = [];
                state.doc = null;
                focusMessage = 'Recorded source unavailable';
                render();
            } else {
                clearFocusSource();
                focusApplied = undefined;
            }
        }
        if (focusMode === 'pinned') {
            renderActivity();
            return;
        }
        const epoch = activityEpoch;
        if (activityDirty) {
            try {
                const selector = focusSelector;
                const options = { name: 'activity', signal: lifetime.signal };
                const [rows, filtered] = await Promise.all([
                    source.state(options),
                    selector && Object.keys(selector).length ? source.state({ ...options, selector }) : null,
                ]);
                if (providerReader !== reader || epoch !== activityEpoch) return;
                focusRows = activityRows(rows);
                const nextFocus = selector ? (filtered ? activityRows(filtered) : focusRows)[0] : undefined;
                if (focusMode === 'following' && focusMessage === 'New focus waiting' && nextFocus && nextFocus.id !== focusCandidate?.id)
                    ++focusSkipped;
                focusCandidate = nextFocus;
                if (focusCandidate && focusCandidate.id !== focusObserved) {
                    if (focusMode === 'held' && focusObserved !== undefined) ++focusUpdates;
                    focusObserved = focusCandidate.id;
                }
                activityDirty = false;
                if (!pendingFocusSource) focusMessage = selector && !focusCandidate ? 'No matching activity' : '';
            } catch {
                if (providerReader !== reader || epoch !== activityEpoch) return;
                focusRows = [];
                focusCandidate = undefined;
                focusMessage = 'Activity unavailable';
            }
        }
        await applyFocus(reader);
    }

    if (activityPart) {
        for (const event of ['pointerdown', 'wheel', 'touchmove']) on(part('centre'), event, holdFocus);
    }

    const heldStreams = new Set();
    let liveGraphFeeds = new Set();
    const streamPhase = { waiting: 'Waiting', thinking: 'Thinking', answering: 'Answering', ended: 'Ended' };

    function streamRecord(record) {
        if (!record) return null;
        const docIdx = state.docs.findIndex((doc) => doc.name === record.document);
        if (docIdx < 0) return null;
        const { turns } = state.docs[docIdx];
        for (let i = turns.length - 1; i >= 0; --i) {
            const turn = turns[i];
            const layer = Object.hasOwn(turn.layers, record.layer) ? turn.layers[record.layer] : [];
            const item = layer.find((item) => item.id === record.key);
            if (item) return { docIdx, turn: turn.turn, item };
        }
        return null;
    }

    function streamChannel(label, channel) {
        if (!channel.chunks.length) return null;
        return h('section', { key: label, class: 'stream-channel' },
            h('h3', null, label),
            h('pre', null, channel.chunks.map(({ offset, omitted, text }) => h('span', { key: offset },
                omitted ? h('span', { class: 'stream-gap' }, `[${omitted} bytes omitted]`) : null, text))));
    }

    function trackStreamScroll(key, el) {
        const held = el.scrollHeight - el.clientHeight - el.scrollTop > 2;
        if (held === heldStreams.has(key)) return;
        if (held) heldStreams.add(key);
        else heldStreams.delete(key);
        renderStreams();
    }

    const transcriptProvider = () => replay ? replay.transcripts : source;

    function readTranscriptRoute() {
        if (!route || !streamsPart || !transcriptProvider()?.transcript) return;
        const selected = new URLSearchParams(routeHash().slice(1));
        const replayPublication = selected.get('replay')?.split('/')[0];
        const key = !replay || replayPublication === replay.publication ? selected.get('transcript') : null;
        if (key === savedTranscript?.key || (!key && !savedTranscript)) return;
        savedTranscript = key ? { key } : undefined;
        renderStreams();
    }

    async function openTranscript(key, previous, write = true) {
        if (write) holdFocus();
        const pending = { ...previous, key, pending: true };
        savedTranscript = pending;
        if (write) writeHash();
        if (replay) renderReplay();
        renderStreams();
        try {
            const page = await browser.S0CanvasProviders.readTranscriptPage(transcriptProvider(), key, previous, lifetime.signal);
            if (savedTranscript === pending) savedTranscript = page;
        } catch (error) {
            if (savedTranscript === pending) savedTranscript = { key, error: error.message };
        }
        renderStreams();
    }

    async function syncTranscript() {
        const opened = savedTranscript;
        if (!opened || opened.pending || opened.error) return;
        if (!opened.version) return openTranscript(opened.key, undefined, false);
        if (replay || !transcriptNeedsProbe) return;
        transcriptNeedsProbe = false;
        try {
            const current = await source.transcript({ key: opened.key, signal: lifetime.signal });
            if (savedTranscript !== opened) return;
            if (current.key !== opened.key || current.version !== opened.version)
                savedTranscript = { key: opened.key, error: 'Saved transcript changed. Reopen it to read the new version.' };
            else if (typeof current.title === 'string' && current.title !== opened.title)
                savedTranscript = { ...opened, title: current.title };
        } catch (error) {
            if (savedTranscript === opened) savedTranscript = { key: opened.key, error: error.message };
        }
        renderStreams();
    }

    function closeTranscript() {
        savedTranscript = undefined;
        writeHash();
        renderStreams();
        if (replay) renderReplay();
    }

    function renderTranscript() {
        if (!savedTranscript) return null;
        const saved = savedTranscript;
        return h('article', { class: 'stream saved-transcript', key: 'saved-transcript' },
            h('header', { class: 'stream-head' },
                h('strong', null, saved.title ?? 'Saved transcript'),
                h('button', { class: 'btn small', onclick: closeTranscript }, 'Close'),
                saved.more ? h('button', { class: 'btn small', 'data-action': 'more-transcript', disabled: saved.pending,
                    onclick: () => openTranscript(saved.key, saved) }, 'Read more') : null,
                saved.error ? h('button', { class: 'btn small', onclick: () => openTranscript(saved.key) }, 'Reopen') : null,
                h('span', { role: 'status' }, saved.error ?? (saved.pending ? 'Loading…' : ''))),
            saved.thinking ? h('div', { class: 'stream-output', role: 'region', tabindex: 0, 'aria-label': 'Saved transcript' },
                streamChannel('Thinking', saved.thinking), streamChannel('Answer', saved.answer)) : null);
    }

    function renderStreams() {
        if (!streamsPart || lifetime.signal.aborted) return;
        streamsPart.hidden = !state.streams.length && !savedTranscript;
        put(streamsPart, renderTranscript(), state.streams.map((stream) => {
            const saved = streamRecord(stream.record);
            const openSaved = stream.phase === 'ended' && stream.record && provider?.transcript;
            const resume = () => { heldStreams.delete(stream.key); renderStreams(); };
            return h('article', { key: stream.key, 'data-key': stream.key, class: 'stream' },
                h('header', { class: 'stream-head' },
                    h('strong', null, stream.label),
                    h('span', { role: 'status', class: 'muted', title: stream.error },
                        stream.error ? 'Live text unavailable' : saved ? 'Record saved' : streamPhase[stream.phase]),
                    stream.usage ? h('span', { class: 'muted' }, `${stream.usage.used} / ${stream.usage.limit} tokens`) : null,
                    heldStreams.has(stream.key) ? h('button', { class: 'btn small', onclick: resume }, 'Follow end') : null,
                    openSaved ? h('button', { class: 'btn small', 'data-action': 'open-record', onclick: () => openTranscript(stream.key) }, 'Open saved transcript')
                        : saved ? h('button', { class: 'btn small', 'data-action': 'open-record', onclick: () => {
                            set({ docIdx: saved.docIdx, ...documentView(), turn: saved.turn,
                                centre: stream.record.layer, item: M.itemKey(stream.record.layer, saved.item) });
                        } }, `Open record · ${saved.item.title}`) : null),
                h('div', { class: 'stream-output', tabindex: 0, role: 'region', 'aria-label': `${stream.label} transcript`,
                    onscroll: (e) => trackStreamScroll(stream.key, e.currentTarget) },
                    streamChannel('Thinking', stream.thinking),
                    streamChannel('Answer', stream.answer)));
        }));
        for (const article of streamsPart.childNodes) {
            if (!article.dataset.key || heldStreams.has(article.dataset.key)) continue;
            const output = article.querySelector('.stream-output');
            output.scrollTop = output.scrollHeight;
        }
    }

    function acceptStreams(streams) {
        if (focusMode === 'pinned') { stagedStreams = streams; return; }
        state.streams = streams;
        const active = new Set(streams.map((stream) => stream.key));
        for (const key of heldStreams) if (!active.has(key)) heldStreams.delete(key);
        const current = new Set(streams.filter((stream) => !stream.error && stream.phase !== 'ended').map((stream) => stream.key));
        const liveChanged = current.size !== liveGraphFeeds.size || [...current].some((key) => !liveGraphFeeds.has(key));
        liveGraphFeeds = current;
        if (liveChanged && state.doc && extensions.hasLiveMarks) render();
        renderStreams();
    }

    function renderProvider() {
        if (state.connection?.stale) part('app').setAttribute('data-stale', '');
        else part('app').removeAttribute('data-stale');
        if (!providerPart) return;
        providerPart.hidden = !state.connection;
        if (!state.connection) { put(providerPart); return; }
        const { status, error, stale } = state.connection;
        put(providerPart,
            h('span', { role: 'status', title: error }, status),
            stale ? h('strong', { class: 'stale', role: 'alert' }, 'No longer readable: showing what was read before.') : null,
            error ? h('button', { class: 'btn small', onclick: refreshProvider }, 'Retry provider') : null,
            layerProblem ? h('span', { class: 'muted' }, layerProblem) : null,
            state.events.length ? h('details', { key: 'provider-events' },
                h('summary', null, `Latest changes (${state.events.length})`),
                state.events.map((event) => h('div', null, event.kind, ' ', event.subject))) : null);
    }

    function acceptProviderCut({ entries, events, frontier, pin, layerCut, layerProblem: nextLayerProblem, extensions: declarations }) {
        // A host can provide a local registry. A remote source must declare its own set.
        const nextExtensions = declarations === undefined ? undefined : compileExtensions(declarations);
        transcriptNeedsProbe = true;
        if (focusMode === 'pinned') {
            stagedCut = {
                entries: entries ?? stagedCut?.entries, events, frontier, pin, extensions: declarations ?? stagedCut?.extensions,
                layerCut: layerCut === undefined ? stagedCut?.layerCut : layerCut,
                layerProblem: nextLayerProblem ?? stagedCut?.layerProblem,
            };
            if (layerCut !== undefined) {
                state.events = [];
                if (state.docs.some((doc) => sourcesWithoutLayers.has(doc))) {
                    state.docs = state.docs.map((doc) => sourcesWithoutLayers.get(doc) ?? doc);
                    state.doc = sourcesWithoutLayers.get(state.doc) ?? state.doc;
                    if (hasContextRoute()) readHash();
                    else clearMissingLayerSelection();
                    render();
                    renderStreams();
                }
            }
            pinnedUpdates += events.length;
            if (showPinnedUpdates) renderActivity();
            return;
        }
        const loaded = entries === undefined ? undefined : M.loadEntries(entries);
        if (entries?.length && !loaded.docs.length) throw new Error('The provider snapshot has no Canvas document.');
        if (nextExtensions) extensions = nextExtensions;
        currentFrontier = frontier;
        cutPin = pin;
        activityDirty = true;
        const viewChanged = entries !== undefined || layerCut !== undefined;
        if (loaded) {
            tipSourceDocs = loaded.docs;
            showProblems(loaded.problems);
        }
        if (layerCut !== undefined) tipLayerCut = layerCut;
        if (viewChanged) {
            tipDocs = docsWithLayers(tipSourceDocs, tipLayerCut);
            layerProblem = nextLayerProblem || (tipLayerCut && tipSourceDocs.length > 1 ? 'Layer cuts require one source document.' : '');
        }
        if (viewChanged) {
            if (!tipDocs.length) focusSource = undefined;
            if (!focusSource && entries !== undefined) focusApplied = undefined;
            const docs = focusSource ? focusDocuments(focusSource) : tipDocs;
            const previous = state.doc;
            state.docs = docs;
            const existing = previous ? docs.findIndex((doc) => doc.name === previous.name) : -1;
            if (hasContextRoute()) readHash();
            else if (existing >= 0) {
                state.docIdx = existing;
                state.doc = docs[existing];
                state.turn = M.pickTurn(state.doc.turnNumbers, state.turn);
                if (layerCut !== undefined) clearMissingLayerSelection();
            } else {
                Object.assign(state, documentView(), { doc: docs[0] ?? null, docIdx: 0 });
                if (!previous && !providerEverOpened && docs.length) readHash();
                if (state.doc) state.turn = M.pickTurn(state.doc.turnNumbers, state.turn);
            }
            providerEverOpened ||= docs.length > 0;
            if (requestedPin && pin === requestedPin && docs.length) focusMode = 'pinned';
            if (pendingFocusSource) state.doc = null;
        }
        state.events = events;
        if (viewChanged || nextExtensions) render();
        if (viewChanged) {
            renderStreams();
            if (focusMode === 'pinned') renderActivity();
        }
    }

    function refreshProvider() {
        if (!providerReader) return Promise.resolve();
        if (providerPending) return providerPending;
        const reader = providerReader;
        if (providerTimer !== undefined) browser.clearTimeout(providerTimer);
        let again = false;   // nothing has been shown yet and the read may succeed later: tried again though nothing is polled
        providerPending = reader.refresh().then(
            async () => {
                if (providerReader !== reader) return;
                providerFailures = 0;
                state.connection = { status: 'Connected' };
                await Promise.all([syncActivity(reader), syncTranscript()]);
            },
            (error) => {
                if (providerReader !== reader) return;
                if (readerPin && error.field === 'pin') withdrawCut();
                again = !providerEverOpened && !browser.S0CanvasProviders.isRefusal(error);
                // A source refused after it was shown stays on the page, marked, until it is read again or replaced.
                const stale = Boolean(state.docs.length && (state.connection?.stale || browser.S0CanvasProviders.isRefusal(error)));
                state.connection = {
                    status: requestedPin ? 'Pinned cut unavailable' : 'Provider unavailable', error: error.message, stale,
                };
            },
        ).finally(() => {
            if (providerReader !== reader) return;
            providerPending = undefined;
            renderProvider();
            // A source that is only read once may never answer: each failure doubles the wait, up to half a minute.
            const polls = provider.changes || provider.live;
            const wait = polls ? providerPollMs : Math.min(providerPollMs * 2 ** providerFailures++, Math.max(providerPollMs, 30000));
            if ((polls || again) && providerPollMs > 0) providerTimer = browser.setTimeout(refreshProvider, wait);
        });
        return providerPending;
    }

    // A server that refuses the pinned cut now, having shown it before, takes it off the page: something in it may no longer be shown.
    function withdrawCut() {
        if (!state.docs.length) return;
        tipDocs = tipSourceDocs = [];
        tipLayerCut = undefined;
        focusRows = [];
        stagedCut = stagedStreams = savedTranscript = undefined;
        focusSource = pendingFocusSource = undefined;
        setFocus(null, '', 'free', false);
        Object.assign(state, documentView(), { docs: [], doc: null, docIdx: 0, page: '', events: [], streams: [] });
        render();
        renderStreams();
    }

    function disconnectProvider() {
        providerReader?.close();
        providerReader = undefined;
        providerPending = undefined;
        if (providerTimer !== undefined) browser.clearTimeout(providerTimer);
        providerTimer = undefined;
        state.connection = null;
        extensions = hostExtensions;
        state.events = [];
        focusRows = [];
        tipDocs = tipSourceDocs = [];
        tipLayerCut = undefined;
        layerProblem = '';
        focusSource = pendingFocusSource = undefined;
        currentFrontier = stagedCut = stagedStreams = cutPin = undefined;
        requestedPin = readerPin = null;
        source = provider;
        setFocus(null, '', 'free', false);
        savedTranscript = undefined;
        transcriptNeedsProbe = false;
        if (streamsPart && lifetime.signal.aborted) {
            put(streamsPart);
            streamsPart.hidden = true;
        }
        acceptStreams([]);
        renderProvider();
    }

    const readFile = async (file, path) => ({
        path, size: file.size, text: replayPath.test(path) && file.size > maxReplayBytes ? '' : await file.text(),
    });
    const wanted = (path) => replayPath.test(path) || /(turn-\d+\.json|canvas\.json|\.r\d+)$/.test(path);

    on(part('pick-dir'), 'change', async (e) => {
        const files = [...e.target.files].filter((f) => wanted(f.webkitRelativePath || f.name));
        load(await Promise.all(files.map((f) => readFile(f, f.webkitRelativePath || f.name))), 'the folder');
    });
    on(part('pick-files'), 'change', async (e) => {
        load(await Promise.all([...e.target.files].map((f) => readFile(f, guessPath(f.name)))), 'the files');
    });
    // Loose files lose their folders: put them back where the format expects them.
    const guessPath = (name) => (/^turn-\d+\.json$/.test(name) ? `layers/${name}` : /\.r\d+$/.test(name) ? `canvas/${name}` : name);
    on(part('load-demo'), 'click', () => loadDemo(false));

    function loadDemo(keepHash) {
        if (demo) load(demo, keepHash ? 'demo' : 'demo-fresh');
    }

    // Drag and drop of folders (via webkitGetAsEntry) or files.
    let dragDepth = 0;
    on(host, 'dragenter', (e) => { e.preventDefault(); ++dragDepth; part('drop').hidden = false; });
    on(host, 'dragleave', () => { if (--dragDepth <= 0) { dragDepth = 0; part('drop').hidden = true; } });
    on(host, 'dragover', (e) => e.preventDefault());
    on(host, 'drop', async (e) => {
        e.preventDefault();
        dragDepth = 0;
        part('drop').hidden = true;
        const entries = [];
        const walk = async (entry, prefix) => {
            if (entry.isFile) {
                const path = prefix + entry.name;
                if (wanted(path)) entries.push(await new Promise((res, rej) => entry.file((f) => readFile(f, path).then(res, rej), rej)));
            } else if (entry.isDirectory) {
                const reader = entry.createReader();
                for (;;) {
                    const batch = await new Promise((res, rej) => reader.readEntries(res, rej));
                    if (!batch.length) break;
                    for (const child of batch) await walk(child, `${prefix}${entry.name}/`);
                }
            }
        };
        const items = [...(e.dataTransfer.items || [])].map((i) => i.webkitGetAsEntry?.()).filter(Boolean);
        if (items.length) for (const it of items) await walk(it, '');
        else for (const f of e.dataTransfer.files) entries.push(await readFile(f, guessPath(f.name)));
        const loose = entries.every((x) => !x.path.includes('/'));
        load(loose ? entries.map((x) => ({ ...x, path: guessPath(x.path) })) : entries, 'the drop');
    });

    // ---- helpers over the current turn ------------------------------------------------------------------------------------------------------------

    const turn = () => M.turnOf(state.doc, state.turn);
    const layerItems = (layer) => turn().layers[layer] || [];

    function findItem(key) {
        if (!key) return null;
        const layer = key.slice(0, key.search(/[#~]/));
        if (key.startsWith(`${layer}#unified:`) || state.unified === key) {
            const group = unifiedGroup(layer);
            if (group) return { layer, item: M.unify(layer, group), virtual: true };
        }
        const item = layerItems(layer).find((it) => M.itemKey(layer, it) === key);
        return item ? { layer, item } : null;
    }

    function unifiedGroup(layer) {
        if (!state.unified) return null;
        const groups = M.duplicateGroups(state.doc, state.turn, layer);
        return groups.find((g) => unifiedKey(layer, g) === state.unified) || null;
    }
    const unifiedKey = (layer, group) => `${layer}#unified:${group.map((it) => it.id).join('+')}`;

    const blockLabel = (b) => (b ? `${b.name}` : '');
    const linesLabel = (r) => (r.first === r.last ? `line ${r.first}` : `lines ${r.first}-${r.last}`);

    function statusNote(r, anchor) {
        if (r.status === 'merged') return h('span', { class: 'note merged' }, `${anchor.blockId} merged into ${r.block.id}`);
        if (r.status === 'orphan') return h('span', { class: 'note orphan' }, `orphan: ${r.orphanId} retired without a successor`);
        if (r.status === 'unknown') return h('span', { class: 'note orphan' }, `unknown block ${anchor.blockId}`);
        if (r.held) return h('span', { class: 'note line' }, `${anchor.blockId} is held: this document's identity policy no longer carries it`);
        if (r.status === 'line') return h('span', { class: 'note line' }, r.within ? `outside the block index (line in ${r.within.name}?)` : 'outside every block');
        return null;
    }

    // ---- render -----------------------------------------------------------------------------------------------------------------------------------

    function render() {
        if (lifetime.signal.aborted) return;
        const previousFocus = part('centre').querySelector('.focus-anchor');
        renderReplay();
        const doc = state.doc;
        part('app').classList.toggle('empty', !doc);
        if (!doc) {
            renderDocSelect();
            put(part('nav'));
            put(part('inspector'));
            put(part('turns'));
            put(part('centre'), h('div', { class: 'welcome' },
                contextProblem ? h('h1', { role: 'status' }, contextProblem) : h('h1', null, 'One document, many layers'),
                contextProblem && state.docs.length ? h('button', { class: 'btn', onclick: () => {
                    route.replace('');
                    readHash();
                    render();
                } }, 'Browse available documents') : null,
                h('p', { role: 'status' }, repo ? repo.message : 'Open a Canvas attempt folder or drop its source files here.'),
                demo && h('button', { class: 'btn primary', onclick: () => loadDemo(false) }, 'Load the demo')));
            return;
        }
        if (state.centre !== 'code' && !M.layerNames(doc).includes(state.centre)) state.centre = 'code';
        renderDocSelect();
        renderTurns();
        renderNav();
        if (state.page) renderExtensionPage();
        else if (state.centre === 'code') renderCode();
        else renderLayer(state.centre);
        renderInspector();
        writeHash();
        const focus = part('centre').querySelector('.focus-anchor');
        if (focus && focus !== previousFocus) focus.scrollIntoView({ block: 'nearest' });
    }

    on(part('doc-select'), 'change', (e) => set({ docIdx: Number(e.target.value), turn: 0, block: '', item: '' }));

    function renderDocSelect() {
        const sel = part('doc-select');
        sel.hidden = state.docs.length < 2;
        put(sel, ...state.docs.map((d, i) => h('option', { key: d.name, value: i }, d.name)));
        if (sel.value !== String(state.docIdx)) sel.value = String(state.docIdx);
    }

    function renderTurns() {
        const turns = state.doc.turnNumbers;
        const i = turns.indexOf(state.turn);
        if (state.doc.lazy) {
            const { revisionId, worktree } = state.doc.lazy;
            put(part('turns'), h('span', { class: 'muted', title: revisionId }, `${worktree ? 'working tree on' : 'commit'} ${revisionId.slice(0, 12)}`));
            return;
        }
        put(part('turns'),
            h('button', { class: 'btn icon', disabled: i <= 0, title: 'Previous turn', onclick: () => set({ turn: turns[i - 1] }) }, '◀'),
            ...turns.map((t) => {
                const tt = M.turnOf(state.doc, t);
                const changes = tt.events.filter((e) => e.carry !== 'kept').length;
                return h('button', { key: t, class: `turn ${t === state.turn ? 'on' : ''}`, title: `${changes} identity changes`, onclick: () => set({ turn: t }) },
                    `turn ${t}`);
            }),
            h('button', { class: 'btn icon', disabled: i >= turns.length - 1, title: 'Next turn', onclick: () => set({ turn: turns[i + 1] }) }, '▶'));
    }

    function graphEdge(edge, nodes, header) {
        const { from, to, count } = edge;
        const source = nodes[from], target = nodes[to];
        const x1 = source.x + source.width, y1 = source.y + header / 2;
        const forward = target.x > source.x;
        const x2 = forward ? target.x : target.x + target.width, y2 = target.y + header / 2;
        const bend = forward ? (x1 + x2) / 2 : Math.max(x1, x2) + 18;
        const arrow = x2 + (forward ? -6 : 6);
        const curve = `M${x1},${y1} C${bend},${y1} ${bend},${y2} ${x2},${y2}`;
        return svg('path', { key: `${from}:${to}`, d: `${curve} M${arrow},${y2 - 4} L${x2},${y2} ${arrow},${y2 + 4}` },
            svg('title', null, `${source.item.id} → ${target.item.id}${count > 1 ? ` (${count} relationships)` : ''}`));
    }

    function renderGraph(view, items) {
        const { projectViewRows, readViewField } = browser.S0CanvasExtensions;
        const { badges, live } = view.graph;
        const fields = [...view.listFields, ...badges.map((badge) => badge.path)];
        const projected = projectViewRows(items, fields, view.budget, (item, path, index) => {
            const value = readViewField(item, path);
            const badge = badges[index - view.listFields.length];
            return badge?.when === 'nonzero' && (!Number.isFinite(value) || value === 0) ? undefined : value;
        });
        const header = 44 + 20 * (view.listFields.length - 1) + (badges.length || live ? 22 : 0);
        const graph = browser.S0CanvasGraph.layoutGraph(items, view.graph, view.budget, header);
        const position = (node, height) => `left:${node.x}px;top:${node.y}px;width:${node.width}px;height:${height}px`;
        const groups = graph.nodes.filter((node) => node.group).sort((a, b) => a.depth - b.depth).map((node) =>
            h('div', { key: ['group', typeof node.key, node.key].join(':'), class: 'graph-group', 'aria-hidden': 'true', style: position(node, node.height) }));
        const edges = graph.edges.map((edge) => graphEdge(edge, graph.nodes, header));
        const nodes = graph.nodes.map((node, index) => {
            const cells = projected.rows[index]?.cells ?? [];
            const marks = badges.map((badge, i) => {
                const text = cells[view.listFields.length + i];
                if (!text) return null;
                return h('span', { key: i, class: `graph-mark tone-${badge.tone}` }, badge.label ? badge.label + ' ' : null, text);
            });
            const feed = live && readViewField(node.item, live.path);
            return h('article', { key: ['node', typeof node.key, node.key].join(':'), class: 'graph-node', 'data-graph-node': node.item.id,
                'data-parent': node.parent, style: position(node, header) },
                h('strong', { title: cells[0] }, cells[0] || '—'),
                cells.slice(1, view.listFields.length).filter(Boolean).map((line) => h('div', { class: 'muted', title: line }, line)),
                h('div', { class: 'graph-marks' }, marks,
                    live && focusMode !== 'pinned' && liveGraphFeeds.has(feed) ? h('span', { class: 'graph-mark graph-live' }, live.label) : null));
        });
        const notes = [
            [graph.outside, 'relationship outside this view', 'relationships outside this view'],
            [graph.limited, 'link outside the scan budget', 'links outside the scan budget'],
            [graph.invalid, 'relationship with invalid placement', 'relationships with invalid placement'],
            [graph.cyclic, 'dependency cycle', 'dependency cycles'],
        ].filter(([count]) => count).map(([count, one, many]) => `${count} ${count === 1 ? one : many}`);
        const body = h('div', null,
            h('div', { class: 'graph-scroll', role: 'region', tabindex: 0, 'aria-label': view.label },
                h('div', { class: 'graph-canvas', style: `width:${graph.width}px;height:${graph.height}px` },
                    groups, svg('svg', { class: 'graph-edges', width: graph.width, height: graph.height, role: 'img', 'aria-label': 'Dependency paths' }, edges), nodes)),
            notes.length ? h('p', { class: 'muted' }, notes.join(' · ')) : null);
        return { rows: graph.nodes, total: items.length, shortened: projected.shortened || projected.rows.length < graph.nodes.length, body };
    }

    const viewRenderers = new Map([
        ['list@1', (view, items) => {
            const result = browser.S0CanvasExtensions.projectViewRows(items, view.listFields, view.budget);
            return { ...result, body: h('ul', { class: 'view-list' }, result.rows.map(({ key, cells: [title, ...lines] }) =>
                h('li', { key }, h('strong', null, title || '—'),
                    lines.filter(Boolean).map((line) => h('div', { class: 'muted' }, line))))) };
        }],
        ['table@1', (view, items) => {
            const result = browser.S0CanvasExtensions.projectViewRows(items, view.tableFields.map((column) => column.path), view.budget);
            return { ...result, body: h('div', { class: 'view-table-scroll' },
                h('table', { class: 'view-table', 'aria-label': view.label },
                    h('thead', null, h('tr', null, view.tableFields.map((column) => h('th', { scope: 'col' }, column.label)))),
                    h('tbody', null, result.rows.map(({ key, cells }) => h('tr', { key },
                        cells.map((cell) => h('td', null, cell || '—'))))))) };
        }],
    ]);

    if (browser.S0CanvasGraph) viewRenderers.set('graph@1', renderGraph);

    function extensionView(view, heading) {
        const layers = turn().layers;
        const items = Object.hasOwn(layers, view.layer) ? layers[view.layer] : [];
        const renderer = viewRenderers.get(view.renderer);
        const { rows, total, shortened, body } = (renderer ?? viewRenderers.get('list@1'))(view, items);
        return h('section', { class: 'extension-view', key: view.id },
            heading,
            renderer ? null : h('p', { class: 'muted' }, `Renderer "${view.renderer}" unavailable. Showing a list.`),
            rows.length ? body : h('p', { class: 'muted' }, 'No items at this turn.'),
            rows.length < total ? h('p', { class: 'muted' }, `Showing ${rows.length} of ${total} items.`) : null,
            shortened ? h('p', { class: 'muted' }, 'Field text shortened.') : null);
    }

    function renderExtensionPage() {
        const page = extensions.pages.get(state.page);
        put(part('centre'), h('section', { class: 'extension-page', key: state.page },
            h('h1', null, page?.title ?? 'Extension page unavailable'),
            page?.views.map((view) => extensionView(view, h('h2', null, view.label)))));
    }

    function extensionPages() {
        if (!extensions.pages.size) return null;
        return h('nav', { class: 'extension-pages', 'aria-label': 'Extension pages' },
            [...extensions.pages].map(([key, page]) =>
                h('button', { key, type: 'button', class: 'btn small extension-page-link',
                    'aria-current': state.page === key ? 'page' : null, onclick: () => set({ page: key }) }, page.title)));
    }

    function extensionPanels(slot) {
        return extensions.panels.filter((panel) => panel.slot === slot).map((panel) =>
            h('section', { class: 'extension-panel', key: panel.key }, extensionView(panel.view, h('h2', null, panel.title))));
    }

    // Left: centre on any layer; the block index for history queries.
    function renderNav() {
        const doc = state.doc;
        const t = turn();
        const blockCount = doc.lazy ? M.blocksOf(doc, state.turn, state.file).length : t.blocks.length;
        const entries = [['code', `${blockCount} blocks`]].concat(M.layerNames(doc).map((l) => [l, `${(t.layers[l] || []).length} items`]));
        const onSearch = (event) => {
            state.query = event.currentTarget.value;
            put(part('nav').querySelector('.blocklist'), blockMatches());
        };
        put(part('nav'),
            h('div', { class: 'nav-heading' }, h('h2', null, 'Centre on'),
                route ? h('a', { class: 'context-link', href: contextLink() }, 'Link to this view') : null),
            h('div', { class: 'layers' }, entries.map(([l, sub]) =>
                h('button', { key: l, class: `layerbtn ${!state.page && state.centre === l ? 'on' : ''}`, onclick: () => set({ centre: l, item: state.centre === l ? state.item : '' }) },
                    h('span', { class: `swatch ${layerClass(l)}` }), h('span', null, t.layerMeta?.[l]?.label || l), h('span', { class: 'muted' }, sub)))),
            extensionPages(),
            extensionPanels('nav'),
            h('h2', null, 'Blocks'),
            h('input', { type: 'search', placeholder: 'block id or name…', value: state.query || '', 'aria-label': 'Find a block', oninput: onSearch }),
            h('div', { class: 'blocklist' }, blockMatches()));
    }

    function blockMatches() {
        const doc = state.doc;
        // A repository's blocks arrive file by file: list the open file's, in file order.
        const query = (state.query || '').trim().toLowerCase();
        const found = !doc.lazy ? M.findBlocks(doc, query) : M.blocksOf(doc, state.turn, state.file)
            .filter((b) => !query || b.id.toLowerCase() === query || b.name.toLowerCase().includes(query))
            .map((b) => ({ id: b.id, names: [b.name], fold: b.fold }));
        return found.map((b) => {
            const r = M.resolveId(doc, state.turn, b.id);
            return h('button', { key: b.id, class: `blockrow ${b.id === state.block ? 'on' : ''} st-${r.status}`, onclick: () => selectBlock(b.id), oncontextmenu: r.status === 'live' ? (e) => blockMenu(e, r.block) : undefined },
                h('span', { class: 'bid' }, b.fold ? '' : b.id), h('span', { class: 'bname' }, b.names[b.names.length - 1] || ''),
                r.status === 'live' ? null : h('span', { class: `tag st-${r.status}` }, r.status === 'merged' ? `→ ${r.block.id}` : r.status === 'unknown' ? 'absent' : r.status));
        });
    }

    // ---- centre: code -------------------------------------------------------------------------------------------------------------------------------

    // A Markdown file read as a document (src/markdown.js). A block of text selects the section that holds its first line, as its source lines do.
    function renderedMarkdown(path, lines, sel, marks) {
        const words = (tokens) => tokens.map((token, i) => {
            if (token.type === 'text') return token.text;
            if (token.type === 'code') return h('code', { key: i }, token.text);
            if (token.type !== 'link') return h(token.type, { key: i }, words(token.children));
            return token.href ? h('a', { key: i, href: token.href, target: '_blank', rel: 'noopener noreferrer' }, words(token.children))
                : h('span', { key: i, class: 'mdlink' }, words(token.children));
        });
        const say = (text) => words(Markdown.inline(text));
        const draw = (node) => {
            const holder = M.blockAt(state.doc, state.turn, path, node.first);
            let mark;
            for (let line = node.first; line <= node.last && !mark; line++) mark = marks.get(line);
            const attrs = { key: `${node.type}:${node.first}`, 'data-line': node.first,
                class: `md-${node.type} ${holder && holder.id === sel.block?.id ? 'sel' : ''} ${mark ? 'marked ' + layerClass(mark) : ''}`,
                onclick: holder ? (e) => { e?.stopPropagation?.(); set({ block: holder.id }); } : undefined,
                oncontextmenu: holder ? (e) => blockMenu(e, holder) : undefined };
            if (node.type === 'heading') return h(`h${node.level}`, attrs, say(node.text));
            if (node.type === 'code') return h('pre', attrs, h('code', null, node.text));
            if (node.type === 'rule') return h('hr', attrs);
            if (node.type === 'quote') return h('blockquote', attrs, node.children.map(draw));
            if (node.type === 'list') {
                return h(node.ordered ? 'ol' : 'ul', attrs, node.items.map((item) => h('li', { key: item.line, style: `--depth:${Math.floor(item.indent / 2)}` }, say(item.text))));
            }
            if (node.type === 'table') {
                return h('table', attrs, node.rows.map((row, i) => h('tr', { key: i }, row.map((cell, j) => h(i ? 'td' : 'th', { key: j }, say(cell))))));
            }
            return h('p', attrs, say(node.text));
        };
        return h('div', { key: 'md', class: 'md' }, Markdown.parse(lines.join('\n')).map(draw));
    }

    function renderCode() {
        const doc = state.doc;
        const t = turn();
        // A repository opens no file by itself, and does not list every path.
        const paths = doc.lazy ? [] : Object.keys(t.files).sort();
        const sel = M.resolveId(doc, state.turn, state.block || '_');
        if (sel.block && !state.file) state.file = sel.block.path;
        if (!doc.lazy && !paths.includes(state.file)) state.file = sel.block ? sel.block.path : paths[0];
        const path = state.file;
        if (doc.lazy && path && t.files[path]?.text === undefined) needFile(path);
        const lines = M.fileLines(doc, state.turn, path);
        const blocks = M.blocksOf(doc, state.turn, path);
        const counts = M.attachmentCounts(doc, state.turn);
        // Lines flagged by the open item's anchors (so the code view shows where a layer item lands too).
        const open = findItem(state.item);
        const marks = new Map();
        if (open) for (const a of M.fanOut(doc, state.turn, open.item).anchors) if (a.resolved.status !== 'unplaced' && a.resolved.status !== 'source-orphan' && a.resolved.path === path) marks.set(a.resolved.line, open.layer);
        const lineItems = M.lineAnchored(doc, state.turn).filter((hit) => hit.resolved.path === path);
        for (const hit of lineItems) if (!marks.has(hit.resolved.line)) marks.set(hit.resolved.line, hit.layer);

        const starts = new Map(blocks.map((b) => [b.first, b]));
        const rows = [];
        lines.forEach((text, i) => {
            const n = i + 1;
            const holder = M.blockAt(doc, state.turn, path, n);
            const b = starts.get(n);
            if (b) {
                const c = counts.get(b.id) || {};
                rows.push(h('div', { key: b.id, class: `blockhead ${b.id === sel.block?.id ? 'on' : ''}`, onclick: () => set({ block: b.id }), oncontextmenu: (e) => blockMenu(e, b) },
                    h('span', { class: 'bid' }, b.fold ? '' : b.id), h('span', { class: 'bname' }, b.name),
                    h('span', { class: 'muted' }, `${b.first}-${b.last}`),
                    h('span', { class: 'badges' }, Object.entries(c).map(([l, k]) => chip(l, `${l} ${k}`, { title: `${k} ${l} anchors` })))));
            }
            const inSel = holder && sel.block && holder.id === sel.block.id;
            const mark = marks.get(n);
            rows.push(h('div', { key: n, class: `line ${holder ? 'inblock' : ''} ${inSel ? 'sel' : ''} ${mark ? 'marked ' + layerClass(mark) : ''}`, 'data-line': n,
                                 onclick: holder ? () => set({ block: holder.id }) : undefined, oncontextmenu: holder ? (e) => blockMenu(e, holder) : undefined },
                h('span', { class: 'ln' }, n), h('span', { class: 'gut' }, mark ? '●' : ''), h('code', null, text || ' ')));
        });
        const note = doc.lazy ? fileNote(path) : '';
        if (note) rows.push(h('p', { key: 'note', class: 'muted', role: 'status' }, note));
        // A repository's source may fold the open file: its rows replace the lines.
        const markdown = !note && /\.(md|markdown)$/i.test(path ?? '');
        const reading = markdown && state.reading;
        let shown = reading ? renderedMarkdown(path, lines, sel, marks) : rows;
        if (!reading && doc.lazy && !note && repo?.source.fold) {
            if (state.fold) {
                const folded = foldedView(path);
                shown = folded.view ? foldedRows(path, folded.view, sel) : [h('p', { key: 'folding', class: 'muted', role: 'status' }, folded.message)];
            }
            shown = [foldBar(path), ...shown];
        }
        const rooted = rootActive();
        if (rooted) shown = rootPane(t, sel);
        else if (state.raw) shown = [doc.lazy && repo?.source.fold ? foldBar(path) : null, ...rawPane(path, t)];
        if (markdown && !state.raw && !rooted) {
            shown = [h('div', { key: 'mdbar', class: 'foldbar' }, h('button', { class: 'btn small', title: 'Show this Markdown file rendered',
                'aria-pressed': String(state.reading), onclick: () => set({ reading: !state.reading }) }, state.reading ? 'Source' : 'Rendered')), shown];
        }
        if (!state.raw && !rooted && doc.lazy && repo?.editable && path && !note && t.files[path]?.text !== undefined) {
            const edit = repo.editing?.path === path ? repo.editing : null;
            shown = edit ? [editPanel(edit)] : [h('div', { key: 'editbar', class: 'foldbar' },
                h('button', { class: 'btn small', onclick: () => startEdit(path, 1, lines.length) }, 'Edit file'),
                repo.saved === path ? h('span', { class: 'muted', role: 'status' }, 'Saved.') : null), shown];
        }
        if (state.raw || !(doc.lazy && repo?.editing?.path === path)) shown = [viewBar(t), shown];
        if (doc.lazy && repo?.peers) {
            shown = [peerBar(), shown];
            if (repo.told !== JSON.stringify(whereAmI())) lookAround(repo);
        }
        const centre = part('centre');
        const prev = centre.querySelector('.code');
        const was = { file: prev?.dataset.file, block: prev?.dataset.block ?? '' };
        put(centre, h('div', { key: 'code', class: 'codeview' },
            fileTree(paths, path, t, counts),
            h('div', { key: path ?? '', class: 'code', 'data-file': path, 'data-block': sel.block?.id ?? '' }, shown)));
        const code = centre.querySelector('.code');
        // A block chosen anywhere (the block list, the inspector, a history row) is brought into view, its header at the top; one already fully on
        // screen stays put, so clicking a block in the code does not move it.
        const head = code.querySelector(reading ? '.sel' : '.blockhead.on');   // read as a document, the first selected block of text
        if (head && (sel.block.id !== was.block || was.file !== path)) {
            const box = code.getBoundingClientRect(), at = head.getBoundingClientRect();
            const last = code.querySelector(`.line[data-line="${sel.block.last}"]`)?.getBoundingClientRect() ?? at;
            const visible = Math.max(box.top, 0), end = Math.min(box.bottom, browser.innerHeight);
            if (at.top < visible || last.bottom > end) {
                if (code.scrollHeight > code.clientHeight) code.scrollTop += at.top - box.top - 8;
                else head.scrollIntoView({ block: 'start' });   // narrow screens: the page scrolls, not the code
            }
        }
    }

    // ---- the file tree ------------------------------------------------------------------------------------------------------------------------------

    // Directories the reader opened or closed by hand. The rest follow the default: open when on the path to the open file, or all open when the
    // turn has few files (the demo's three).
    const dirToggles = new Map();

    function fileTree(paths, current, t, counts) {
        const lazy = state.doc.lazy;
        // A repository's tree is the folders read so far; a folder not yet listed has `listed` false.
        const listed = (folder) => {
            const listing = lazy.folders.get(folder);
            return { listed: Boolean(listing), files: listing?.files ?? [],
                dirs: new Map((listing?.dirs ?? []).map((dir) => [dir.slice(folder ? folder.length + 1 : 0), listed(dir)])) };
        };
        const root = lazy ? listed('') : { dirs: new Map(), files: [] };
        for (const p of paths) {
            let node = root;
            for (const d of p.split('/').slice(0, -1)) {
                if (!node.dirs.has(d)) node.dirs.set(d, { dirs: new Map(), files: [] });
                node = node.dirs.get(d);
            }
            node.files.push(p);
        }
        const size = (node) => node.files.length + [...node.dirs.values()].reduce((n, c) => n + size(c), 0);
        // Layer anchors per file, so the tree shows where layers land without opening each file.
        const anchored = (p) => M.blocksOf(state.doc, state.turn, p).reduce((n, b) => n + Object.values(counts.get(b.id) || {}).reduce((x, y) => x + y, 0), 0);
        const few = paths.length <= 12;
        const rows = [];
        const walk = (node, prefix, depth) => {
            for (const [first, firstNode] of [...node.dirs].sort(([a], [b]) => (a < b ? -1 : 1))) {
                // A chain of directories with one child each is one row (core/details/panel), as editors show compact folders.
                let name = first, child = firstNode, full = prefix + first;
                while (!lazy && !child.files.length && child.dirs.size === 1) {
                    const [nextName, next] = [...child.dirs][0];
                    name += `/${nextName}`; full += `/${nextName}`; child = next;
                }
                const open = dirToggles.has(full) ? dirToggles.get(full) : (!lazy && few) || Boolean(current?.startsWith(`${full}/`));
                rows.push(h('button', { key: `dir:${full}`, class: 'trow dir', style: `--depth:${depth}`, title: full, 'aria-expanded': String(open),
                                        onclick: () => { dirToggles.set(full, !open); repo?.failed.delete(`dir:${full}`); render(); } },
                    h('span', { class: 'caret' }, open ? '▾' : '▸'), h('span', { class: 'tname' }, `${name}/`), h('span', { class: 'muted' }, lazy ? '' : String(size(child)))));
                if (open && lazy && !child.listed) {
                    needFolder(full);
                    rows.push(h('p', { key: `wait:${full}`, class: 'trow muted', style: `--depth:${depth + 1}` }, repo?.failed.get(`dir:${full}`) ?? 'Loading…'));
                } else if (open) walk(child, `${full}/`, depth + 1);
            }
            for (const p of node.files.slice().sort()) {
                const k = anchored(p);
                rows.push(h('button', { key: `file:${p}`, class: `trow file ${p === current ? 'on' : ''}`, style: `--depth:${depth}`, title: p, onclick: () => { repo?.failed.delete(`file:${p}`); set({ file: p }); } },
                    h('span', { class: 'caret' }), h('span', { class: 'tname' }, p.split('/').pop()), t.files[p].revision === undefined ? null : h('span', { class: 'muted' }, `r${t.files[p].revision}`),
                    M.outlinerNote(t.files[p]) ? h('span', { class: 'tag' }, M.outlinerNote(t.files[p])) : null,
                    k ? h('span', { class: 'tcount', title: `${k} layer anchors in this file` }, String(k)) : null));
            }
        };
        walk(root, '', 0);
        return h('nav', { key: 'files', class: 'filetree', 'aria-label': 'Files' }, rows);
    }

    // ---- centre: a layer --------------------------------------------------------------------------------------------------------------------------

    const linkHealthLabels = new Map([
        ['stale', 'Stale'], ['missing', 'Missing'], ['retired', 'Retired'],
        ['elsewhere', 'Outside this view'], ['unversioned', 'Unversioned'],
    ]);
    const linkProblems = new Set(['stale', 'missing', 'retired']);

    function layerLinkReport(layer, items) {
        const rows = [];
        let count = 0;
        for (const item of items) {
            for (const link of item.links) {
                if (!linkProblems.has(link.health)) continue;
                ++count;
                if (rows.length === 50) continue;
                const key = M.itemKey(layer, item);
                rows.push(h('li', null,
                    h('button', { class: 'btn small', onclick: () => set({ item: key, a: 0, fix: '', trace: '', unified: '' }) }, item.title || item.id),
                    ' ', link.kind, ' ', link.key, ' · ', linkHealthLabels.get(link.health)));
            }
        }
        if (!count) return null;
        return h('details', { class: 'layer-link-report' }, h('summary', null, 'Link issues (', count, ')'),
            h('ul', null, rows), rows.length < count ? h('p', { class: 'muted' }, 'Showing ', rows.length, ' of ', count, ' issues.') : null);
    }

    function renderLayer(layer) {
        const items = layerItems(layer);
        const doc = state.doc;
        const groups = M.duplicateGroups(doc, state.turn, layer);
        const meta = turn().layerMeta?.[layer];
        const banner = groups.length ? h('div', { class: 'banner' },
            h('strong', null, 'Possible duplicates. '),
            groups.map((g) => {
                const key = unifiedKey(layer, g);
                return h('span', { class: 'dup' }, g.map((it) => `#${it.number}`).join(' + '), ' ',
                    h('button', { class: 'btn small', onclick: () => set({ unified: state.unified === key ? '' : key, item: state.unified === key ? '' : key, a: 0 }) },
                        state.unified === key ? 'Hide unified report' : 'Preview unified report'));
            })) : null;
        const cards = [];
        const ug = unifiedGroup(layer);
        if (ug) cards.push(card(layer, M.unify(layer, ug), state.unified));
        for (const it of items) cards.push(card(layer, it, M.itemKey(layer, it)));
        put(part('centre'),
            h('div', { class: 'layerhead' }, chip(layer, meta?.label || layer), h('span', null, `${items.length} items at turn ${state.turn}`)),
            meta?.description || meta?.producer ? h('div', { class: 'layerhead muted' },
                meta.description || null, meta.producer ? h('span', null, meta.producer) : null) : null,
            banner,
            layerLinkReport(layer, items),
            items.length ? h('div', { key: layer, class: 'cards' }, cards) : h('p', { class: 'muted pad' }, `No ${layer} items at this turn.`));
    }

    function card(layer, item, key) {
        const doc = state.doc;
        const fan = M.fanOut(doc, state.turn, item);
        const open = state.item === key;
        const unified = key === state.unified;
        const orphanCount = fan.anchors.filter((a) => ['orphan', 'unknown', 'source-orphan'].includes(a.resolved.status)).length;
        const mergedCount = fan.anchors.filter((a) => a.resolved.status === 'merged').length;
        const summary = fan.anchors.length === 1
            ? anchorTitle(fan.anchors[0])
            : `${fan.anchors.length} anchors · ${fan.blockCount} blocks · ${fan.fileCount} file${fan.fileCount === 1 ? '' : 's'}`;
        return h('article', { key, class: `card ${open ? 'open focus-anchor' : ''} ${unified ? 'unified' : ''}`, id: `card-${cssId(key)}` },
            h('header', null,
                h('span', { class: 'num' }, unified ? 'U' : `#${item.number}`),
                item.kind ? h('span', { class: `kind k-${item.kind}` }, item.kind) : null,
                h('span', { class: 'title' }, item.title),
                fan.anchors.length > 1 ? h('span', { class: 'fan', title: 'one item, many anchors' }, `1→${fan.anchors.length}`) : null),
            h('div', { class: 'meta' },
                h('span', null, summary),
                typeof item.state === 'string' ? h('span', { class: 'note' }, item.state) : null,
                item.tags?.map((tag) => h('span', { class: 'note' }, tag)),
                orphanCount ? h('span', { class: 'note orphan' }, `${orphanCount} orphan`) : null,
                mergedCount ? h('span', { class: 'note merged' }, `${mergedCount} via merge`) : null,
                item.fix ? h('span', { class: 'note fix' }, `fix: ${item.fix.summary || item.fix.kind}`) : null),
            item.detail ? h('pre', { class: 'detail' }, item.detail) : null,
            item.links?.length ? h('ul', { class: 'item-links', 'aria-label': 'Related items' }, item.links.map((link) => {
                const target = M.itemAt(doc, state.turn, link.key);
                return h('li', null, link.kind, ' ', target
                    ? h('button', { class: 'btn small', onclick: () => set({
                        centre: target.layer, item: M.itemKey(target.layer, target.item), a: 0, fix: '', trace: '', unified: '',
                    }) }, typeof target.item.title === 'string' && target.item.title ? target.item.title : link.key)
                    : h('span', { class: 'muted' }, link.key),
                    linkHealthLabels.has(link.health)
                        ? h('span', { class: 'link-health' + (linkProblems.has(link.health) ? ' link-problem' : '') }, linkHealthLabels.get(link.health))
                        : null);
            })) : null,
            h('div', { class: 'actions' },
                h('button', { class: `btn small ${open ? 'on' : ''}`, onclick: () => set({ item: open ? '' : key, a: 0, fix: '', trace: '' }) },
                    open ? 'Hide code' : fan.anchors.length > 1 ? `Show code (${fan.anchors.length})` : 'Show code'),
                item.fix ? h('button', { class: `btn small ${state.fix === key ? 'on' : ''}`, onclick: () => set({ item: key, fix: state.fix === key ? '' : key }) },
                    'Preview fix at every anchor') : null,
                unified ? null : h('button', { class: `btn small ${state.trace === key ? 'on' : ''}`, onclick: () => set({ item: key, trace: state.trace === key ? '' : key }) },
                    'Trace across turns')),
            open ? callout(layer, item, fan) : null,
            open && state.fix === key ? fixPreview(item) : null,
            open && state.trace === key ? tracePanel(layer, item) : null);
    }

    const cssId = (s) => s.replace(/[^a-zA-Z0-9_-]/g, '_');

    function anchorTitle(a) {
        const r = a.resolved;
        if (r.status === 'unplaced' || r.status === 'source-orphan') return `${a.anchor.document} · ${r.path}${r.line ? ':' + r.line : ''}`;
        const where = r.block ? `${r.block.name} (${r.block.id}, ${linesLabel(r)})` : `${r.path}:${r.line}`;
        return `${where}${a.anchor.confidence && a.anchor.confidence !== 'exact' ? ` · ${a.anchor.confidence}` : ''}`;
    }

    // The callout next to an item: the code at the current anchor, a stepper through the fan-out, and the anchors grouped by file.
    function callout(layer, item, fan) {
        const doc = state.doc;
        if (!fan.anchors.length) return h('div', { class: 'callout' }, h('p', { class: 'muted' }, 'This item has no anchors.'));
        const k = Math.min(Math.max(0, state.a), fan.anchors.length - 1);
        const cur = fan.anchors[k];
        const r = cur.resolved;
        const step = (d) => set({ a: (k + d + fan.anchors.length) % fan.anchors.length });
        let snippet;
        if (r.status === 'unplaced' || r.status === 'source-orphan') {
            snippet = h('div', { class: 'snippet' }, h('p', null, r.status === 'source-orphan'
                ? 'Source anchor is orphaned at this publication.' : 'Source placement is unavailable in this publication.'));
        } else if (r.status === 'orphan' || r.status === 'unknown') {
            snippet = h('div', { class: 'snippet orphan' }, h('p', null, `Block ${r.orphanId} has no live successor at turn ${state.turn}. `,
                h('button', { class: 'btn small', onclick: () => selectBlock(r.orphanId) }, `History of ${r.orphanId}`)));
        } else {
            const lines = M.fileLines(doc, state.turn, r.path);
            const from = r.block ? r.first : Math.max(1, r.line - 3), to = Math.min(lines.length, r.block ? r.last : r.line + 3);
            const hot = cur.anchor.document ? r.line : r.status === 'live' || r.status === 'line' ? cur.anchor.line : -1;
            const column = cur.anchor.document ? r.column : cur.anchor.column;
            const rows = [];
            for (let n = from; n <= to; ++n) {
                let text = lines[n - 1] ?? '';
                let code = h('code', null, text || ' ');
                if (n === hot && column > 0 && !cur.anchor.document) {
                    const c = column - 1;
                    const m = text.slice(c).match(/^[\w.:]+(\(\))?|^./);
                    const len = m ? m[0].length : 1;
                    code = h('code', null, text.slice(0, c), h('mark', null, text.slice(c, c + len)), text.slice(c + len));
                }
                rows.push(h('div', { class: `line ${n === hot ? 'hot' : ''}` }, h('span', { class: 'ln' }, n), code));
            }
            snippet = h('div', { class: 'snippet' }, rows);
        }
        return h('div', { class: 'callout' },
            h('div', { class: 'callout-head' },
                fan.anchors.length > 1 ? h('span', { class: 'stepper' },
                    h('button', { class: 'btn icon', title: 'Previous anchor', onclick: () => step(-1) }, '◀'),
                    h('span', null, `anchor ${k + 1} of ${fan.anchors.length}`),
                    h('button', { class: 'btn icon', title: 'Next anchor', onclick: () => step(1) }, '▶')) : null,
                h('span', { class: 'where' }, r.path, r.line ? `:${r.line}` : '',
                    cur.anchor.document ? '' : cur.anchor.column ? ':' + cur.anchor.column : ''),
                cur.anchor.document ? h('span', { class: 'note' }, `Origin: ${cur.anchor.document} · ${cur.anchor.path}`) : null,
                r.status === 'source-moved' ? h('span', { class: 'note', title: r.detail }, 'Probable placement') : null,
                r.block ? h('button', { class: 'btn small', onclick: () => selectBlock(r.block.id) }, `${r.block.id} ${blockLabel(r.block)}`) : null,
                cur.anchor.confidence && cur.anchor.confidence !== 'exact' ? h('span', { class: `note conf-${cur.anchor.confidence}` }, cur.anchor.confidence) : null,
                statusNote(r, cur.anchor),
                r.block || r.status === 'source-resolved' || r.status === 'source-moved'
                    ? h('button', { class: 'btn small', onclick: () => {
                        set({ centre: 'code', file: r.path, block: r.block?.id || '' });
                        if (cur.anchor.document) focusCodeLine(r.line);
                    } }, 'Open in code') : null),
            snippet,
            fan.anchors.length > 1 ? h('div', { class: 'fanlist' }, fan.files.map((f) => h('div', { class: 'fanfile' },
                h('div', { class: 'fanpath' }, f.path, h('span', { class: 'muted' }, ` ${f.anchors.length}`)),
                f.anchors.map((a) => {
                    const i = fan.anchors.indexOf(a);
                    return h('button', { class: `fanrow ${i === k ? 'on' : ''}`, onclick: () => set({ a: i }) },
                        h('span', { class: 'ln' }, `${a.resolved.line}${a.anchor.document || !a.anchor.column ? '' : ':' + a.anchor.column}`),
                        h('span', null, a.resolved.block ? a.resolved.block.name : '—'),
                        a.resolved.status !== 'live' ? h('span', { class: `tag st-${a.resolved.status}` }, a.resolved.status) : null,
                        a.anchor.confidence && a.anchor.confidence !== 'exact' ? h('span', { class: 'tag' }, a.anchor.confidence) : null);
                })))) : null);
    }

    function fixPreview(item) {
        const changes = M.previewFix(state.doc, state.turn, item);
        const applies = changes.filter((c) => c.applies).length;
        return h('div', { class: 'fixpreview' },
            h('div', { class: 'fixhead' }, h('strong', null, item.fix.summary || 'Proposed fix'),
                h('code', null, ` s/${item.fix.pattern}/${item.fix.replacement}/${item.fix.flags ?? 'g'}`),
                h('span', { class: 'muted' }, ` · ${applies} of ${changes.length} lines change (preview only; the producer applies fixes)`)),
            changes.map((c) => h('div', { class: `fixrow ${c.applies ? '' : 'noop'}` },
                h('div', { class: 'fixwhere' }, `${c.path}:${c.line}`, c.reason ? h('span', { class: 'muted' }, ` ${c.reason}`) : null),
                h('div', { class: 'del' }, h('code', null, '- ' + c.before)),
                c.applies ? h('div', { class: 'add' }, h('code', null, '+ ' + c.after)) : null)));
    }

    function tracePanel(layer, item) {
        const trace = M.itemTrace(state.doc, layer, item);
        return h('div', { class: 'trace' },
            h('div', { class: 'muted' }, `Matched across turns by id "${item.id}"`),
            h('div', { class: 'tracerow' }, trace.map((t) => h('button', { class: `tracecell ${t.item ? 'has' : 'gone'} ${t.turn === state.turn ? 'on' : ''}`,
                                                              onclick: () => set({ turn: t.turn }) },
                h('div', null, `turn ${t.turn}`),
                h('div', { class: 'muted' }, t.item ? `#${t.item.number} · ${t.fan.anchors.length} anchor${t.fan.anchors.length === 1 ? '' : 's'}` : 'absent'),
                t.fan ? h('div', { class: 'muted' }, t.fan.blocks.join(' ') || '—') : null))));
    }

    // ---- inspector: a block's attachments and history ---------------------------------------------------------------------------------------------

    function renderInspector() {
        const doc = state.doc;
        if (!state.block) {
            const orph = M.orphans(doc, state.turn);
            put(part('inspector'), h('h2', null, 'Inspector'),
                h('p', { class: 'muted' }, 'Select a block (in the code, the block list, or a callout) to see every item anchored to it and its history.'),
                orph.length ? h('div', null, h('h3', null, `Orphans at turn ${state.turn}`), orph.map((hit) => itemLink(hit, 1, `${M.itemKey(hit.layer, hit.item)}:${hit.item.anchors.indexOf(hit.anchor)}`))) : null,
                extensionPanels('inspector'));
            return;
        }
        const id = state.block;
        const r = M.resolveId(doc, state.turn, id);
        const hist = M.blockHistory(doc, id);
        const target = r.block ? r.block.id : id;
        const hits = r.block ? M.attachedTo(doc, state.turn, target) : M.orphans(doc, state.turn).filter((hit) => hit.resolved.orphanId === id);
        const byLayer = new Map();
        for (const hit of hits) {
            if (!byLayer.has(hit.layer)) byLayer.set(hit.layer, new Map());
            const m = byLayer.get(hit.layer);
            if (!m.has(hit.item)) m.set(hit.item, []);
            m.get(hit.item).push(hit);
        }
        put(part('inspector'),
            h('div', { key: `block:${id}`, class: 'insphead' },
                h('div', null, h('span', { class: 'bid big' }, r.block?.fold ? '' : id), ' ', h('strong', null, r.block ? r.block.name : hist.names[hist.names.length - 1] || '')),
                r.block ? h('div', { class: 'muted' }, `${r.block.path} · ${linesLabel(r.block)} · `, h('code', null, r.block.signature || '')) : null,
                r.status === 'merged' ? h('div', { class: 'note merged' }, `merged into ${r.block.id} (${r.via.join(' → ')} → ${r.block.id})`) : null,
                r.status === 'orphan' ? h('div', { class: 'note orphan' }, `retired at turn ${state.turn} without a successor: its items are orphans`) : null,
                r.status === 'unknown' ? h('div', { class: 'note' }, `not present at turn ${state.turn}`) : null,
                h('button', { class: 'btn small close', title: 'Clear selection', onclick: () => set({ block: '' }) }, '×')),
            // A repository has no layers and no history.
            doc.lazy ? null : [
                h('h3', null, `Anchored here at turn ${state.turn}`),
                hits.length ? [...byLayer].map(([layer, items]) => h('div', { key: `layer:${layer}`, class: 'attached' },
                    h('div', { class: 'attached-layer' }, chip(layer), h('span', { class: 'muted' }, ` ${items.size} item${items.size === 1 ? '' : 's'}`)),
                    [...items].map(([item, list]) => itemLink(list[0], list.length)))) : h('p', { class: 'muted' }, 'Nothing in any layer.'),
                h('h3', null, 'History'),
                historyView(hist)],
            extensionPanels('inspector'));
    }

    function itemLink(hit, n = 1, rowKey = M.itemKey(hit.layer, hit.item)) {
        const key = M.itemKey(hit.layer, hit.item);
        const extra = hit.item.anchors.length > 1 ? ` (1→${hit.item.anchors.length})` : '';
        return h('button', { key: rowKey, class: 'itemlink', onclick: () => set({ centre: hit.layer, item: key, a: hit.item.anchors.indexOf(hit.anchor) >= 0 ? fanIndex(hit) : 0, fix: '', trace: '' }) },
            h('span', { class: 'num' }, `#${hit.item.number}`), h('span', null, hit.item.title),
            h('span', { class: 'muted' }, `${n > 1 ? ` ×${n}` : ''}${extra}`),
            hit.resolved.status === 'merged' ? h('span', { class: 'tag st-merged' }, `via ${hit.anchor.blockId}`) : null);
    }

    // Index of a hit's anchor within the item's fan-out order (files, then lines), so the callout opens on it.
    function fanIndex(hit) {
        const fan = M.fanOut(state.doc, state.turn, hit.item);
        return Math.max(0, fan.anchors.findIndex((a) => a.anchor === hit.anchor));
    }

    const CARRY_TEXT = {
        added: () => 'added',
        kept: () => 'kept (same signature)',
        resigned: (e) => `signature changed${e.detail ? ` from ${e.detail}` : ''}`,
        renamed: (e) => `renamed from ${e.detail}`,
        revived: () => 'revived (written again)',
        retired: () => 'retired: items orphaned',
        merged: (e, id) => (e.id === id ? `merged into ${e.detail}` : `absorbed ${e.id}`),
    };

    function historyView(hist) {
        const layersEver = new Set(hist.timeline.flatMap((t) => Object.keys(t.layers)));
        return h('div', { key: `history:${hist.id}`, class: 'history' },
            h('div', { class: 'histsum' },
                hist.names.length > 1 ? h('div', null, 'Names: ', hist.names.join(' → ')) : null,
                hist.paths.length > 1 ? h('div', null, 'Files: ', hist.paths.join(', ')) : null,
                hist.mergedFrom.length ? h('div', null, 'Absorbed: ', hist.mergedFrom.map((m) => h('button', { class: 'linkish', onclick: () => selectBlock(m) }, m))) : null,
                h('div', null, 'Layers ever attached: ', layersEver.size ? [...layersEver].map((l) => chip(l)) : h('span', { class: 'muted' }, 'none'))),
            hist.timeline.map((t) => h('div', { key: t.turn, class: `histrow st-${t.status} ${t.turn === state.turn ? 'on' : ''}`, onclick: () => set({ turn: t.turn }) },
                h('div', { class: 'histturn' }, `turn ${t.turn}`, h('span', { class: `tag st-${t.status}` }, t.status === 'merged' ? `→ ${t.mergedInto}` : t.status)),
                h('div', { class: 'histbody' },
                    t.events.map((e) => h('div', { class: `ev c-${e.carry}` }, (CARRY_TEXT[e.carry] || ((x) => x.carry))(e, hist.id))),
                    t.status === 'live' && !t.events.some((e) => e.id === hist.id) ? h('div', { class: 'ev muted' }, t.changed ? 'text changed' : 'unchanged') : null,
                    t.status === 'live' && t.changed && t.events.some((e) => e.id === hist.id && !['added', 'revived'].includes(e.carry))
                        ? h('div', { class: 'ev muted' }, 'text changed') : null,
                    t.revisions.length ? h('div', { class: 'revs' }, t.revisions.map((rv) => h('span', { class: 'rev', title: `lines ${rv.from}-${rv.to} of r${rv.base}, Δ${rv.delta}` },
                        `r${rv.revision} ${rv.by}`))) : null,
                    Object.keys(t.layers).length ? h('div', { class: 'histlayers' }, Object.entries(t.layers).map(([l, items]) => chip(l, `${l} ${items.length}`))) : null))));
    }

    // ---- keyboard: [ and ] step anchors, , and . step turns --------------------------------------------------------------------------------------

    on(host, 'keydown', (e) => {
        if (!state.doc || e.target.tagName === 'INPUT') return;
        const turns = state.doc.turnNumbers, i = turns.indexOf(state.turn);
        if (e.key === ',' && i > 0) set({ turn: turns[i - 1] });
        else if (e.key === '.' && i < turns.length - 1) set({ turn: turns[i + 1] });
        else if ((e.key === '[' || e.key === ']') && state.item) {
            const open = findItem(state.item);
            if (!open) return;
            const n = open.item.anchors.length;
            set({ a: (state.a + (e.key === ']' ? 1 : -1) + n) % n });
        }
    });

    function connectProvider(pin) {
        requestedPin = readerPin = pin;
        source = pin ? browser.S0CanvasProviders.pinnedProvider(provider, pin) : provider;
        state.connection = { status: 'Connecting' };
        providerReader = browser.S0CanvasProviders.createProviderReader(source, {
            commit: acceptProviderCut, updateFeeds: acceptStreams, pin,
        });
        extensions = compileExtensions([]);
        if (!pin) readFocusRoute();
        readFocusSourceRoute();
        readTranscriptRoute();
        render();
        renderProvider();
        refreshProvider();
    }

    const unsubscribe = route?.subscribe(() => {
        if (replay) {
            stopReplay();
            readTranscriptRoute();
            if (hasContextRoute()) readHash();
            else readReplayRoute();
            render();
            syncTranscript();
            return;
        }
        const pin = providerReader ? pinFromRoute() : null;
        if (pin && (focusMode !== 'pinned' || pin !== cutPin) && pin !== requestedPin) {
            disconnectProvider();
            providerEverOpened = false;
            providerFailures = 0;
            Object.assign(state, documentView(), { docs: [], doc: null, docIdx: 0, page: '' });
            showProblems([]);
            connectProvider(pin);
            return;
        }
        if (providerReader) {
            readTranscriptRoute();
            if (savedTranscript && !savedTranscript.version && !savedTranscript.error) refreshProvider();
        }
        if (focusMode === 'pinned' && !hasContextRoute()) return;
        if (activityPart && focusMode !== 'pinned') {
            readFocusRoute();
            readFocusSourceRoute();
        }
        if (state.docs.length) {
            readHash();
            if (pendingFocusSource) state.doc = null;
            render();
        }
        else if (!providerReader && !repo && routeHash().length > 1 && !replayFromRoute()) loadDemo(true);
        if (activityPart && providerReader) requestActivity();
    });

    if (streamsPart) streamsPart.hidden = true;
    if (repository) {
        connectRepository(repository);
    } else if (provider) {
        connectProvider(pinFromRoute());
    } else if (bundle) {
        request(bundle, { signal: lifetime.signal })
            .then((r) => { if (!r.ok) throw new Error(`${r.status} ${r.statusText}`); return r.json(); })
            .then((entries) => load(entries, 'bundle'))
            .catch((e) => {
                if (lifetime.signal.aborted) return;
                render();
                part('problems').hidden = false;
                part('problems').textContent = `Could not load ${bundle}: ${e.message}. A bundle needs the page served (npm run serve).`;
            });
    } else if (routeHash().length > 1 && demo && !replayFromRoute()) loadDemo(true);
    else render();

    function destroy() {
        if (lifetime.signal.aborted) return;
        lifetime.abort();
        stopReplay();
        replay = undefined;
        disconnectRepository();
        disconnectProvider();
        renderReplay();
        unsubscribe?.();
        for (const name of ['nav', 'centre', 'inspector', 'turns', 'problems', 'doc-select']) put(part(name));
        for (const name of ['problems', 'doc-select', 'load-demo', 'drop']) part(name).hidden = true;
    }

    return { load, state, render, refreshProvider, settled, destroy };
}

function canvasBrowserRoute(browser) {
    return {
        read: () => browser.location.hash,
        replace: (hash) => browser.history.replaceState(null, '', hash || browser.location.pathname + browser.location.search),
        subscribe: (callback) => {
            browser.addEventListener('hashchange', callback);
            return () => browser.removeEventListener('hashchange', callback);
        },
    };
}

window.S0CanvasViewer = { mount: mountCanvasViewer, browserRoute: canvasBrowserRoute };
