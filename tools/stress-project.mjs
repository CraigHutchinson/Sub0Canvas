#!/usr/bin/env node
// A deterministic stress project for the viewer and folding: many languages, deep and wide folders, and the awkward files (binary, oversized, empty,
// CRLF, a very long line, non-ASCII names). Every byte follows from the index of the file, so two runs are identical and a test may pin counts and a digest;
// it never reads a clock, the environment or this repository, so mutating the code under test cannot change it.
//
//   node tools/stress-project.mjs DIR     writes the project to DIR and makes it a git repository with one fixed commit, which `SUB0CANVAS_REPOS=stress=DIR`
//                                         then names for `index.html?repo=stress`
import './git-env.mjs';
import { createHash } from 'node:crypto';
import { execFileSync } from 'node:child_process';
import { mkdirSync, writeFileSync, existsSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const pad = (n, width = 3) => String(n).padStart(width, '0');

const cpp = (m, i) => ({
    [`src/core/mod${pad(m)}/unit${pad(i)}.hpp`]: `#pragma once\nnamespace stress::m${m} {\nstruct Unit${i} { int value = ${i}; int twice() const; };\nint helper${i}(int x);\n}\n`,
    [`src/core/mod${pad(m)}/unit${pad(i)}.cpp`]: `#include "unit${pad(i)}.hpp"\nnamespace stress::m${m} {\nint Unit${i}::twice() const\n{\n    int sum = 0;\n    for (int k = 0; k < value; ++k) sum += k;\n    return sum * 2;\n}\nint helper${i}(int x)\n{\n    return x + ${i};\n}\n}\n`,
});
const js = (i) => `// module ${i}\nfunction compute${i}(a, b) {\n    const total = a + b + ${i};\n    return total * 2;\n}\nclass Widget${i} {\n    render() { return compute${i}(1, 2); }\n}\nmodule.exports = { compute${i}, Widget${i} };\n`;
const py = (i) => `"""Module ${i}."""\n\n\ndef compute_${i}(a, b):\n    total = a + b + ${i}\n    return total * 2\n\n\nclass Handler${i}:\n    def run(self):\n        return compute_${i}(1, 2)\n`;
const ts = (i) => `export interface Shape${i} { sides: number }\nexport function area${i}(s: Shape${i}): number {\n    return s.sides * ${i};\n}\n`;
const go = (i) => `package stress\n\nfunc Compute${i}(a, b int) int {\n\ttotal := a + b + ${i}\n\treturn total * 2\n}\n`;
const rs = (i) => `pub fn compute_${i}(a: i32, b: i32) -> i32 {\n    let total = a + b + ${i};\n    total * 2\n}\n`;
const java = (i) => `package stress;\n\npublic class Service${i} {\n    public int compute(int a, int b) {\n        return (a + b + ${i}) * 2;\n    }\n}\n`;
const md = (i) => `# Guide ${i}\n\nIntro paragraph ${i}.\n\n## Setup\n\nRun step ${i}.\n\n## Usage\n\n- item one\n- item two\n\n### Details\n\nMore text.\n`;

/** The project as `{ path: string | Buffer }`, in path order. */
export function stressProject() {
    const files = {};
    const add = (more) => Object.assign(files, more);
    for (let m = 0; m < 6; ++m) for (let i = 0; i < 8; ++i) add(cpp(m, m * 8 + i));
    for (let i = 0; i < 24; ++i) add({ [`web/js/mod${pad(i)}.js`]: js(i), [`tools/py/mod${pad(i)}.py`]: py(i), [`web/ts/shape${pad(i)}.ts`]: ts(i) });
    for (let i = 0; i < 12; ++i) add({ [`svc/go/compute${pad(i)}.go`]: go(i), [`svc/rs/compute${pad(i)}.rs`]: rs(i), [`svc/java/Service${i}.java`]: java(i) });
    for (let i = 0; i < 20; ++i) add({ [`docs/guide${pad(i)}.md`]: md(i) });
    add({
        'config/app.json': '{\n  "name": "stress",\n  "items": [1, 2, 3],\n  "nested": { "a": true }\n}\n',
        'config/ci.yaml': 'name: stress\njobs:\n  build:\n    steps:\n      - run: make\n',
        'config/pack.toml': '[package]\nname = "stress"\nversion = "1.0.0"\n',
        'CMakeLists.txt': 'cmake_minimum_required(VERSION 3.24)\nproject(stress)\nadd_library(core src/core/mod000/unit000.cpp)\nfunction(stress_check name)\n  message(STATUS "${name}")\nendfunction()\n',
        'web/index.html': '<!doctype html>\n<html>\n<head>\n<style>\n.a { color: red; }\n</style>\n</head>\n<body>\n<script>\nfunction boot() { return 1; }\n</script>\n</body>\n</html>\n',
        'README.md': '# Stress project\n\nDeterministic. See `tools/stress-project.mjs`.\n',
        // The awkward files.
        'data/empty.txt': '',
        'data/crlf.cpp': 'int crlf()\r\n{\r\n    return 1;\r\n}\r\n',
        'data/longline.js': 'const long = "' + 'x'.repeat(20000) + '";\nfunction after() { return long.length; }\n',
        'data/unicode/über-日本.py': 'def grüße():\n    return "こんにちは"\n',
        'data/blob.bin': Buffer.from(Array.from({ length: 4096 }, (_, i) => (i * 31) % 256)),
        // Over the 256 KiB a file is shown to the viewer: oversized, so named and never read.
        'data/huge.js': Array.from({ length: 12000 }, (_, i) => `function filler${i}() { return ${i}; }`).join('\n') + '\n',
    });
    // A wide folder of tiny files (runs) and a deep chain.
    for (let i = 0; i < 150; ++i) add({ [`wide/f${pad(i)}.txt`]: `file ${i}\n` });
    add({ [Array.from({ length: 12 }, (_, d) => `deep${d}`).join('/') + '/leaf.js']: js(999) });
    return Object.fromEntries(Object.entries(files).sort(([a], [b]) => (a < b ? -1 : a > b ? 1 : 0)));
}

/** A digest over every path and byte, to pin that two runs are identical. */
export function stressDigest(files = stressProject()) {
    const hash = createHash('sha256');
    for (const [path, body] of Object.entries(files)) hash.update(path + '\0').update(body).update('\0');
    return hash.digest('hex');
}

/** Writes the project to `directory` and commits it with a fixed identity and date, so its commit id is the same on every machine. */
export function writeStressRepository(directory) {
    for (const [path, body] of Object.entries(stressProject())) {
        const file = join(directory, path);
        mkdirSync(dirname(file), { recursive: true });
        writeFileSync(file, body);
    }
    const git = (...args) => execFileSync('git', ['-C', directory, '-c', 'core.autocrlf=false', '-c', 'commit.gpgsign=false', '-c', 'user.name=Stress', '-c', 'user.email=stress@example.invalid', ...args],
        { env: { ...process.env, GIT_AUTHOR_DATE: '2020-01-01T00:00:00Z', GIT_COMMITTER_DATE: '2020-01-01T00:00:00Z' }, stdio: 'pipe' });
    if (!existsSync(join(directory, '.git'))) git('init', '-q', '-b', 'main');
    git('add', '--', '.');
    git('commit', '-q', '-m', 'stress project');
}

if (process.argv[1] === fileURLToPath(import.meta.url)) {
    if (!process.argv[2]) { console.error('usage: node tools/stress-project.mjs DIR'); process.exit(2); }
    writeStressRepository(process.argv[2]);
    console.log(`wrote ${Object.keys(stressProject()).length} files to ${process.argv[2]} (digest ${stressDigest()})`);
}
