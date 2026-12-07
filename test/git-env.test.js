'use strict';

const assert = require('node:assert/strict');
const test = require('node:test');
const { execFileSync } = require('node:child_process');
const path = require('node:path');

const root = path.join(__dirname, '..');

test('a tool run from a git hook still reads the repository it names', () => {
    const script = "const { repositories } = await import('./tools/repos.mjs'); repositories();"
        + " process.stdout.write(String(process.env.GIT_DIR) + ' ' + String(process.env.GIT_INDEX_FILE));";
    const out = execFileSync(process.execPath, ['--input-type=module', '-e', script],
        { cwd: root, encoding: 'utf8', env: { ...process.env, GIT_DIR: '/nowhere', GIT_INDEX_FILE: '/nowhere/index' } });
    assert.equal(out, 'undefined undefined');
});
