// Compact adjacent blank source lines for display while retaining their original coordinates.
export function compactBlankRows(rows) {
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
export function combineSignatureRows(rows, scopes) {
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
