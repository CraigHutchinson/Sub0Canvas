// Compact adjacent blank source lines for display while retaining their original coordinates.
export function compactBlankRows(rows) {
    const result = [];
    for (const row of rows) {
        const first = row.first ?? row.line;
        const last = row.last ?? row.line;
        const blank = row.kind === 'source' && !row.text.trim();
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
