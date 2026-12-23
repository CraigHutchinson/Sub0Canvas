// The folding integration tests, over the sandbox (tools/sandbox.mjs): a frozen project, so an answer changes only when folding does. The expected
// text is in fixtures/sandbox/expected; `npm run fixtures:sandbox` rewrites it, and the diff is reviewed with the change that caused it.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { builtTool, startCanvasServer } = require('./support.js');

const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');
const skip = !exe && 'build the native CLI';
const load = () => import('../tools/sandbox.mjs');

const temporary = (t) => {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 's0c-sandbox-'));
    t.after(() => fs.rmSync(dir, { recursive: true, force: true }));
    return dir;
};
const stored = (expected, name) => fs.readFileSync(path.join(expected, `${name}.txt`), 'utf8');

test('the command prints the expected text for every sandbox case', { skip }, async (t) => {
    const { cases, fileCases, expected, makeSandbox, printed } = await load();
    const dir = makeSandbox(temporary(t));
    const all = [...cases, ...fileCases];
    const held = fs.readdirSync(expected, { recursive: true }).map((name) => name.replaceAll('\\', '/')).filter((name) => name.endsWith('.txt'));
    assert.deepEqual(held.sort(), all.map((one) => `${one.name}.txt`).sort(), 'one answer for each case, and no other');
    for (const one of all) assert.equal(printed(exe, dir, one), stored(expected, one.name), one.name);
});

// What holds whatever the expected text says: a view accounts for every line of the file once, and a line it shows is the file's own.
test('every line of every edge file is shown as it is, or counted in a fold', { skip }, async (t) => {
    const { edgeFiles, edgeLevels, plainSandbox, printed } = await load();
    const dir = plainSandbox(temporary(t));
    const failures = [];
    for (const file of edgeFiles) {
        const text = fs.readFileSync(path.join(dir, file), 'utf8');
        const source = text === '' ? [] : text.replace(/\n$/, '').split('\n');
        for (const level of edgeLevels) {
            const seen = [];
            for (const row of printed(exe, dir, { args: ['fold', file, level, '--line-numbers', 'all'] }).split('\n')) {
                const shown = /^ *(\d+)\| (.*)$/s.exec(row);
                const folded = /^ *\.\.\. \(\d+ lines folded: (\d+)-(\d+)/.exec(row);
                if (shown) {
                    seen.push(Number(shown[1]));
                    const own = source[shown[1] - 1] ?? '';
                    if (shown[2].replace(/\r$/, '') !== own.replace(/\r$/, '').replace(/^\uFEFF/, '') && shown[2] !== own)
                        failures.push(`${file} ${level}: line ${shown[1]} is not the file's`);
                } else if (folded) for (let line = Number(folded[1]); line <= Number(folded[2]); ++line) seen.push(line);
            }
            const wanted = source.map((_, i) => i + 1);
            if (seen.join() !== wanted.join()) failures.push(`${file} ${level}: lines ${wanted.filter((n) => !seen.includes(n))} missing, `
                + `${seen.filter((n, i) => seen.indexOf(n) !== i || !wanted.includes(n))} repeated or past the end`);
        }
    }
    assert.deepEqual(failures, []);
});

test('the server answers every sandbox case with the same text', { skip }, async (t) => {
    const { cases, expected, makeSandbox } = await load();
    const dir = makeSandbox(temporary(t));
    const origin = await startCanvasServer(t, exe, [], { SUB0CANVAS_REPOS: `sandbox=${dir}` });
    const rpc = async (body) => (await fetch(origin + '/rpc', { method: 'POST', headers: { 'content-type': 'application/json', origin },
        body: JSON.stringify({ schema: 'session-1', ...body }) })).json();
    const { session } = await rpc({ op: 'open' });
    for (const one of cases.filter((each) => !each.commandOnly)) {
        const { view } = await rpc({ op: 'view.open', session, repo: 'sandbox', pin: one.rev ?? 'worktree' });
        const reply = await rpc({ op: 'fold', session, view, request: one.request });
        assert.equal(reply.result?.rendered, stored(expected, one.name), one.name);
        await rpc({ op: 'view.close', session, view });
    }
});

test('a folder git lists nothing in says why', { skip }, async (t) => {
    const { makeSandbox, printed } = await load();
    const dir = makeSandbox(temporary(t));
    assert.throws(() => printed(exe, dir, { args: ['fold', 'scratch'] }), /git lists no file there/);
});

test('a directory that is not a repository folds the frozen tree', { skip }, async (t) => {
    const { cases, plainSandbox, printed } = await load();
    const dir = plainSandbox(temporary(t));
    const text = printed(exe, dir, cases.find((one) => one.name === 'declarations'));
    assert.match(text, /=== src\/app\.js worktree ===/);
    assert.match(text, /1\| export function total/);
    assert.doesNotMatch(text, /assets|added|largest/, 'what only the repository holds');
});
