import { MAX_FRAME, WINDOW } from './reader.mjs';

const decoder = new TextDecoder();
const text = (value) => typeof value === 'string';
const coordinate = (value) => Number.isInteger(value) && value >= 0 && value <= 0x7fffffff;

export function openJSON(bytes) {
    if (bytes.length > MAX_FRAME) throw new Error('invalid JSON block table');
    const table = JSON.parse(decoder.decode(bytes));
    if (!table || !text(table.requested) || !text(table.indexed) || !coordinate(table.ordinal)
        || typeof table.historyCut !== 'boolean' || !Array.isArray(table.unknown) || !Array.isArray(table.blocks))
        throw new Error('invalid JSON block table');
    for (const entry of table.unknown) {
        if (!entry || !text(entry.revision) || !text(entry.path)) throw new Error('invalid JSON block object');
    }
    const blocks = table.blocks;
    for (const row of blocks) {
        if (!row || !text(row.id) || !text(row.path) || !row.path || !text(row.name) || !text(row.signature)
            || !coordinate(row.first) || !coordinate(row.last) || row.first === 0 || row.last < row.first)
            throw new Error('invalid JSON block row');
    }
    return {
        count: blocks.length,
        window(first, size) {
            if (!Number.isInteger(first) || !Number.isInteger(size) || first < 0 || size < 0 || size > WINDOW || first + size > blocks.length)
                throw new RangeError('invalid row window');
            return blocks.slice(first, first + size);
        },
    };
}
