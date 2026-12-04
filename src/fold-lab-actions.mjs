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
        return !scope.range || !entry.range || isFileAction(entry, path) ||
            entry.range.first < scope.range.first || entry.range.last > scope.range.last;
    });
}

// Without a previous file unfold, close the ad hoc opens above the chosen file summary.
export function foldBackFileActions(actions, path) {
    const root = actions.findLastIndex((entry) => isFileAction(entry, path));
    if (root >= 0 && actions[root].action.kind !== 'summary') return foldBackActions(actions, root, path);
    return actions.slice(0, root + 1);
}
