'use strict';
// A page's half of a command (src/commands.js), against a stand-in and against `serve` over HTTP.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const test = require('node:test');
const { spawnSync } = require('node:child_process');
const { builtTool, startCanvasServer } = require('./support.js');
const { perform, replaceLines, requestName } = require('../src/commands.js');
const { createBrowseProvider, createRepositoryReader } = require('../src/provider.js');

const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');

function standIn(run) {
    const calls = [];
    return { calls,
        prepare: async (command, name, request) => { calls.push(['prepare', command, name, request.path]); return { confirmation: 'c1', summary: { title: 'Sure?' } }; },
        run: async (name, confirmation) => { calls.push(['run', name, confirmation]); return run(calls); } };
}

// R-SEAM-5, R-SRC-7
test('a command is prepared, confirmed and then run under one name', async () => {
    const source = standIn(() => ({ ok: true }));
    const asked = [];
    const request = replaceLines('a.txt', 'abc', 1, 1, 'x');
    assert.deepEqual(request, { schema: 'session-1', op: 'edit', path: 'a.txt', base: { textId: 'abc' }, ops: [{ op: 'replaceLines', from: 1, to: 1, with: 'x' }] });
    assert.deepEqual(await perform(source, 'document.edit', request, async (summary) => { asked.push(summary.title); return true; }, 'n'.repeat(16)), { ok: true });
    assert.deepEqual(asked, ['Sure?']);
    assert.deepEqual(source.calls, [['prepare', 'document.edit', 'n'.repeat(16), 'a.txt'], ['run', 'n'.repeat(16), 'c1']]);
    assert.match(requestName(), /^[0-9a-f]{32}$/);
    assert.notEqual(requestName(), requestName());
});

test('a command that is not confirmed is not run', async () => {
    const source = standIn(() => assert.fail('ran'));
    assert.equal(await perform(source, 'document.edit', {}, async () => false), null);
    assert.equal(source.calls.length, 1);
});

test('a lost answer is asked again under the same name, and a refusal is not', async () => {
    const lost = standIn((calls) => { if (calls.length === 2) throw new TypeError('network'); return { replayed: true }; });
    assert.deepEqual(await perform(lost, 'document.edit', {}, async () => true, 'm'.repeat(16)), { replayed: true });
    assert.deepEqual(lost.calls.slice(1).map((call) => call[1]), ['m'.repeat(16), 'm'.repeat(16)]);
    const refused = standIn(() => { throw Object.assign(new Error('no'), { code: 'conflict' }); });
    await assert.rejects(perform(refused, 'document.edit', {}, async () => true), { code: 'conflict' });
    assert.equal(refused.calls.length, 2);
});

test('a page edits a file of a working tree through the local server', { skip: !exe && 'sub0canvas is not built' }, async (t) => {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'sub0canvas-edit-'));
    t.after(() => fs.rmSync(dir, { recursive: true, force: true }));
    const git = (...args) => {
        const result = spawnSync('git', ['-C', dir, '-c', 'user.name=t', '-c', 'user.email=t@example.test', '-c', 'commit.gpgsign=false', ...args], { encoding: 'utf8' });
        assert.equal(result.status, 0, result.stderr);
    };
    git('init', '-q', '-b', 'main');
    git('config', 'core.autocrlf', 'false');
    fs.writeFileSync(path.join(dir, 'a.txt'), 'one\ntwo\nthree\n');
    git('add', '-A');
    git('commit', '-qm', 'one');

    const read = async (origin) => {
        const source = createBrowseProvider({ repo: 'r', rev: 'worktree', fetch: (url, options) => fetch(new URL(url, origin), options) });
        t.after(() => source.close());
        await source.open();
        const reader = createRepositoryReader(source);
        const [entry] = (await reader.folder('')).filter((each) => each.name === 'a.txt');
        return { source, file: await reader.file('a.txt', entry.textId) };
    };
    const forSomeone = await startCanvasServer(t, exe, ['--as', 'person/t'], { SUB0CANVAS_REPOS: 'r=' + dir });
    const { source, file } = await read(forSomeone);
    assert.deepEqual((await source.commands()).map(({ id, class: klass, available }) => [id, klass, available]), [['document.edit', 'steer', true]]);

    let shown;
    const answer = await perform(source, 'document.edit', replaceLines('a.txt', file.textId, 2, 2, '2'), async (summary) => { shown = summary; return true; });
    assert.equal(shown.title, 'Change this file?');
    assert.equal(shown.show.path, 'a.txt');
    assert.equal(answer.path, 'a.txt');
    assert.notEqual(answer.textId, file.textId);
    assert.equal(fs.readFileSync(path.join(dir, 'a.txt'), 'utf8'), 'one\n2\nthree\n');

    const forNobody = await startCanvasServer(t, exe, [], { SUB0CANVAS_REPOS: 'r=' + dir });
    const reading = await read(forNobody);
    assert.equal((await reading.source.commands())[0].available, false);
    await assert.rejects(perform(reading.source, 'document.edit', replaceLines('a.txt', reading.file.textId, 1, 1, '1'), async () => true), { code: 'not-offered' });
    assert.equal(fs.readFileSync(path.join(dir, 'a.txt'), 'utf8'), 'one\n2\nthree\n');
});
