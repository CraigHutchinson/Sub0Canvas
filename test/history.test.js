// `sub0canvas history` (app/git_source.cpp, the live git DocumentSource) against the same hand-checked truth the C++ test reads from captured output
// (fixtures/scenarios/g1-tinycalc/truth.json, R-SRC-3): the repository is rebuilt from tools/git-fixture.mjs's plan into a temporary directory (local, no network), a
// shallow clone and a partial clone of it are made from it, and each scenario's events come from running git. Also what the adapter asked git (R-SCALE-9, A21) and
// what it does when objects are missing (R-SCALE-7, A20). Skipped when the executable is not built or git is not installed.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');
const { pathToFileURL } = require('node:url');
const { builtTool } = require('./support.js');

const root = path.join(__dirname, '..');
const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');
const hasGit = spawnSync('git', ['--version']).status === 0;
const skip = (!exe && 'sub0canvas is not built') || (!hasGit && 'git is not installed');
const truth = JSON.parse(fs.readFileSync(path.join(root, 'fixtures', 'scenarios', 'g1-tinycalc', 'truth.json'), 'utf8'));

const git = (repo, args) => spawnSync('git', ['-C', repo, ...args], { encoding: 'utf8' });
const idOfLabel = (repo, label) => git(repo, ['log', '--format=%H', `--grep=^${label}:`, 'main']).stdout.trim().split('\n')[0];

/** The repository once, for every test in this file. */
let repos = null;
async function repositories() {
    if (repos) return repos;
    const { buildRepository } = await import(pathToFileURL(path.join(root, 'tools', 'git-fixture.mjs')).href);
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'sub0canvas-history-'));
    const full = path.join(dir, 'tinycalc.git');
    buildRepository(full);
    git(full, ['config', 'uploadpack.allowFilter', 'true']);
    git(full, ['config', 'uploadpack.allowAnySHA1InWant', 'true']);
    const url = pathToFileURL(full).href;
    const shallow = path.join(dir, 'shallow');
    assert.equal(spawnSync('git', ['clone', '-q', '--depth', '25', '--no-local', '--branch', 'main', url, shallow]).status, 0);
    const partial = path.join(dir, 'partial');
    const clone = spawnSync('git', ['clone', '-q', '--filter=blob:none', '--no-local', '--branch', 'main', url, partial]);   // a checkout: HEAD's blobs are local, history's are not
    repos = { dir, full, shallow, partial: clone.status === 0 ? partial : null };
    return repos;
}
test.after(() => { if (repos) fs.rmSync(repos.dir, { recursive: true, force: true }); });

function run(repo, rev, scope, names, extra = []) {
    const args = ['history', '--repo', repo, '--rev', rev, ...extra, ...names.flatMap((n) => ['--name', n]), '--', ...scope];
    const r = spawnSync(exe, args, { encoding: 'utf8', maxBuffer: 1 << 28 });
    assert.equal(r.status, 0, r.stderr);
    return JSON.parse(r.stdout);
}

/** An event as the truth writes it: label, carry, path, name, detail (a merged block's survivor as "->name"). */
const line = (e) => `${e.message.split(':')[0]}|${e.carry}|${e.path}|${e.name}|${e.carry === 'merged' ? '->' + e.mergedInto : e.detail}`;
const wanted = (ev) => `${ev[0]}|${ev[1]}|${ev[2]}|${ev[3]}|${ev[5] ? '->' + ev[5] : ev[4] ?? ''}`;

for (const sc of truth.scenarios) {
    test(`git history: ${sc.name}`, { skip }, async () => {
        const r = await repositories();
        const repo = sc.source === 'shallow' ? r.shallow : r.full;
        const rev = sc.revision === 'c200' ? 'main' : idOfLabel(r.full, sc.revision);
        const out = run(repo, rev, sc.scope, sc.functions.map((f) => f.name), sc.maxRevisions ? ['--max', String(sc.maxRevisions)] : []);
        assert.equal(out.historyCut, !!sc.historyCut, 'history cut');
        for (const f of sc.functions) {
            const found = out.functions.find((x) => x.name === f.name);
            assert.equal(found.blocks.length, 1, `${f.name} is one block at ${sc.revision}`);
            assert.deepEqual(found.blocks[0].events.map(line), f.events.map(wanted), `${sc.name} / ${f.name}`);
        }
    });
}

test('the captured plumbing output is what the generator makes (byte-identical)', { skip: !hasGit && 'git is not installed' }, async () => {
    const { capture } = await import(pathToFileURL(path.join(root, 'tools', 'git-fixture.mjs')).href);
    const out = fs.mkdtempSync(path.join(os.tmpdir(), 'sub0canvas-capture-'));
    try {
        capture(out);
        const captured = path.join(root, 'fixtures', 'git', 'tinycalc');
        assert.deepEqual(fs.readdirSync(out).sort(), fs.readdirSync(captured).sort());
        for (const name of fs.readdirSync(out)) assert.ok(fs.readFileSync(path.join(out, name)).equals(fs.readFileSync(path.join(captured, name))), `${name} differs: re-capture and review`);
    } finally {
        fs.rmSync(out, { recursive: true, force: true });
    }
});

test('git history asks git for the scope, never the tree (R-SCALE-9, A21)', { skip }, async () => {
    const r = await repositories();
    const out = run(r.full, 'main', ['src/numeric.cpp'], ['clamp']);
    const log = out.commands.filter((c) => c.startsWith('log '));
    assert.equal(log.length, 2, 'the log of the path, then of the old name after the rename chase (and the one-commit probe is cached)');
    const paths = (c) => c.split(' -- ')[1]?.split(' ') ?? [];
    const allowed = new Set(['src/numeric.cpp', 'src/mathx.cpp', '.sub0canvas/config.json']);
    assert.ok(log.every((c) => paths(c).length && paths(c).every((p) => allowed.has(p))), 'every log is limited to the scope and the policy file');
    assert.ok(!out.commands.some((c) => c.startsWith('rev-list') || c.startsWith('ls-tree')), 'no whole-history or whole-tree walk');
    assert.equal(out.stats.commitsReplayed, 5, 'five of the 200 revisions touched the path or its old name');
    assert.equal(out.stats.filesRead, 5);
    assert.equal(out.commands.filter((c) => c.startsWith('cat-file')).length, 1, 'texts come in one batch');
    assert.equal(out.commands.filter((c) => c.startsWith('diff-tree')).length, out.stats.changesCalls, 'a whole diff only where a file was added');
    const dir = run(r.full, 'main', ['src/'], ['clamp'], ['--checkpoint', '50']);
    assert.equal(dir.stats.updates, 84, 'updates are exactly the changes under src/ (a rename is two)');
    assert.ok(dir.stats.commitsReplayed < 200 && dir.stats.commitsReplayed === 77);
});

test('git history of a partial clone: missing texts are unknown, the view renders (R-SCALE-7, A20)', { skip }, async () => {
    const r = await repositories();
    if (!r.partial) return;   // the local server did not offer a blob filter
    const out = run(r.partial, 'main', ['src/'], ['normalize', 'clamp'], ['--blocks']);
    assert.ok(out.unknown.length > 0, 'the historical blobs are not there, and no process fetched them');
    assert.ok(out.blocks.length > 0 && out.functions.every((f) => f.blocks.length >= 1), 'what is known is still shown');
    assert.ok(!out.commands.some((c) => c.startsWith('fetch')), 'nothing was fetched');
});

test('git history refuses what it must not pass to git, and an unscoped request', { skip }, async () => {
    const r = await repositories();
    for (const args of [['history', '--repo', r.full], ['history', '--repo', r.full, 'src\nx'], ['history', '--repo', r.full, '--rev', '--all', 'src'], ['history', '--repo', r.full, '--rev', 'HEAD&x', 'src'], ['history', '--repo', r.full, '--bogus', 'src']]) {
        const res = spawnSync(exe, args, { encoding: 'utf8' });
        assert.notEqual(res.status, 0, args.join(' '));
    }
    // A count is read whole or refused with exit 2: no abort on junk, no partial read, no negative wrap.
    for (const args of [['history', '--repo', r.full, '--max', 'abc', 'src'], ['history', '--repo', r.full, '--max', '8abc', 'src'],
        ['history', '--repo', r.full, '--max', '-1', 'src'], ['history', '--repo', r.full, '--checkpoint', '1.5', 'src']]) {
        const res = spawnSync(exe, args, { encoding: 'utf8' });
        assert.equal(res.status, 2, args.join(' '));
    }
});

function portableBlockTable(bytes) {
    assert.equal(bytes.toString('ascii', 0, 8), 'S0BLOCK1');
    let at = 8;
    const number = () => { const value = bytes.readUInt32LE(at); at += 4; return value; };
    const text = () => { const size = number(); const value = bytes.toString('utf8', at, at + size); at += size; return value; };
    const requested = text(), indexed = text(), ordinal = number(), flags = number();
    assert.ok(flags === 0 || flags === 1);
    const unknown = Array.from({ length: number() }, () => ({ revision: text(), path: text() }));
    let lastPath = '';
    const blocks = Array.from({ length: number() }, () => {
        const id = text();
        lastPath = text() || lastPath;
        return { id, path: lastPath, name: text(), signature: text(), first: number(), last: number() };
    });
    assert.equal(at, bytes.length);
    return { requested, indexed, ordinal, historyCut: flags === 1, unknown, blocks };
}

const jsonBlocks = (table) => table.blocks.map(({ id, path, name, first, last }) => ({ id, path, name, first, last }));

test('portable binary blocks agree with Git history on Sub0Canvas itself', { skip }, () => {
    const run = (format) => spawnSync(exe, ['history', '--repo', root, '--max', '10', format, '--', 'app'], { maxBuffer: 1 << 24 });
    const json = run('--blocks');
    const binary = run('--blocks-binary');
    assert.equal(json.status, 0, json.stderr.toString());
    assert.equal(binary.status, 0, binary.stderr.toString());
    const expected = JSON.parse(json.stdout);
    const table = portableBlockTable(binary.stdout);
    assert.equal(table.requested, expected.revision);
    assert.match(table.indexed, /^[a-f0-9]{40,64}$/);
    assert.ok(table.ordinal > 0 && table.ordinal <= 10);
    assert.equal(table.historyCut, expected.historyCut);
    assert.deepEqual(table.unknown, expected.unknown);
    assert.ok(table.blocks.every((block) => block.signature));
    assert.deepEqual(jsonBlocks(table), expected.blocks);
    assert.ok(table.blocks.some((row) => row.path === 'app/history.cpp' && row.name.endsWith('historyCommand')));
    assert.deepEqual(run('--blocks-binary').stdout, binary.stdout, 'same replay produces the same bytes');
});

const nativeReader = builtTool('native_block_reader', 'SUB0CANVAS_NATIVE_READER');

test('a separate C++ process reads native Git history from a pinned Sub0Canvas commit', {
    skip: skip || (!nativeReader && 'the C++ reader is not built') || (os.endianness() !== 'LE' && 'native layout requires little-endian'),
}, () => {
    const head = git(root, ['rev-parse', 'HEAD']);
    assert.equal(head.status, 0, head.stderr);
    const revision = head.stdout.trim();
    const common = ['history', '--repo', root, '--rev', revision, '--max', '10'];
    const run = (...formats) => spawnSync(exe, [...common, ...formats, '--', 'app'], { maxBuffer: 1 << 24 });
    const native = run('--blocks-native');
    const portable = run('--blocks-binary');
    const json = run('--blocks');
    for (const result of [native, portable, json]) assert.equal(result.status, 0, result.stderr.toString());
    assert.equal(native.stdout.toString('ascii', 0, 8), 'S0NATIVE');
    assert.deepEqual(run('--blocks-native').stdout, native.stdout);
    const receive = (input) => spawnSync(nativeReader, [], { input, maxBuffer: 1 << 24 });
    const received = receive(native.stdout);
    assert.equal(received.status, 0, received.stderr.toString());
    const table = JSON.parse(received.stdout);
    const expected = JSON.parse(json.stdout);
    assert.deepEqual(table, portableBlockTable(portable.stdout));
    assert.equal(table.requested, revision);
    assert.equal(table.requested, expected.revision);
    assert.equal(table.historyCut, expected.historyCut);
    assert.deepEqual(table.unknown, expected.unknown);
    assert.deepEqual(jsonBlocks(table), expected.blocks);
    assert.notEqual(receive(native.stdout.subarray(0, -1)).status, 0);
    assert.notEqual(receive(portable.stdout).status, 0);
    for (const mode of [['--blocks'], ['--blocks-binary'], ['--name', 'historyCommand']]) {
        const conflict = run('--blocks-native', ...mode);
        assert.equal(conflict.status, 2);
        assert.match(conflict.stderr.toString(), /--blocks-native cannot be combined/);
    }
});

test('review: a commit whose policy cannot be used keeps the policy before it, so an anchor names the same block (block discovery 7.2)', { skip }, () => {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'sub0canvas-review-policy-'));
    try {
        const g = (...args) => assert.equal(git(dir, ['-c', 'user.name=t', '-c', 'user.email=t@example.test', '-c', 'commit.gpgsign=false', ...args]).status, 0, args.join(' '));
        const write = (name, text) => { fs.mkdirSync(path.dirname(path.join(dir, name)), { recursive: true }); fs.writeFileSync(path.join(dir, name), text); };
        const commit = (message) => { g('add', '-A'); g('commit', '-qm', message); };
        const anchored = (config) => {
            // One repository per setting at its tip; a comment on the line inside the class, and the block the review gave it.
            write('.sub0canvas/config.json', config);
            commit('the setting');
            const run = spawnSync(exe, ['review', 'comment', '--as', 'person/t', '--repo', dir, '--local', '--body', 'x', '--anchor', 'a.py:2'], { encoding: 'utf8' });
            assert.equal(run.status, 0, run.stderr);
            const list = spawnSync(exe, ['review', 'list', '--as', 'person/t', '--repo', dir], { encoding: 'utf8' });
            return JSON.parse(list.stdout).items.at(-1).anchor.blockId;
        };
        g('init', '-q', '-b', 'main');
        write('a.py', 'class C:\n    x = 1\n    def m(self):\n        return 1\n');
        const withClasses = anchored(JSON.stringify({ identity: { python: ['class', 'function'] } }));
        assert.ok(withClasses, 'with classes in the policy the line is in a block');
        const kept = anchored('{ not json');
        assert.equal(kept, withClasses, 'the unusable setting keeps the policy before it');
        const defaults = anchored('{}');
        assert.ok(defaults !== withClasses, 'a usable setting that names no classes does change the block');
    } finally {
        fs.rmSync(dir, { recursive: true, force: true });
    }
});

test('history: a commit whose policy cannot be used keeps the policy before it, and an unusable one at the asked revision fails (block discovery 7.2)', { skip }, () => {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'sub0canvas-history-policy-'));
    try {
        const g = (...args) => assert.equal(git(dir, ['-c', 'user.name=t', '-c', 'user.email=t@example.test', '-c', 'commit.gpgsign=false', ...args]).status, 0, args.join(' '));
        const write = (name, text) => { fs.mkdirSync(path.dirname(path.join(dir, name)), { recursive: true }); fs.writeFileSync(path.join(dir, name), text); };
        const commit = (message) => { g('add', '-A'); g('commit', '-qm', message); return git(dir, ['rev-parse', 'HEAD']).stdout.trim(); };
        g('init', '-q', '-b', 'main');
        write('.sub0canvas/config.json', JSON.stringify({ identity: { python: ['class'] } }));
        write('a.py', 'class C:\n    def m(self):\n        return 1\n');
        commit('classes only');
        write('.sub0canvas/config.json', JSON.stringify({ identity: { python: ['method'] } }));   // not a kind of Python
        write('a.py', 'class C:\n    def m(self):\n        return 1\n\ndef f():\n    return 2\n');
        const unusable = commit('an unusable policy and a new function');
        write('.sub0canvas/config.json', JSON.stringify({ identity: { python: ['function'] } }));
        const tip = commit('usable again');
        const ask = (rev, ...names) => spawnSync(exe, ['history', '--repo', dir, '--rev', rev, ...names.flatMap((n) => ['--name', n]), '--', 'a.py'], { encoding: 'utf8', maxBuffer: 1 << 24 });
        const failed = ask(unusable, 'f');
        assert.equal(failed.status, 2);
        assert.match(failed.stderr, /config\.json/);
        const passed = ask(tip, 'f');
        assert.equal(passed.status, 0, passed.stderr);
        // The unusable commit kept 'classes only', so the function f is no block there: it is born at the commit that takes functions in (`usable again`), not at the unusable one.
        const f = JSON.parse(passed.stdout).functions.find((x) => x.name === 'f');
        assert.equal(f.blocks.length, 1);
        assert.match(f.blocks[0].events[0].message, /^usable again/);
    } finally {
        fs.rmSync(dir, { recursive: true, force: true });
    }
});
