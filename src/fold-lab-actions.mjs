export function isFileAction(entry, path) {
    return entry.action.target === '' || entry.action.target === path;
}

// Undo an open action and the later opens that depend on that scope.
export function foldBackActions(actions, index, path) {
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
export function foldBackFileActions(actions, path) {
    const root = actions.findLastIndex((entry) => isFileAction(entry, path));
    if (root >= 0 && !['summary', 'setFoldLevel'].includes(actions[root].action.kind)) return foldBackActions(actions, root, path);
    return actions.slice(0, root + 1);
}

// One gesture step per 28 pixels, with the same bounds as the explicit controls.
export function levelDrag(level, apply, dx, dy, levelCount, applyCount) {
    const shift = (index, delta, count) => Math.min(count - 1, Math.max(0, index + Math.trunc(delta / 28)));
    if (Math.max(Math.abs(dx), Math.abs(dy)) < 28) return undefined;
    return { level: shift(level, dx, levelCount), apply: shift(apply, dy, applyCount) };
}


// Remove shadowed absolute commands within a run of settings, then use the planner to
// prove which remaining commands can disappear from a full-file snapshot.
export async function compactFoldRequests(actions, path, matches, { projected, cancelled } = {}) {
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

export function foldActionInput(path, action) {
    if (action.kind === 'revealSourceRange') return { reveal: action.target };
    if (action.scope === 'target') return { target: action.target, fold: action.level };
    const wildcard = action.scope === 'children' ? '*' : '**';
    const target = action.target === path ? path + '#' + wildcard :
        (action.target.startsWith(path + '#') ? action.target : path + '#' + action.target) + '/' + wildcard;
    return { target, fold: action.level };
}

// Printable POSIX shell arguments for the native terminal client.
export function foldTerminalCommand(input) {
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
