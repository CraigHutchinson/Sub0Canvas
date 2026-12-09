// The folding model both hosts draw (docs/FOLDING.md): the Canvas shell and the folding lab. Pure: no DOM, no I/O. `sub0canvas fold --request` plans a view;
// this turns its result into rows to display and keeps the list of a reader's actions on it.
//
// Works as a classic browser script (window.S0Fold) and as a CommonJS module (require('./fold-model.js')).
(function (root, factory) {
    const api = factory();
    if (typeof module === 'object' && module.exports) module.exports = api;
    else root.S0Fold = api;
})(typeof globalThis !== 'undefined' ? globalThis : this, function () {
    'use strict';

    // Compact adjacent blank source lines for display while retaining their original coordinates.
    function compactBlankRows(rows) {
        const result = [];
        for (const row of rows) {
            const first = row.displayFirst ?? row.first ?? row.line;
            const last = row.last ?? row.line;
            const blank = row.blank === true || (row.kind === 'source' && !row.text.trim());
            const previous = result.at(-1);
            const adjacent = previous && previous.last + 1 === first;
            if (blank && adjacent) {
                previous.last = last;
            } else if (adjacent && previous.blank) {
                result[result.length - 1] = { row, first: previous.first, last, blank };
            } else {
                result.push({ row, first, last, blank });
            }
        }
        return result;
    }

    // Keep a single-line signature beside the control for its immediately following folded body.
    function combineSignatureRows(rows, scopes) {
        const callable = new Map(scopes.filter(({ kind }) => ['function', 'method', 'command', 'heading'].includes(kind))
            .map((scope) => [scope.target, scope]));
        const result = [];
        for (const row of rows) {
            const previous = result.at(-1);
            const scope = row.kind === 'fold' ? callable.get(row.target) : undefined;
            if (scope && previous?.kind === 'source' && previous.line === scope.nameLine && previous.line + 1 === row.first) {
                result[result.length - 1] = { ...row, displayFirst: previous.line, signature: previous.text };
            } else {
                result.push(row);
            }
        }
        return result;
    }

    function isFileAction(entry, path) {
        return entry.action.target === '' || entry.action.target === path;
    }

    // Undo an open action and the later opens that depend on that scope.
    function foldBackActions(actions, index, path) {
        const scope = actions[index];
        if (!scope) return actions;
        const wholeFile = isFileAction(scope, path);
        return actions.filter((entry, at) => {
            if (at < index) return true;
            if (at === index) return false;
            if (wholeFile || entry.action.target === scope.action.target) return false;
            if (!scope.range || !entry.range || isFileAction(entry, path) ||
                entry.range.first < scope.range.first || entry.range.last > scope.range.last) return true;
            if (scope.range.first === entry.range.first && scope.range.last === entry.range.last &&
                scope.parents && entry.parents) return !entry.parents.includes(scope.action.target);
            return false;
        });
    }

    // Without a previous file unfold, close the ad hoc opens above the chosen file summary.
    function foldBackFileActions(actions, path) {
        const root = actions.findLastIndex((entry) => isFileAction(entry, path));
        if (root >= 0 && !['summary', 'setFoldLevel'].includes(actions[root].action.kind)) return foldBackActions(actions, root, path);
        return actions.slice(0, root + 1);
    }

    // One gesture step per 28 pixels, with the same bounds as the explicit controls.
    function levelDrag(level, apply, dx, dy, levelCount, applyCount) {
        const shift = (index, delta, count) => Math.min(count - 1, Math.max(0, index + Math.trunc(delta / 28)));
        if (Math.max(Math.abs(dx), Math.abs(dy)) < 28) return undefined;
        return { level: shift(level, dx, levelCount), apply: shift(apply, dy, applyCount) };
    }


    // Remove shadowed absolute commands within a run of settings, then use the planner to
    // prove which remaining commands can disappear from a full-file snapshot.
    async function compactFoldRequests(actions, path, matches, { projected, cancelled } = {}) {
        const seen = new Set();
        const shadowed = actions.slice();
        for (let index = actions.length - 1; index >= 0; index--) {
            const action = actions[index];
            if (action.kind !== 'setFoldLevel') { seen.clear(); continue; }
            const key = JSON.stringify([action.target, action.scope]);
            if (seen.has(key)) shadowed[index] = undefined;
            if (action.target !== path || action.level !== 'full') seen.add(key);
        }
        let kept = actions;
        const candidate = shadowed.filter(Boolean);
        if (cancelled?.()) return kept;
        if (candidate.length < kept.length && await matches(candidate)) kept = candidate;
        // Cropped projections omit hidden grades. Only remove settings superseded by a
        // later write to the exact same target and scope in this case.
        if (projected || kept.length === 0 || cancelled?.()) return kept;
        if (await matches([])) return [];
        for (let i = 0; i < kept.length && kept.length > 1 && !cancelled?.();) {
            const without = kept.toSpliced(i, 1);
            if (await matches(without)) kept = without;
            else i++;
        }
        return kept;
    }

    function foldActionInput(path, action) {
        if (action.kind === 'revealSourceRange') return { reveal: action.target };
        if (action.scope === 'target') return { target: action.target, fold: action.level };
        const wildcard = action.scope === 'children' ? '*' : '**';
        const target = action.target === path ? path + '#' + wildcard :
            (action.target.startsWith(path + '#') ? action.target : path + '#' + action.target) + '/' + wildcard;
        return { target, fold: action.level };
    }

    // Printable POSIX shell arguments for the native terminal client.
    function foldTerminalCommand(input) {
        const { path, level, requests, budget, autoExpandBodyLines, textFormat, lineNumbers } = input;
        const levelWord = (name) => name === 'signatures' ? 'context' : name;
        const args = ['sub0canvas', 'fold', path, levelWord(level), '--root', 'fixtures/fold-lab/sample'];
        for (const action of requests ?? []) {
            if (action.reveal) args.push('--reveal', action.reveal);
            else args.push('--fold', action.target, levelWord(action.fold));
        }
        if (textFormat && textFormat !== 'descriptive') args.push('--format', textFormat);
        if (lineNumbers && lineNumbers !== 'all') args.push('--line-numbers', lineNumbers);
        if (budget !== undefined) args.push('--budget', String(budget));
        if (autoExpandBodyLines) args.push('--short-bodies', String(autoExpandBodyLines));
        return args.map((arg) => /^[\w./-]+$/.test(arg) ? arg : "'" + arg.replaceAll("'", "'\\''") + "'").join(' ');
    }

    const rangePattern = /^\d+-\d+$/;

    /**
     * What a host draws for a folding result (`sub0canvas fold --request` with `structure`): one entry per displayed row, with the lines it covers, the text,
     * the scope it names and the control it offers (`level` for a scope, `reveal` for a folded range that has none).
     */
    function foldRows(result) {
        const scopes = result.structure?.scopes ?? [];
        const scopeByTarget = new Map(scopes.map((scope) => [scope.target, scope]));
        const scopeByLine = new Map(scopes.filter((scope) => scope.last > scope.first).map((scope) => [scope.nameLine, scope]));
        return compactBlankRows(combineSignatureRows(result.rows, scopes)).map((display) => {
            const { row } = display;
            if (row.kind === 'notice') return { kind: row.kind, row, display, text: row.text };
            const first = row.first ?? row.line;
            const last = row.last ?? first;
            const range = first + '-' + last;
            const lines = first === last ? String(first) : first + '–' + last;
            const wholeFile = row.target === result.path && first === 1 && last === result.structure?.lines;
            const scope = row.kind === 'source' ? scopeByLine.get(row.line) : scopeByTarget.get(row.target);
            let control = null;
            if (wholeFile) control = { kind: 'level', target: result.path, name: 'file', level: result.structure.level };
            else if (scope && !rangePattern.test(scope.target)) {
                control = { kind: 'level', target: scope.target, name: scope.name || scope.kind, level: scope.level ?? row.level, first: scope.first, last: scope.last };
            } else if (row.kind === 'fold') control = { kind: 'reveal', target: range };
            return {
                kind: row.kind, row, display, first, last, range, lines, wholeFile, control,
                scoped: Boolean(row.target && (wholeFile || row.target !== result.path)),
                label: row.signature ? display.first + '–' + last : row.kind === 'source' && display.first !== display.last ? display.first + '–' + display.last : lines,
                includesBlank: display.first !== (row.displayFirst ?? first) || display.last !== last,
                text: row.signature ?? (row.role === 'file-content' ? 'File content' : row.text),
                // The scope the row names, else the innermost one that holds it, else its own lines: what a reference to the row names.
                holder: scope ?? scopes.findLast((candidate) => candidate.first <= first && candidate.last >= last) ?? { target: range, first, last },
            };
        });
    }

    /** The lines a target of a result covers, or undefined. */
    function rangeFor(result, target) {
        if (target === result?.path && result.structure?.lines) return { first: 1, last: result.structure.lines };
        const match = /^(\d+)-(\d+)$/.exec(target);
        if (match) return { first: Number(match[1]), last: Number(match[2]) };
        const scopes = result?.structure?.scopes ?? [];
        const exact = scopes.find((scope) => scope.target === target);
        const named = scopes.filter((scope) => scope.name === target);
        const row = exact ?? (named.length === 1 ? named[0] : undefined) ?? result?.rows.find((row) => row.kind === 'fold' && row.target === target);
        return row ? { first: row.first, last: row.last } : undefined;
    }

    /** The targets of the scopes around a target, innermost first, or undefined when it is no scope. */
    function parentTargets(result, target) {
        const scopes = result?.structure?.scopes;
        const scope = scopes?.find((candidate) => candidate.target === target);
        if (!scope) return undefined;
        const parents = [];
        for (let index = scope.parent; index !== undefined; index = scopes[index].parent) parents.push(scopes[index].target);
        return parents;
    }

    // ---- the root: a project, a folder or a file as the anchor of one folded view (docs/FOLDING.md 11.2a) --------------------------------------------

    /** The address of a root folder in a request: `./` for the project, `dir/` for a folder. */
    const folderAddress = (path) => (path ? path.replace(/\/*$/, '/') : './');

    /**
     * The request `sub0canvas fold --request` takes for a root: `documents` is the tree (a document with no `text` is listed and not read), `base` is the level of
     * everything under the root (`''` leaves the library's default, which reads nothing), and `sets` are the reader's levels per folder or file, later ones
     * beating earlier ones.
     */
    function rootRequest({ root, base, sets, documents, budget }) {
        const requests = [];
        if (base) requests.push({ target: folderAddress(root), fold: base, apply: 'subtree' });
        for (const entry of sets) requests.push(entry);
        return { root: root ? folderAddress(root) : '', level: base || 'names', documents, requests, ...(budget ? { budget } : {}) };
    }

    const setKey = (entry) => (entry.reveal ? 'reveal:' + entry.reveal : entry.target);

    /**
     * The reader's levels after one more: a level of `''` takes the setting away (with every setting inside a file or folder it names), `line` on a folder
     * or a file folds it back (so what was opened inside goes too). Pure; the list holds at most 64 (what one request takes).
     */
    function setRootLevel(sets, entry) {
        const folds = entry.fold === '' || entry.fold === 'line';
        const kept = sets.filter((one) => {
            if (setKey(one) === setKey(entry)) return false;
            if (!folds) return true;
            const target = one.reveal ?? one.target;
            return entry.target.endsWith('/') ? !(target.startsWith(entry.target) && target !== entry.target) : !target.startsWith(entry.target + '#');
        });
        return (entry.fold === '' ? kept : [...kept, entry]).slice(-64);
    }

    /**
     * The rows of a root's answer, classified for drawing: `folder` (with `open` when its children follow), `file` (`open` with a header, else a name only), `run`
     * (files left out between named ones), `source` and `fold` (a file's own lines, numbered by the file), `unread` (a listed file whose text was not given:
     * the host reads it and asks again) and `notice`. Each has the `path` it belongs to and a `depth` for indentation.
     */
    function rootEntries(answer) {
        const rows = answer.rows ?? [];
        const depthOf = (path) => (path === './' ? 0 : path.split('/').filter(Boolean).length);
        return rows.map((row, i) => {
            const path = row.path;
            const base = { row, path, depth: depthOf(path) };
            if (row.kind === 'source') return { ...base, kind: 'source', line: row.line, text: row.text };
            if (row.kind === 'fold') return { ...base, kind: 'fold', first: row.first, last: row.last, target: row.target, level: row.level, text: row.text };
            if (row.kind === 'notice') {
                const unread = /^\(source unavailable for (.+)\)$/.exec(row.text);
                return unread ? { ...base, kind: 'unread', path: unread[1], text: row.text } : { ...base, kind: 'notice', text: row.text };
            }
            if (row.text.startsWith('(')) return { ...base, kind: 'notice', text: row.text };
            if (row.text.startsWith('=== ')) return { ...base, kind: 'file', open: true, name: path.slice(path.lastIndexOf('/') + 1), text: row.text };
            if (row.text.startsWith('... ')) return { ...base, kind: row.text.includes(' more folders') ? 'more' : 'run', text: row.text.replace(/\s*\([^)]*\)$/, '') };
            if (path.endsWith('/')) {
                const next = rows[i + 1];
                const open = Boolean(next && (path === './' || (next.path.startsWith(path) && (next.path !== path || next.text.startsWith('... ')))));
                return { ...base, kind: 'folder', open, name: path === './' ? 'project' : path.slice(path.slice(0, -1).lastIndexOf('/') + 1), text: row.text };
            }
            return { ...base, kind: 'file', open: false, name: path.slice(path.lastIndexOf('/') + 1), text: row.text };
        });
    }

    /** Whether `path` can anchor a view: a repository-relative folder, no `..` or empty segment. */
    const validFolder = (path) => typeof path === 'string' && path.length > 0 && path.length <= 1024 && !path.startsWith('/') && !path.endsWith('/') &&
        !path.includes('\0') && path.split('/').every((part) => part !== '' && part !== '.' && part !== '..');

    /** The reader's levels from a link (JSON): a list of at most 64 that this model would have made, anything else dropped. */
    function parseRootSets(text) {
        let list;
        try { list = JSON.parse(text ?? '[]'); } catch { return []; }
        if (!Array.isArray(list)) return [];
        const levels = ['line', 'names', 'signatures', 'declarations', 'full'];
        return list.slice(0, 64).filter((entry) => entry && typeof entry === 'object' &&
            (typeof entry.reveal === 'string' && entry.reveal.includes('#') && entry.reveal.length <= 1024 ||
             typeof entry.target === 'string' && entry.target.length > 0 && entry.target.length <= 1024 && levels.includes(entry.fold) &&
             (entry.apply === undefined || ['target', 'children', 'subtree'].includes(entry.apply))))
            .map((entry) => (entry.reveal ? { reveal: entry.reveal } : { target: entry.target, fold: entry.fold, ...(entry.apply ? { apply: entry.apply } : {}) }));
    }

    /** The folders and files a request would name: the paths of the unread files its answer asked for. */
    const unreadPaths = (answer) => (answer?.rows ?? []).flatMap((row) => {
        const unread = row.kind === 'notice' && /^\(source unavailable for (.+)\)$/.exec(row.text);
        return unread ? [unread[1]] : [];
    });

    return {
        folderAddress, rootRequest, setRootLevel, rootEntries, unreadPaths, validFolder, parseRootSets,
        compactBlankRows, combineSignatureRows, foldRows, rangeFor, parentTargets, rangePattern,
        isFileAction, foldBackActions, foldBackFileActions, levelDrag, compactFoldRequests, foldActionInput, foldTerminalCommand,
    };
});
