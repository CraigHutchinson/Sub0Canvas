// `sub0canvas declared` and `uses` on a small repository (R-BLK-13 and 14).
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { execFileSync } = require('node:child_process');
const { builtTool } = require('./support.js');

const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');

test('declared lists a scope and uses finds a name in it (R-BLK-13, R-BLK-14)', { skip: !exe && 'build the native CLI' }, (t) => {
    const root = fs.mkdtempSync(path.join(os.tmpdir(), 'sub0canvas-names-'));
    t.after(() => fs.rmSync(root, { recursive: true, force: true }));
    const git = (...args) => execFileSync('git', ['-C', root, '-c', 'user.name=t', '-c', 'user.email=t@t.invalid', '-c', 'commit.gpgsign=false', ...args]);
    git('init', '-q');
    const files = {
        'lib.py': '# Runs it.\ndef run():\n    pass\n',
        'app.py': 'from lib import run\n\ndef main():\n    run()\n',
        'notes.zig': 'run();\n',
    };
    for (const [name, text] of Object.entries(files)) fs.writeFileSync(path.join(root, name), text);
    git('add', '.');
    git('commit', '-q', '-m', 'files');
    const run = (...args) => execFileSync(exe, [...args, '--repo', root], { encoding: 'utf8' }).replaceAll('\r\n', '\n');

    assert.equal(run('declared'), ['app.py:3  function  main  def main():', 'lib.py:2  function  run  def run():  -- Runs it.', ''].join('\n'));
    assert.equal(run('uses', 'run'), [
        'app.py:1:17  import',
        'app.py:4:5  call  in main',
        'not read reliably: notes.zig  (no grammar reads this file)',
        '2 uses in 1 of 3 files. A use made by a macro, a string, reflection or a function pointer is not seen.',
        '',
    ].join('\n'));
    assert.deepEqual(JSON.parse(run('uses', 'absent', '--json')), { name: 'absent', uses: [], files: 3, unread: [] });
});
