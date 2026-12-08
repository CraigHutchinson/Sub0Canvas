#!/usr/bin/env node
// Reads a project's requirements, area specs and sources as its settings file says, and prints the trace matrix. `--check` prints only the faults and fails on any.
import { readFileSync, readdirSync, existsSync } from 'node:fs';
import { dirname, join, relative, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { trace, markdownMatrix } from './trace.mjs';

const walk = (dir, extensions) => readdirSync(dir, { withFileTypes: true }).flatMap((entry) => {
    const full = join(dir, entry.name);
    if (entry.isDirectory()) return ['node_modules', 'build', 'out'].includes(entry.name) ? [] : walk(full, extensions);
    return extensions.some((e) => entry.name.endsWith(e)) ? [full] : [];
});

/** The inputs of `trace` for the project at `root` with `settings`. */
export function gather(root, settings) {
    const read = (path) => readFileSync(path, 'utf8');
    const areasDir = join(root, settings.areas);
    return {
        requirements: read(join(root, settings.requirements)),
        areas: readdirSync(areasDir, { withFileTypes: true }).filter((e) => e.isDirectory() && existsSync(join(areasDir, e.name, 'spec.md')))
            .map((e) => ({ name: e.name, spec: read(join(areasDir, e.name, 'spec.md')) })),
        sources: settings.sources.flatMap((dir) => walk(join(root, dir), settings.extensions)).map((path) => ({ path: relative(root, path).replaceAll('\\', '/'), text: read(path) })),
        covered: settings.covered,
    };
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
    const args = process.argv.slice(2);
    const at = args.indexOf('--settings');
    const file = at >= 0 ? resolve(args[at + 1]) : join(dirname(fileURLToPath(import.meta.url)), 'settings.json');
    const settings = JSON.parse(readFileSync(file, 'utf8'));
    const result = trace(gather(resolve(dirname(file), settings.root), settings));
    if (args.includes('--check')) process.stdout.write(result.faults.map((f) => `${f}\n`).join(''));
    else if (args.includes('--json')) process.stdout.write(`${JSON.stringify(result, null, 2)}\n`);
    else process.stdout.write(markdownMatrix(result));
    process.exitCode = result.faults.length ? 1 : 0;
}
