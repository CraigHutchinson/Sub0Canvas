const test = require('node:test');
const assert = require('node:assert/strict');
const { realpath } = require('node:fs/promises');
const { join } = require('node:path');

const { FoldToolError, foldWorkspaceFiles, resolveWorkspaceFile } = require('../tools/vscode-fold.mjs');
const workspaceRoot = join(__dirname, '..');

test('workspace file resolution rejects absolute and escaping paths', async () => {
    await assert.rejects(resolveWorkspaceFile(workspaceRoot, '../README.md'), FoldToolError);
    await assert.rejects(resolveWorkspaceFile(workspaceRoot, 'D:\\outside.html'), FoldToolError);
    await assert.rejects(resolveWorkspaceFile(workspaceRoot, ''), FoldToolError);
});

test('workspace file resolution accepts a real file under the root', async () => {
    const resolved = await resolveWorkspaceFile(workspaceRoot, 'vscode-canvas-proof.html');
    assert.equal(await realpath(join(resolved.root, resolved.file)), await realpath(join(workspaceRoot, 'vscode-canvas-proof.html')));
});

test('fold tool refuses to fold a file that does not exist yet', async () => {
    await assert.rejects(
        foldWorkspaceFiles({ workspaceRoot, files: ['sandbox/browser-os.html'] }),
        /Cannot resolve the workspace file: ENOENT/,
    );
});

test('fold tool rejects invalid levels, budgets, and source ranges', async () => {
    const fold = (fields) => foldWorkspaceFiles({ workspaceRoot, files: ['vscode-canvas-proof.html'], ...fields });
    await assert.rejects(fold({ level: 'unknown' }), FoldToolError);
    await assert.rejects(fold({ budget: -1 }), FoldToolError);
    await assert.rejects(fold({ reveal: '24-12' }), FoldToolError);
    await assert.rejects(fold({ files: ['vscode-canvas-proof.html', 'vscode-canvas-proof.html'] }), FoldToolError);
});

test('fold tool returns a revealed source range and folded JavaScript scopes', async (t) => {
    try {
        await realpath(join(workspaceRoot, 'build', 'default', process.platform === 'win32' ? 'sub0canvas.exe' : 'sub0canvas'));
    } catch {
        t.skip('build the sub0canvas_app target');
        return;
    }
    const result = await foldWorkspaceFiles({ workspaceRoot, files: ['vscode-canvas-proof.html'], reveal: '1-40' });
    assert.match(result, /River Walk Notes/);
    assert.match(result, /function (stopMinutes|totalMinutes|routeName)/);
    assert.match(result, /[0-9]+-[0-9]+\|/);
});

test('fold tool composes multiple files under one workspace budget', async (t) => {
    try {
        await realpath(join(workspaceRoot, 'build', 'default', process.platform === 'win32' ? 'sub0canvas.exe' : 'sub0canvas'));
    } catch {
        t.skip('build the sub0canvas_app target');
        return;
    }
    const result = await foldWorkspaceFiles({
        workspaceRoot,
        files: ['vscode-canvas-proof.html', 'README.md'],
        budget: 16_000,
        reveal: '15-40',
    });
    assert.match(result, /=== vscode-canvas-proof\.html ===/);
    assert.match(result, /=== README\.md ===/);
    assert.match(result, /River Walk Notes/);
});
