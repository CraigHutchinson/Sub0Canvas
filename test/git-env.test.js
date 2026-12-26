'use strict';

const assert = require('node:assert/strict');
const test = require('node:test');
const { execFileSync } = require('node:child_process');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const root = path.join(__dirname, '..');

test('a tool run from a git hook still reads the repository it names', () => {
    const script = "const { repositories } = await import('./tools/repos.mjs'); repositories();"
        + " process.stdout.write(String(process.env.GIT_DIR) + ' ' + String(process.env.GIT_INDEX_FILE));";
    const out = execFileSync(process.execPath, ['--input-type=module', '-e', script],
        { cwd: root, encoding: 'utf8', env: { ...process.env, GIT_DIR: '/nowhere', GIT_INDEX_FILE: '/nowhere/index' } });
    assert.equal(out, 'undefined undefined');
});

test('the stress and mirror tools write their own repository when a hook names another', (t) => {
    const base = fs.mkdtempSync(path.join(os.tmpdir(), 'sub0canvas-hook-'));
    t.after(() => fs.rmSync(base, { recursive: true, force: true }));
    const hook = path.join(base, 'hook.git');
    execFileSync('git', ['init', '-q', '--bare', hook]);
    const env = { ...process.env, GIT_DIR: hook };
    execFileSync(process.execPath, ['tools/stress-project.mjs', path.join(base, 'stress')], { cwd: root, env, stdio: 'pipe' });
    execFileSync(process.execPath, ['tools/mirror/cli.js', 'local', '--out', path.join(base, 'mirror')], { cwd: root, env, stdio: 'pipe' });
    const refs = (dir) => execFileSync('git', ['-C', dir, 'for-each-ref'], { encoding: 'utf8' });
    assert.equal(refs(hook), '');
    assert.notEqual(refs(path.join(base, 'stress')), '');
    assert.notEqual(refs(path.join(base, 'mirror', 'repo')), '');
});
