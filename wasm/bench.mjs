// Compare equivalent JSON and native block-table projections through the same row window.
import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { gzipSync } from 'node:zlib';
import { readFileSync, statSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { createReader, WINDOW } from './reader.mjs';
import { openReference } from './reference.mjs';
import { openJSON } from './json.mjs';
import { makeFrames, root } from './fixtures.mjs';
import { percentile } from '../tools/k0/judge.mjs';
import { builtExecutable } from '../tools/launch.mjs';

const directory = join(root, 'out', 'wasm');
const wasm = join(directory, 'reader.wasm');
const glue = join(directory, 'reader.mjs');
const exe = builtExecutable();
if (!exe) throw new Error('sub0canvas is not built (set SUB0CANVAS_EXE)');
const frames = makeFrames(exe, { includeReference: true });
const files = { one: 'one', large: 'outline', reference: 'reference' };
for (const [name, bytes] of Object.entries(frames)) writeFileSync(join(directory, files[name] + '.bin'), bytes);
const native = process.env.SUB0CANVAS_NATIVE_READER || join(root, 'build', 'default', 'native_block_reader');
const json = Object.fromEntries(Object.entries(frames).map(([name, bytes]) => {
    const projected = execFileSync(native, [], { input: bytes, maxBuffer: 16 * 1024 * 1024 });
    writeFileSync(join(directory, files[name] + '.json'), projected);
    return [name, projected];
}));
const invalid = Buffer.from(frames.one);
invalid[24] ^= 1;
writeFileSync(join(directory, 'incompatible.bin'), invalid);
const stats = (samples) => ({ p50: percentile(samples, 50), p95: percentile(samples, 95) });
const measure = (body) => { const t = performance.now(); const result = body(); return [result, performance.now() - t]; };
const [moduleBytes, readModuleMs] = measure(() => readFileSync(wasm));
const start = performance.now();
await WebAssembly.compile(moduleBytes);
const compileMs = performance.now() - start;
const instantiateAt = performance.now();
const reader = await createReader();
const loadReaderMs = performance.now() - instantiateAt;
const report = { unit: 'ms', wasmBytes: statSync(wasm).size, glueBytes: statSync(glue).size, readModuleMs, compileMs, loadReaderMs, frames: {} };
try {
    for (const [name, bytes] of Object.entries(frames)) {
        const samples = { wasmCopy: [], wasmValidate: [], wasmWindow: [], wasmTotal: [], jsValidate: [], jsWindow: [], jsTotal: [], jsonParseValidate: [], jsonWindow: [], jsonTotal: [] };
        const binary = openReference(bytes);
        const parsed = openJSON(json[name]);
        const count = binary.count;
        assert.equal(count, { one: 1, large: 4800, reference: 20000 }[name]);
        assert.equal(parsed.count, count);
        const first = Math.max(0, count - WINDOW), size = count - first;
        assert.deepEqual(parsed.window(first, size), binary.window(first, size));
        function runWasm() {
            const started = performance.now();
            const [, copy] = measure(() => reader.copy(bytes));
            const [actual, validate] = measure(() => reader.validate());
            const [rows, window] = measure(() => reader.window(first, size));
            if (actual !== count || rows.length !== size) throw new Error('wrong Wasm fixture');
            return { wasmCopy: copy, wasmValidate: validate, wasmWindow: window, wasmTotal: performance.now() - started };
        }
        function runJS() {
            const started = performance.now();
            const [table, validate] = measure(() => openReference(bytes));
            const [rows, window] = measure(() => table.window(first, size));
            if (rows.length !== size) throw new Error('wrong JavaScript fixture');
            return { jsValidate: validate, jsWindow: window, jsTotal: performance.now() - started };
        }
        function runJSON() {
            const started = performance.now();
            const [table, validate] = measure(() => openJSON(json[name]));
            const [rows, window] = measure(() => table.window(first, size));
            if (table.count !== count || rows.length !== size) throw new Error('wrong JSON fixture');
            return { jsonParseValidate: validate, jsonWindow: window, jsonTotal: performance.now() - started };
        }
        const order = [[runJSON, runJS, runWasm], [runJS, runWasm, runJSON], [runWasm, runJSON, runJS],
            [runWasm, runJS, runJSON], [runJSON, runWasm, runJS], [runJS, runJSON, runWasm]];
        for (let i = 0; i < 330; i++) {
            for (const run of order[i % order.length]) {
                const measurement = run();
                if (i >= 30) for (const [key, value] of Object.entries(measurement)) samples[key].push(value);
            }
        }
        report.frames[name] = { nativeBytes: bytes.length, nativeGzipBytes: gzipSync(bytes).length, jsonBytes: json[name].length,
            jsonGzipBytes: gzipSync(json[name]).length, rows: count, window: size, wasmMemoryBytes: reader.memoryBytes(),
            ...Object.fromEntries(Object.entries(samples).map(([key, value]) => [key, stats(value)])) };
    }
} finally {
    reader.release();
}
writeFileSync(join(directory, 'decoder-timing.json'), JSON.stringify(report, null, 2) + '\n');
console.log(JSON.stringify(report, null, 2));
