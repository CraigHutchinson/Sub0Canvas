// `sub0canvas coverage` on a small repository: one line per gap, and the same rows as JSON (R-BLK-16).
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { execFileSync } = require('node:child_process');
const { builtTool } = require('./support.js');

const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');

test('coverage lists the files no grammar reads (R-BLK-16)', { skip: !exe && 'build the native CLI' }, (t) => {
    const root = fs.mkdtempSync(path.join(os.tmpdir(), 'sub0canvas-coverage-'));
    t.after(() => fs.rmSync(root, { recursive: true, force: true }));
    const git = (...args) => execFileSync('git', ['-C', root, '-c', 'user.name=t', '-c', 'user.email=t@t.invalid', '-c', 'commit.gpgsign=false', ...args]);
    git('init', '-q');
    const files = {
        'src/tool.py': 'def f():\n    pass\n',
        'src/Main.java': 'class Main {}\n',
        'src/Other.java': 'class Other {}\n',
        'src/build.kts': 'plugins {}\n',
        'bin/run': '#!/usr/bin/env python3\nprint()\n',
        'LICENSE': 'words\n',
    };
    for (const [name, text] of Object.entries(files)) {
        fs.mkdirSync(path.dirname(path.join(root, name)), { recursive: true });
        fs.writeFileSync(path.join(root, name), text);
    }
    git('add', '.');
    git('commit', '-q', '-m', 'files');
    const run = (...args) => execFileSync(exe, ['coverage', '--repo', root, ...args], { encoding: 'utf8' }).replaceAll('\r\n', '\n');

    assert.equal(run(), [
        'none  (no extension)  1 file',
        'none  .kts  1 file',
        'legacy  java  braces@5  2 files -- migrate',
        '4 of 6 files are read by no tree-sitter grammar',
        '',
    ].join('\n'));
    assert.deepEqual(JSON.parse(run('--json', 'src')), {
        files: 4,
        coverage: [
            { language: '', extension: '.kts', provider: '', support: 'none', files: 1 },
            { language: 'java', provider: 'braces@5', support: 'legacy', files: 2 },
        ],
    });
});
