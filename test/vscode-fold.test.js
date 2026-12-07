const test = require('node:test');
const assert = require('node:assert/strict');
const { mkdir, mkdtemp, open, realpath, rm, symlink, writeFile } = require('node:fs/promises');
const { tmpdir } = require('node:os');
const { builtTool } = require('./support');
const { join } = require('node:path');

let FoldToolError, foldWorkspaceFiles, resolveWorkspaceFile;
test.before(async () => {
    ({ FoldToolError, foldWorkspaceFiles, resolveWorkspaceFile } = await import('../tools/vscode-fold.mjs'));
});
const workspaceRoot = join(__dirname, '..');
const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');

test('workspace file resolution rejects absolute and escaping paths', async () => {
    await assert.rejects(resolveWorkspaceFile(workspaceRoot, '../README.md'), FoldToolError);
    await assert.rejects(resolveWorkspaceFile(workspaceRoot, 'D:\\outside.html'), FoldToolError);
    await assert.rejects(resolveWorkspaceFile(workspaceRoot, ''), FoldToolError);
    await assert.rejects(resolveWorkspaceFile(workspaceRoot, 'C:relative.txt'), /workspace-relative/);
    await assert.rejects(resolveWorkspaceFile(workspaceRoot, 'docs'), /regular file/);
});

test('workspace file resolution accepts a real file under the root', async () => {
    const resolved = await resolveWorkspaceFile(workspaceRoot, 'fixtures/samples/vscode-canvas-proof.html');
    assert.equal(await realpath(join(resolved.root, resolved.file)), await realpath(join(workspaceRoot, 'fixtures/samples/vscode-canvas-proof.html')));
});

test('fold tool refuses to fold a file that does not exist yet', async () => {
    await assert.rejects(
        foldWorkspaceFiles({ workspaceRoot, files: ['sandbox/browser-os.html'] }),
        /Cannot resolve the workspace file.*ENOENT/,
    );
});

test('fold tool rejects invalid levels, budgets, and source ranges', async () => {
    const fold = (fields) => foldWorkspaceFiles({ workspaceRoot, files: ['fixtures/samples/vscode-canvas-proof.html'], ...fields });
    await assert.rejects(fold({ level: 'unknown' }), FoldToolError);
    await assert.rejects(fold({ budget: -1 }), FoldToolError);
    await assert.rejects(fold({ reveal: '24-12' }), FoldToolError);
    await assert.rejects(fold({ reveal: '0-12' }), /positive/);
    await assert.rejects(fold({ files: ['fixtures/samples/vscode-canvas-proof.html', 'fixtures/samples/vscode-canvas-proof.html'] }), FoldToolError);
});

test('fold tool returns a revealed source range and folded JavaScript scopes', async (t) => {
    if (!exe) return t.skip('build the sub0canvas_app target');
    const result = await foldWorkspaceFiles({ workspaceRoot, files: ['fixtures/samples/vscode-canvas-proof.html'], reveal: '15-55' });
    assert.match(result, /River Walk Notes/);
    assert.match(result, /function (stopMinutes|totalMinutes|routeName)/);
    assert.match(result, /[0-9]+-[0-9]+\|/);
});

test('fold tool composes multiple files under one workspace budget', async (t) => {
    if (!exe) return t.skip('build the sub0canvas_app target');
    const result = await foldWorkspaceFiles({
        workspaceRoot,
        files: ['fixtures/samples/vscode-canvas-proof.html', 'README.md'],
        budget: 16_000,
        reveal: '15-40',
    });
    assert.match(result, /=== fixtures\/samples\/vscode-canvas-proof\.html ===/);
    assert.match(result, /=== README\.md ===/);
    assert.match(result, /River Walk Notes/);
});


test('fold tool bounds total source bytes before starting Canvas', async (t) => {
    const root = await mkdtemp(join(tmpdir(), 'sub0canvas-editor-'));
    t.after(() => rm(root, { recursive: true, force: true }));
    for (const name of ['one.txt', 'two.txt']) {
        const file = await open(join(root, name), 'w');
        try { await file.truncate(5 * 1024 * 1024); } finally { await file.close(); }
    }
    await assert.rejects(foldWorkspaceFiles({ workspaceRoot: root, files: ['one.txt', 'two.txt'] }), /8 MiB/);
});

test('workspace resolution rejects a symlink outside the root', async (t) => {
    const fixture = await mkdtemp(join(tmpdir(), 'sub0canvas-editor-'));
    t.after(() => rm(fixture, { recursive: true, force: true }));
    const root = join(fixture, 'workspace');
    await mkdir(root);
    const outside = join(fixture, 'outside.txt');
    await writeFile(outside, 'outside');
    try { await symlink(outside, join(root, 'alias.txt'), 'file'); }
    catch (error) { if (error.code === 'EPERM') return t.skip('platform denies symlink creation'); throw error; }
    await assert.rejects(resolveWorkspaceFile(root, 'alias.txt'), /inside the workspace/);
});

test('fold tool accepts an option-like filename without treating it as an option', async (t) => {
    if (!exe) return t.skip('build the sub0canvas_app target');
    const root = await mkdtemp(join(tmpdir(), 'sub0canvas-editor-'));
    t.after(() => rm(root, { recursive: true, force: true }));
    await writeFile(join(root, '--notes.txt'), 'read this line  \n');
    const result = await foldWorkspaceFiles({ workspaceRoot: root, files: ['--notes.txt'], level: 'full' });
    assert.match(result, /read this line  \n$/);
});


test('a zero budget returns the minimal fold instead of the full source', async (t) => {
    if (!exe) return t.skip('build the sub0canvas_app target');
    const result = await foldWorkspaceFiles({ workspaceRoot, files: ['fixtures/samples/vscode-canvas-proof.html'], level: 'full', budget: 0 });
    assert.match(result, /1-63\| budget/);
    assert.match(result, /workspace view budget 0 bytes/);
    assert.doesNotMatch(result, /<!doctype html>/);
});
