// `sub0canvas snapshot` (app/) over the frozen sandbox's history (tools/sandbox.mjs, never this repository's own sources, which change between runs): the
// bundle loads in the viewer with no problems, block identities come from the library, and the commits layer anchors commits to the blocks they changed. Skipped when the executable is not built (ctest passes its path in
// SUB0CANVAS_EXE; locally it is looked for in build/default).
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { spawnSync } = require('node:child_process');
const M = require('../src/model.js');
const { builtTool } = require('./support.js');

const root = path.join(__dirname, '..');
const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');

/** The sandbox repository in a folder of its own, removed when the test ends. */
async function sandbox(t) {
    const { makeSandbox } = await import('../tools/sandbox.mjs');
    const dir = fs.mkdtempSync(path.join(require('node:os').tmpdir(), 's0c-snapshot-'));
    t.after(() => fs.rmSync(dir, { recursive: true, force: true }));
    return makeSandbox(dir);
}

test('a snapshot of a repository loads in the viewer', { skip: !exe && 'sub0canvas is not built' }, async (t) => {
    const r = spawnSync(exe, ['snapshot', '--repo', await sandbox(t), '--history', '4', '--', 'src'], { encoding: 'utf8', maxBuffer: 1 << 28 });
    assert.equal(r.status, 0, r.stderr);
    const entries = JSON.parse(r.stdout);
    assert.ok(entries.every(({ path }) => path === "canvas.json" || /^layers\/turn-\d+\.json$/.test(path)));
    const { docs, problems } = M.loadEntries(entries);
    assert.deepEqual(problems, []);
    const last = docs[0].turns.at(-1);
    assert.ok(Object.keys(last.files).every((p) => p.startsWith('src/')), 'only the pathspec');
    assert.ok(last.blocks.length > 3, 'the library found blocks');
    assert.equal(last.layers.commits.length, docs[0].turns.length, 'one commits item per turn');
});

test('a snapshot refuses what it must not pass to git, and an unscoped request', { skip: !exe && 'sub0canvas is not built' }, async (t) => {
    const root = await sandbox(t);
    for (const args of [['snapshot', '--repo', root, 'lib/src;calc'], ['snapshot', '--repo', root], ['snapshot', '--repo', root, '--rev', 'HEAD&x', 'lib'],
        // A count is read whole or refused with exit 2: no abort on junk, no partial read, no negative wrap.
        ['snapshot', '--repo', root, '--history', 'abc', 'lib'], ['snapshot', '--repo', root, '--history', '8abc', 'lib'],
        ['snapshot', '--repo', root, '--history', '0', 'lib'], ['snapshot', '--repo', root, '--history', '201', 'lib'],
        ['snapshot', '--repo', root, '--max-files', '-1', 'lib'], ['snapshot', '--repo', root, '--max-file-bytes', '1.5', 'lib']]) {
        const r = spawnSync(exe, args, { encoding: 'utf8' });
        assert.equal(r.status, 2, args.join(' '));
    }
});

test('a missing turn parameter opens the latest turn, not turn 0', () => {
    assert.equal(M.pickTurn([0, 1, 2, 3], null), 3);
    assert.equal(M.pickTurn([0, 1, 2, 3], ''), 3);
    assert.equal(M.pickTurn([0, 1, 2, 3], '0'), 0);
    assert.equal(M.pickTurn([0, 1, 2, 3], '9'), 3);
    assert.equal(M.pickTurn([1, 2, 3, 4], null), 4);
});

test('the scale gate rejects a bundle too small to say anything and accepts a representative one', { skip: !exe && 'sub0canvas is not built' }, async (t) => {
    const root = await sandbox(t);
    const { checkScale, MINIMUMS } = await import('../tools/scale-check.mjs');
    const snap = (history) => JSON.parse(spawnSync(exe, ['snapshot', '--repo', root, '--history', String(history), '--', '.'], { encoding: 'utf8', maxBuffer: 1 << 28 }).stdout);
    const small = checkScale(snap(3));
    assert.ok(small.some((f) => f.startsWith('turns:')), small.join('; '));
    assert.ok(small.some((f) => f.startsWith('files:')), small.join('; '));
    const own = { turns: 1, files: 5, blocks: 20 };   // the sandbox is small: only the shape of the gate is pinned here
    assert.deepEqual(checkScale(snap(12), own), []);
    assert.equal(MINIMUMS.turns, 20);
});

test('edited events carry block-relative hunk ranges and the turn reconciles with the diff', { skip: (!exe && 'sub0canvas is not built') || (spawnSync('git', ['--version']).status !== 0 && 'git is not installed') }, async () => {
    const os = require('node:os');
    const { pathToFileURL } = require('node:url');
    const { buildRepository } = await import(pathToFileURL(path.join(root, 'tools', 'git-fixture.mjs')).href);
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'sub0canvas-hunks-'));
    const repo = path.join(dir, 'tinycalc.git');
    try {
        buildRepository(repo);
        const git = (...args) => spawnSync('git', ['-C', repo, ...args], { encoding: 'utf8', maxBuffer: 1 << 28 });
        const r = spawnSync(exe, ['snapshot', '--repo', repo, '--rev', 'main', '--history', '40', '--', 'src/'], { encoding: 'utf8', maxBuffer: 1 << 28 });
        assert.equal(r.status, 0, r.stderr);
        const bundle = JSON.parse(r.stdout);
        const { docs, problems } = M.loadEntries(bundle);
        assert.deepEqual(problems, []);
        const turns = docs[0].turns;
        const shas = git('rev-list', '--first-parent', '--max-count=40', 'main', '--', 'src/').stdout.trim().split('\n').reverse();
        assert.equal(shas.length, turns.length);
        let placed = 0, partial = 0;
        for (let i = 1; i < turns.length; ++i) {
            // (c) the independent count: every `@@` of the -U0 diff of the code files the view holds.
            const diff = git('diff', '-U0', '--no-renames', shas[i - 1], shas[i], '--', 'src/').stdout;
            const hunks = diff.split('\n').filter((l) => l.startsWith('@@ ')).length;
            const t = turns[i];
            assert.equal(t.diffHunks.total, hunks, `turn ${i}`);
            assert.ok(t.diffHunks.outside <= hunks);
            const spans = t.events.flatMap((e) => e.hunks || []);
            assert.ok(spans.length >= hunks - t.diffHunks.outside - (t.diffHunks.unshown ?? 0), `turn ${i}: every placed hunk has a span`);
            if (hunks - t.diffHunks.outside > 0) ++placed;
            for (const e of t.events) for (const h of e.hunks || []) {
                const b = t.blocks.find((x) => x.id === e.id);
                assert.ok(b, 'a span names a live block');
                const len = b.last - b.first + 1;
                assert.ok(h[2] >= 0 && h[2] + h[3] - 1 <= len, `new span within the block: ${h}`);
            }
            // (a, b) through the viewer: a block edited by one small hunk is partial, and the span is short of the block.
            for (const b of t.blocks) {
                const hist = M.blockHistory(docs[0], b.id).timeline.find((x) => x.turn === t.turn);
                if (hist?.edit === 'partial') { ++partial; assert.ok(hist.hunks.every((h) => h[3] <= b.last - b.first + 1)); }
            }
        }
        assert.ok(placed > 0, 'some commit edited a block');
        assert.ok(partial > 0, 'the viewer tells a partial edit from a rewrite');
        for (const e of bundle.filter((e) => e.path.startsWith('layers/'))) assert.deepEqual(M.validateTurn(JSON.parse(e.text)), [], e.path);
    } finally {
        fs.rmSync(dir, { recursive: true, force: true });
    }
});

test('a spacing-only edit is counted as shown on no block, whatever the git settings', { skip: (!exe && 'sub0canvas is not built') || (spawnSync('git', ['--version']).status !== 0 && 'git is not installed') }, () => {
    const os = require('node:os');
    const repo = fs.mkdtempSync(path.join(os.tmpdir(), 'sub0canvas-spacing-'));
    try {
        const git = (...args) => {
            const done = spawnSync('git', ['-C', repo, '-c', 'user.name=t', '-c', 'user.email=t@t.invalid', ...args], { encoding: 'utf8' });
            assert.equal(done.status, 0, done.stderr);
        };
        const commit = (text) => {
            fs.writeFileSync(path.join(repo, 'a.cpp'), text);
            git('add', 'a.cpp');
            git('commit', '-qm', 'c');
        };
        git('init', '-q');
        commit('int one()\n{\n    return 1;\n}\n\nint two()\n{\n    return 2;\n}\n\nint three() { return 3; }\n\nint four() // a\n{\n    return 4;\n}\n');
        commit('int one()\n{\n        return 1;\n}\n\nint two()\n{\n    return 3;\n}\n\nint three() { return 4; }\n\nint four() // b\n{\n    return 4;\n}\n');
        // Settings of a user's that reshape a patch: none may cost the changed lines.
        for (const setting of [['diff.noprefix', 'true'], ['diff.interHunkContext', '20']]) git('config', ...setting);
        const r = spawnSync(exe, ['snapshot', '--repo', repo, '--history', '2', '--', 'a.cpp'], { encoding: 'utf8' });
        assert.equal(r.status, 0, r.stderr);
        const doc = M.loadEntries(JSON.parse(r.stdout)).docs[0];
        const turn = doc.turns[1];
        const spans = turn.events.flatMap((e) => e.hunks || []);
        assert.equal(spans.length, 3, 'the edits of two(), three() and four() are on their events');
        assert.deepEqual(turn.diffHunks, { total: 4, outside: 0, unshown: 1 });
        // The viewer's block history: part of a block, all of it, or not measured.
        const edits = Object.fromEntries(turn.blocks.map((b) => [b.name, M.blockHistory(doc, b.id).timeline.at(-1).edit]));
        assert.deepEqual(edits, { one: null, two: 'partial', three: 'rewrite', four: 'partial' });
    } finally {
        fs.rmSync(repo, { recursive: true, force: true });
    }
});

test('the snapshot discovers Markdown through the same registry as Git history', { skip: !exe && 'sub0canvas is not built' }, async (t) => {
    const root = await sandbox(t);
    const snapshot = spawnSync(exe, ['snapshot', '--repo', root, '--history', '1', '--', 'docs/guide.md'], { encoding: 'utf8' });
    const history = spawnSync(exe, ['history', '--repo', root, '--max', '2', '--blocks', '--', 'docs/guide.md'], { encoding: 'utf8' });
    assert.equal(snapshot.status, 0, snapshot.stderr);
    assert.equal(history.status, 0, history.stderr);
    const { docs, problems } = M.loadEntries(JSON.parse(snapshot.stdout));
    assert.deepEqual(problems, []);
    const names = docs[0].turns[0].blocks.map((block) => block.name);
    assert.ok(names.length > 2);
    assert.deepEqual(names, JSON.parse(history.stdout).blocks.map((block) => block.name));
});

test('bounded snapshots evict unavailable revisions and admit replacements', { skip: !exe && 'sub0canvas is not built' }, () => {
    const dir = fs.mkdtempSync(path.join(require('node:os').tmpdir(), 'sub0canvas-bounded-'));
    const git = (...args) => {
        const result = spawnSync('git', ['-C', dir, ...args], { encoding: 'utf8' });
        assert.equal(result.status, 0, result.stderr);
    };
    const commit = (message) => {
        git('add', '-A');
        git('-c', 'user.name=Snapshot test', '-c', 'user.email=test@example.test', '-c', 'commit.gpgsign=false', 'commit', '-qm', message);
    };
    const write = (name, text) => fs.writeFileSync(path.join(dir, name), text);
    try {
        git('init', '-q');
        write('a.cpp', 'int first() { return 1; }\n');
        commit('starts visible');
        write('a.cpp', 'int big() { return 2; }\n'.repeat(20));
        commit('oversized');
        write('a.cpp', 'int recovered() { return 3; }\n');
        commit('back in range');
        write('a.cpp', Buffer.from([0, 1, 2]));
        commit('binary');
        write('a.cpp', 'int again() { return 4; }\n');
        commit('text again');
        fs.unlinkSync(path.join(dir, 'a.cpp'));
        write('b.cpp', 'int replacement() { return 5; }\n');
        commit('replace at capacity');
        const result = spawnSync(exe, ['snapshot', '--repo', dir, '--history', '6', '--max-files', '1', '--max-file-bytes', '80', '--', '.'], { encoding: 'utf8' });
        assert.equal(result.status, 0, result.stderr);
        assert.match(result.stderr, /2 unavailable, binary or oversized/);
        const { docs, problems } = M.loadEntries(JSON.parse(result.stdout));
        assert.deepEqual(problems, []);
        const turns = docs[0].turns;
        assert.deepEqual(turns.map((turn) => Object.keys(turn.files)), [['a.cpp'], [], ['a.cpp'], [], ['a.cpp'], ['b.cpp']]);
        assert.deepEqual(turns.map((turn) => turn.blocks.map((block) => block.name)), [['first'], [], ['recovered'], [], ['again'], ['replacement']]);
    } finally {
        fs.rmSync(dir, { recursive: true, force: true });
    }
});

test('a snapshot titles a merge by the change it merges and can end with the uncommitted worktree', { skip: !exe && 'sub0canvas is not built' }, () => {
    const dir = fs.mkdtempSync(path.join(require('node:os').tmpdir(), 'sub0canvas-worktree-'));
    const git = (...args) => {
        const result = spawnSync('git', ['-C', dir, '-c', 'user.name=Snapshot test', '-c', 'user.email=test@example.test', '-c', 'commit.gpgsign=false', ...args], { encoding: 'utf8' });
        assert.equal(result.status, 0, result.stderr);
    };
    const write = (name, text) => fs.writeFileSync(path.join(dir, name), text);
    const snapshot = (...flags) => {
        const result = spawnSync(exe, ['snapshot', '--repo', dir, ...flags, '--', '.'], { encoding: 'utf8' });
        assert.equal(result.status, 0, result.stderr);
        const { docs, problems } = M.loadEntries(JSON.parse(result.stdout));
        assert.deepEqual(problems, []);
        return docs[0].turns;
    };
    const titles = (turns) => turns.at(-1).layers.commits.map((item) => item.title.replace(/^\S+ /, ''));
    try {
        git('init', '-q', '-b', 'main');
        write('a.cpp', 'int base() { return 1; }\n');
        git('add', '-A'); git('commit', '-qm', 'base');
        git('checkout', '-qb', 'topic');
        write('b.cpp', 'int topic() { return 2; }\n');
        git('add', '-A'); git('commit', '-qm', 'add the topic function');
        git('checkout', '-q', 'main');
        // --no-verify: the repository's commit-msg guard rejects the PR reference this fixture's merge title needs; the fixture is a throwaway repo.
        git('merge', '-q', '--no-verify', '--no-ff', '-m', 'Merge pull request #7 from someone/topic', '-m', 'Add the topic feature', 'topic');
        git('checkout', '-qb', 'second');
        write('c.cpp', 'int second() { return 3; }\n');
        git('add', '-A'); git('commit', '-qm', 'add the second function');
        git('checkout', '-q', 'main');
        git('merge', '-q', '--no-verify', '--no-ff', '-m', "Merge branch 'second'", 'second');
        assert.deepEqual(titles(snapshot()), ['add the second function', 'Add the topic feature', 'base']);

        assert.equal(snapshot('--worktree').length, 3, 'a clean worktree adds no turn');
        write('a.cpp', 'int base() { return 10; }\n');
        write('d.cpp', 'int untracked() { return 4; }\n');
        fs.unlinkSync(path.join(dir, 'c.cpp'));
        const turns = snapshot('--worktree');
        assert.equal(turns.length, 4);
        assert.deepEqual(Object.keys(turns.at(-1).files).sort(), ['a.cpp', 'b.cpp', 'd.cpp']);
        assert.equal(titles(turns)[0], 'Uncommitted changes');
        const changed = new Set(turns.at(-1).layers.commits[0].anchors.map((anchor) => anchor.path));
        assert.deepEqual([...changed].sort(), ['a.cpp', 'd.cpp']);
        assert.equal(turns.at(-2).files['a.cpp'].text, 'int base() { return 1; }\n');
        assert.equal(turns.at(-1).files['a.cpp'].text, 'int base() { return 10; }\n');
        assert.equal(spawnSync(exe, ['snapshot', '--repo', dir, '--worktree', '--rev', 'topic', '--', '.']).status, 2);
    } finally {
        fs.rmSync(dir, { recursive: true, force: true });
    }
});

test('a snapshot follows the identity policy each commit holds', { skip: !exe && 'sub0canvas is not built' }, () => {
    const dir = fs.mkdtempSync(path.join(require('node:os').tmpdir(), 'sub0canvas-identity-'));
    const git = (...args) => {
        const result = spawnSync('git', ['-C', dir, '-c', 'user.name=Snapshot test', '-c', 'user.email=test@example.test', '-c', 'commit.gpgsign=false', ...args], { encoding: 'utf8' });
        assert.equal(result.status, 0, result.stderr);
    };
    const write = (name, text) => {
        fs.mkdirSync(path.dirname(path.join(dir, name)), { recursive: true });
        fs.writeFileSync(path.join(dir, name), text);
    };
    const config = (identity) => write('.sub0canvas/config.json', JSON.stringify({ identity }));
    const commit = (message) => { git('add', '-A'); git('commit', '-qm', message); };
    const run = (...flags) => spawnSync(exe, ['snapshot', '--repo', dir, ...flags, '--', '.'], { encoding: 'utf8' });
    const snapshot = (...flags) => {
        const result = run(...flags);
        assert.equal(result.status, 0, result.stderr);
        const { docs, problems } = M.loadEntries(JSON.parse(result.stdout));
        assert.deepEqual(problems, []);
        return { doc: docs[0], stderr: result.stderr };
    };
    const names = (turn, file) => turn.blocks.filter((b) => b.path === file).map((b) => b.name).sort();
    try {
        git('init', '-q', '-b', 'main');
        write('a.py', 'class C:\n    def m(self):\n        return 1\n\ndef f():\n    return 2\n');
        write('w.yaml', 'jobs:\n  build:\n    runs-on: linux\n');
        commit('base');
        config({ python: ['class'], yaml: ['property'] });
        commit('classes and yaml properties');

        const { doc } = snapshot();
        const [before, after] = doc.turns;
        assert.deepEqual(names(before, 'a.py'), ['C.m', 'f']);
        assert.equal(before.files['w.yaml'], undefined, 'data is no candidate without a policy');
        assert.deepEqual(names(after, 'a.py'), ['C']);
        assert.ok(names(after, 'w.yaml').length > 0, 'the policy takes the yaml in');
        const f = before.blocks.find((b) => b.name === 'f');
        assert.ok(!after.retired.some((r) => r.id === f.id), 'a dropped kind is held, not retired');
        const migration = after.index.reconciliations.find((m) => m.path === 'a.py');
        assert.ok(migration.unplaced.includes(f.id));
        assert.ok(migration.added.includes(after.blocks.find((b) => b.name === 'C').id));
        assert.deepEqual(migration.identityTo.python, ['class']);

        // A viewer shows an anchor on a held block as its line.
        const held = M.fanOut(doc, after.turn, { anchors: [{ blockId: f.id, path: 'a.py', line: f.first }] }).anchors[0].resolved;
        assert.equal(held.status, 'line');
        assert.equal(held.held, true);

        // An uncommitted change of the policy alone is a turn of its own, and the ids come back.
        config({ yaml: ['property'] });
        const worktree = snapshot('--worktree').doc.turns;
        assert.equal(worktree.length, 3);
        assert.equal(worktree.at(-1).blocks.find((b) => b.name === 'f').id, f.id);

        // A policy that cannot be used fails at the tip and is passed over further back.
        config({ python: ['method'] });
        const broken = run('--worktree');
        assert.equal(broken.status, 2);
        assert.match(broken.stderr, /config\.json/);
        commit('an unusable policy');
        assert.equal(run().status, 2);
        config({ python: ['class'] });
        commit('usable again');
        const passed = snapshot();
        assert.match(passed.stderr, /the policy before it stays/);
        assert.deepEqual(names(passed.doc.turns.at(-2), 'a.py'), ['C']);

        // A file that is not a JSON object is unusable too, never taken as no policy.
        write('.sub0canvas/config.json', '{"identity":{"python":["class"]},}');
        const garbled = run('--worktree');
        assert.equal(garbled.status, 2);
        assert.match(garbled.stderr, /not a JSON object/);
    } finally {
        fs.rmSync(dir, { recursive: true, force: true });
    }
});

test('a function moved to a file read first keeps its id', { skip: !exe && 'sub0canvas is not built' }, () => {
    const dir = fs.mkdtempSync(path.join(require('node:os').tmpdir(), 'sub0canvas-moved-'));
    try {
        const git = (...args) => assert.equal(spawnSync('git', ['-C', dir, '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', ...args]).status, 0, args.join(' '));
        const commit = (files, subject) => {
            for (const [name, text] of Object.entries(files)) fs.writeFileSync(path.join(dir, name), text);
            git('add', '-A');
            git('commit', '-qm', subject);
        };
        const one = 'int one(int a)\n{\n    return a;\n}\n';
        const keep = 'int keep(int a)\n{\n    return a + 1;\n}\n';
        const moved = 'int moved(int q)\n{\n    int total = q * 7;\n    return total - q;\n}\n';
        git('init', '-q');
        commit({ 'a.cpp': one, 'b.cpp': keep + moved }, 'base');
        commit({ 'a.cpp': one + moved, 'b.cpp': keep }, 'move');
        const run = spawnSync(exe, ['snapshot', '--repo', dir, '--history', '2', '--', '.'], { encoding: 'utf8' });
        assert.equal(run.status, 0, run.stderr);
        const turns = JSON.parse(run.stdout).filter((e) => e.path.startsWith('layers/turn-')).map((e) => JSON.parse(e.text));
        const id = (turn, file) => turn.blocks.find((b) => b.path === file && b.name === 'moved').id;
        assert.equal(id(turns[1], 'a.cpp'), id(turns[0], 'b.cpp'));
        assert.deepEqual(turns[1].events.map((e) => e.carry), ['retired', 'revived']);
    } finally {
        fs.rmSync(dir, { recursive: true, force: true });
    }
});

// R-ID-12.
test('a commit gives the same block ids however the replay reaches it', { skip: !exe && 'sub0canvas is not built' }, () => {
    const dir = fs.mkdtempSync(path.join(require('node:os').tmpdir(), 'sub0canvas-ids-'));
    try {
        const git = (...args) => assert.equal(spawnSync('git', ['-C', dir, '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', ...args]).status, 0, args.join(' '));
        const fn = (name) => 'int ' + name + '(int a)\n{\n    return a + 1;\n}\n';
        const commit = (text, subject) => { fs.writeFileSync(path.join(dir, 'a.cpp'), text); git('add', '-A'); git('commit', '-qm', subject); };
        git('init', '-q');
        commit(fn('one'), 'root');
        commit(fn('one') + fn('two'), 'second');
        commit(fn('one') + fn('two') + fn('three'), 'third');
        const run = (...args) => {
            const r = spawnSync(exe, [...args, '--', '.'], { encoding: 'utf8' });
            assert.equal(r.status, 0, r.stderr);
            return JSON.parse(r.stdout);
        };
        const ids = (blocks) => Object.fromEntries(blocks.map((b) => [b.name, b.id]));
        const tip = (bundle) => ids(JSON.parse(bundle.filter((e) => e.path.startsWith('layers/turn-')).at(-1).text).blocks);
        const whole = tip(run('snapshot', '--repo', dir, '--history', '3'));
        const part = tip(run('snapshot', '--repo', dir, '--history', '2'));
        const replay = ids(run('history', '--repo', dir, '--blocks-json').blocks);
        assert.deepEqual(whole, replay);
        // Present at both starts or born after both: the same. `two` is born before the shorter window starts, so there it is a starting block.
        assert.equal(part.one, replay.one);
        assert.equal(part.three, replay.three);
        // A path that first appears after the root: its first commit is not a window's start, in either command.
        fs.mkdirSync(path.join(dir, 'src'));
        fs.writeFileSync(path.join(dir, 'src', 'b.cpp'), fn('late'));
        git('add', '-A');
        git('commit', '-qm', 'late');
        const scoped = (...args) => {
            const r = spawnSync(exe, [...args, '--', 'src'], { encoding: 'utf8' });
            assert.equal(r.status, 0, r.stderr);
            return JSON.parse(r.stdout);
        };
        assert.deepEqual(tip(scoped('snapshot', '--repo', dir, '--history', '8')), ids(scoped('history', '--repo', dir, '--blocks-json').blocks));
        // S50: a block not yet committed has another id once it is committed.
        fs.appendFileSync(path.join(dir, 'a.cpp'), fn('fresh'));
        const uncommitted = tip(run('snapshot', '--repo', dir, '--history', '2', '--worktree'));
        git('add', '-A');
        git('commit', '-qm', 'fresh');
        const committed = tip(run('snapshot', '--repo', dir, '--history', '2'));
        assert.ok(uncommitted.fresh && committed.fresh);
        assert.notEqual(uncommitted.fresh, committed.fresh);
        assert.equal(uncommitted.one, committed.one, 'a block that was committed keeps its id');
    } finally {
        fs.rmSync(dir, { recursive: true, force: true });
    }
});

test('a setting puts the comments above a declaration outside its block, and a snapshot then holds the spans without them (block discovery S73)', { skip: !exe && 'sub0canvas is not built' }, () => {
    const dir = fs.mkdtempSync(path.join(require('node:os').tmpdir(), 'sub0canvas-s73-'));
    try {
        const g = (...args) => assert.equal(spawnSync('git', ['-C', dir, '-c', 'user.name=t', '-c', 'user.email=t@example.test', '-c', 'commit.gpgsign=false', ...args]).status, 0, args.join(' '));
        const setting = (value) => fs.writeFileSync(path.join(dir, '.sub0canvas', 'config.json'), JSON.stringify({ identity: { python: { docComments: value } } }));
        g('init', '-q', '-b', 'main');
        fs.mkdirSync(path.join(dir, '.sub0canvas'));
        fs.writeFileSync(path.join(dir, 'a.py'), '# note\ndef f():\n    return 1\n');
        const first = () => {
            const run = spawnSync(exe, ['snapshot', '--repo', dir, '--', '.'], { encoding: 'utf8' });
            assert.equal(run.status, 0, run.stderr);
            return M.loadEntries(JSON.parse(run.stdout)).docs[0].turns.at(-1).blocks.find((b) => b.name === 'f');
        };
        setting('inside');
        g('add', '-A');
        g('commit', '-qm', 'inside');
        const inside = first();
        assert.equal(inside.first, 1, 'inside is the default: the comment is part of the block');
        setting('outside');
        g('add', '-A');
        g('commit', '-qm', 'outside');
        const outside = first();
        assert.equal(outside.first, 2, 'outside: the block starts at its signature');
        assert.equal(outside.id, inside.id, 'the setting moves a span, never an id');
        setting('sideways');
        const bad = spawnSync(exe, ['snapshot', '--repo', dir, '--worktree', '--', '.'], { encoding: 'utf8' });
        assert.equal(bad.status, 2);
        assert.match(bad.stderr, /docComments/);
    } finally {
        fs.rmSync(dir, { recursive: true, force: true });
    }
});

test('a snapshot chooses its files by path; a scoped history read also recognises a language from the text (block discovery S54)', { skip: !exe && 'sub0canvas is not built' }, () => {
    const dir = fs.mkdtempSync(path.join(require('node:os').tmpdir(), 'sub0canvas-s54-'));
    try {
        const g = (...args) => assert.equal(spawnSync('git', ['-C', dir, '-c', 'user.name=t', '-c', 'user.email=t@example.test', '-c', 'commit.gpgsign=false', ...args]).status, 0, args.join(' '));
        g('init', '-q', '-b', 'main');
        fs.writeFileSync(path.join(dir, 'tool'), '#!/usr/bin/env python3\nclass Tool:\n    def run(self):\n        return 1\n');
        fs.mkdirSync(path.join(dir, '.sub0canvas'));
        fs.writeFileSync(path.join(dir, '.sub0canvas', 'config.json'), JSON.stringify({ identity: { python: ['class'] } }));
        g('add', '-A');
        g('commit', '-qm', 'a script with no extension, and a policy that takes Python classes in');
        const snap = spawnSync(exe, ['snapshot', '--repo', dir, '--', '.'], { encoding: 'utf8' });
        const hist = spawnSync(exe, ['history', '--repo', dir, '--rev', 'HEAD', '--name', 'Tool', '--', 'tool'], { encoding: 'utf8' });
        assert.equal(snap.status, 0, snap.stderr);
        const { docs } = M.loadEntries(JSON.parse(snap.stdout));
        assert.deepEqual(Object.keys(docs[0].turns.at(-1).files), [], 'a snapshot picks its files by path, and `tool` has no language there');
        assert.equal(hist.status, 0, hist.stderr);
        assert.equal(JSON.parse(hist.stdout).functions.find((x) => x.name === 'Tool').blocks.length, 1, 'a scoped history read recognises the script from its text');

        // The setting `snapshot.contentLanguages: extensionless` (off by default) takes such files in; the turn that sets it is where they appear.
        const setting = (value) => fs.writeFileSync(path.join(dir, '.sub0canvas', 'config.json'), JSON.stringify({ identity: { python: ['class'] }, snapshot: { contentLanguages: value } }));
        setting('extensionless');
        g('add', '-A');
        g('commit', '-qm', 'read extensionless files by their content');
        const on = spawnSync(exe, ['snapshot', '--repo', dir, '--', '.'], { encoding: 'utf8' });
        assert.equal(on.status, 0, on.stderr);
        const turns = M.loadEntries(JSON.parse(on.stdout)).docs[0].turns;
        assert.deepEqual(Object.keys(turns.at(-2).files), [], 'before the setting, the script is no candidate');
        assert.deepEqual(Object.keys(turns.at(-1).files), ['tool'], 'with the setting, it is read, and its text shows what it is');
        assert.ok(turns.at(-1).blocks.some((b) => b.path === 'tool' && b.name === 'Tool'));
        setting('everything');
        const bad = spawnSync(exe, ['snapshot', '--repo', dir, '--worktree', '--', '.'], { encoding: 'utf8' });
        assert.equal(bad.status, 2);
        assert.match(bad.stderr, /contentLanguages/);
    } finally {
        fs.rmSync(dir, { recursive: true, force: true });
    }
});

test('the worktree snapshot reads no setting through a linked folder', { skip: (!exe && 'sub0canvas is not built') || (process.platform === 'win32' && 'needs links') }, (t) => {
    const base = fs.mkdtempSync(path.join(require('node:os').tmpdir(), 'sub0canvas-linked-'));
    t.after(() => fs.rmSync(base, { recursive: true, force: true }));
    const dir = path.join(base, 'repo');
    fs.mkdirSync(path.join(base, 'outside'));
    fs.writeFileSync(path.join(base, 'outside', 'config.json'), 'not the repository\'s');
    fs.mkdirSync(dir);
    const git = (...args) => assert.equal(spawnSync('git', ['-C', dir, '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', ...args]).status, 0, args.join(' '));
    git('init', '-q');
    fs.writeFileSync(path.join(dir, 'a.cpp'), 'int a() { return 1; }\n');
    fs.symlinkSync(path.join(base, 'outside'), path.join(dir, '.sub0canvas'));
    git('add', '-A');
    git('commit', '-qm', 'one');
    const run = spawnSync(exe, ['snapshot', '--repo', dir, '--worktree', '--', '.'], { encoding: 'utf8' });
    assert.equal(run.status, 0, run.stderr);
});

test('a snapshot scope names paths and never patterns, uncommitted files included', { skip: !exe && 'sub0canvas is not built' }, (t) => {
    const dir = fs.mkdtempSync(path.join(require('node:os').tmpdir(), 'sub0canvas-literal-'));
    t.after(() => fs.rmSync(dir, { recursive: true, force: true }));
    const git = (...args) => assert.equal(spawnSync('git', ['-C', dir, '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', ...args]).status, 0, args.join(' '));
    const write = (name, value) => fs.writeFileSync(path.join(dir, name), `int f() { return ${value}; }\n`);
    git('init', '-q');
    write('a[1].cpp', 1);
    write('a1.cpp', 1);
    git('add', '-A');
    git('commit', '-qm', 'one');
    write('a[1].cpp', 20);
    git('commit', '-qam', 'two');
    write('a[1].cpp', 300);
    write('a1.cpp', 300);
    const run = spawnSync(exe, ['snapshot', '--repo', dir, '--history', '3', '--worktree', '--', 'a[1].cpp'], { encoding: 'utf8' });
    assert.equal(run.status, 0, run.stderr);
    const { docs, problems } = M.loadEntries(JSON.parse(run.stdout));
    assert.deepEqual(problems, []);
    assert.equal(docs[0].turns.length, 3, 'both commits and the uncommitted change');
    for (const turn of docs[0].turns) assert.deepEqual(Object.keys(turn.files), ['a[1].cpp']);
});

test('a claim\'s time to live that no clock can hold is refused', { skip: !exe && 'sub0canvas is not built' }, (t) => {
    const dir = fs.mkdtempSync(path.join(require('node:os').tmpdir(), 'sub0canvas-ttl-'));
    t.after(() => fs.rmSync(dir, { recursive: true, force: true }));
    const run = spawnSync(exe, ['claim', 'take', '--root', dir, '--ttl', '9223372036854775808', 'a.cpp#f'], { encoding: 'utf8' });
    assert.equal(run.status, 2);
    assert.match(run.stderr, /--ttl is out of range/);
});
