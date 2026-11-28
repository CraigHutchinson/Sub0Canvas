// Local decoder comparison. Uses the same bytes and row window for JavaScript and Wasm.
import { readFileSync, statSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { createReader, WINDOW } from './reader.mjs';
import { openReference } from './reference.mjs';
import { makeFrames, root } from './fixtures.mjs';

const directory = join(root, 'out', 'wasm');
const wasm = join(directory, 'reader.wasm');
const glue = join(directory, 'reader.mjs');
const exe = process.env.SUB0CANVAS_EXE || join(root, 'build', 'default', 'sub0canvas');
const frames = makeFrames(exe);
writeFileSync(join(directory, 'one.bin'), frames.one);
writeFileSync(join(directory, 'outline.bin'), frames.large);
const invalid = Buffer.from(frames.one);
invalid[24] ^= 1;
writeFileSync(join(directory, 'incompatible.bin'), invalid);
const percentile = (samples, n) => [...samples].sort((a, b) => a - b)[Math.ceil(samples.length * n) - 1];
const stats = (samples) => ({ p50: percentile(samples, 0.5), p95: percentile(samples, 0.95) });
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
        const samples = { wasmCopy: [], wasmValidate: [], wasmWindow: [], wasmTotal: [], jsValidate: [], jsWindow: [], jsTotal: [] };
        const count = openReference(bytes).count;
        const first = Math.max(0, count - WINDOW), size = count - first;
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
        for (let i = -30; i < 300; i++) {
            const measurement = i % 2 === 0 ? { ...runJS(), ...runWasm() } : { ...runWasm(), ...runJS() };
            if (i >= 0) for (const [key, value] of Object.entries(measurement)) samples[key].push(value);
        }
        report.frames[name] = { inputBytes: bytes.length, rows: count, window: size, wasmMemoryBytes: reader.memoryBytes(),
            ...Object.fromEntries(Object.entries(samples).map(([key, value]) => [key, stats(value)])) };
    }
} finally {
    reader.release();
}
writeFileSync(join(directory, 'decoder-timing.json'), JSON.stringify(report, null, 2) + '\n');
console.log(JSON.stringify(report, null, 2));
