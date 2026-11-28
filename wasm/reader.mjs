// Browser/Node adapter for the generated module. No typed-array view survives a call that can grow Wasm memory.
export const WINDOW = 128;
export const MAX_FRAME = 64 * 1024 * 1024;
const DEFAULT_MODULE = new URL('../out/wasm/reader.mjs', import.meta.url);
const decoder = new TextDecoder();

export async function createReader(load = () => import(DEFAULT_MODULE)) {
    const { default: createModule } = await load();
    const module = await createModule();
    let base = 0, count = -1;
    const release = () => {
        module._releaseFrame();
        base = 0;
        count = -1;
    };
    return {
        copy(bytes) {
            release();
            if (!(bytes instanceof Uint8Array) || bytes.length === 0 || bytes.length > MAX_FRAME) throw new Error('invalid frame length');
            base = module._prepareFrame(bytes.length);
            if (!base) throw new Error('could not allocate frame');
            module.HEAPU8.set(bytes, base);
        },
        validate() {
            if (!base) throw new Error('no frame loaded');
            count = module._openFrame();
            if (count < 0) { release(); throw new Error('invalid native block table'); }
            return count;
        },
        window(first, size) {
            if (!Number.isInteger(first) || !Number.isInteger(size) || first < 0 || size < 0 || size > WINDOW || count < 0 || first + size > count)
                throw new RangeError('invalid row window');
            const offset = module._readWindow(first, size);
            if (!offset) throw new Error('could not read row window');
            const words = module.HEAPU32, bytes = module.HEAPU8;
            let index = offset / 4;
            const text = () => {
                const start = base + words[index++], length = words[index++];
                return decoder.decode(bytes.subarray(start, start + length));
            };
            return Array.from({ length: size }, () => ({
                id: text(), path: text(), name: text(), signature: text(), first: words[index++], last: words[index++],
            }));
        },
        memoryBytes: () => module.HEAPU8.buffer.byteLength,
        release,
    };
}
