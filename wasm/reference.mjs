// Independent v1 decoder used as the JavaScript control. Both paths validate the same frame and materialize the same window.
import { MAX_FRAME, WINDOW } from './reader.mjs';

const decoder = new TextDecoder();
const HEADER = 32, TABLE = 36, UNKNOWN = 16, ROW = 40;
const MAGIC0 = 0x414e3053, MAGIC1 = 0x45564954; // S0NATIVE, two little-endian words

export function openReference(bytes) {
    const reject = () => { throw new Error('invalid native block table'); };
    if (bytes.length < HEADER + TABLE || bytes.length > MAX_FRAME) reject();
    const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    const u32 = (at) => view.getUint32(at, true);
    if (u32(0) !== MAGIC0 || u32(4) !== MAGIC1 || u32(8) !== 0x10001 || u32(12) !== 1 ||
        u32(16) !== bytes.length - HEADER || u32(20) !== 0 || u32(24) !== 906796549 || u32(28) !== 3510053877) reject();
    const unknownCount = u32(56), count = u32(60), arenaSize = u32(64);
    const start = HEADER + TABLE + unknownCount * UNKNOWN, arena = start + count * ROW;
    if (u32(48) > 0x7fffffff || u32(52) > 1 || arena + arenaSize !== bytes.length) reject();
    const contains = (offset) => u32(offset) + u32(offset + 4) <= arenaSize;
    if (!contains(32) || !contains(40)) reject();
    for (let i = HEADER + TABLE; i < start; i += UNKNOWN)
        if (!contains(i) || !contains(i + 8)) reject();
    for (let i = start; i < arena; i += ROW) {
        const first = u32(i + 32), last = u32(i + 36);
        if (!contains(i) || !contains(i + 8) || !contains(i + 16) || !contains(i + 24) || u32(i + 12) === 0 ||
            first === 0 || last < first || last > 0x7fffffff) reject();
    }
    return {
        count,
        window(first, size) {
            if (!Number.isInteger(first) || !Number.isInteger(size) || first < 0 || size < 0 || size > WINDOW || first + size > count)
                throw new RangeError('invalid row window');
            let offset = start + ROW * first;
            const text = () => {
                const from = arena + u32(offset), length = u32(offset + 4);
                offset += 8;
                return decoder.decode(bytes.subarray(from, from + length));
            };
            return Array.from({ length: size }, () => {
                const row = { id: text(), path: text(), name: text(), signature: text(), first: u32(offset), last: u32(offset + 4) };
                offset += 8;
                return row;
            });
        },
    };
}
