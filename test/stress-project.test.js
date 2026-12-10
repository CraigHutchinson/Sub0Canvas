const test = require('node:test');
const assert = require('node:assert/strict');
const { execFileSync } = require('node:child_process');
const { builtTool } = require('./support.js');

const exe = builtTool('sub0canvas', 'SUB0CANVAS_EXE');

test('the stress project is the same bytes on every run, whatever the code under test does', async () => {
    const { stressProject, stressDigest } = await import('../tools/stress-project.mjs');
    const files = stressProject();
    assert.equal(Object.keys(files).length, 387);
    assert.equal(stressDigest(files), '45a3d53d3d4d79c5338cf6e8375ffca55e67543ab1e81f60f461cbcf99acce99');
    assert.equal(stressDigest(stressProject()), stressDigest(files));
    const extensions = new Set(Object.keys(files).map((path) => path.slice(path.lastIndexOf('.') + 1)));
    for (const kind of ['cpp', 'hpp', 'js', 'py', 'ts', 'go', 'rs', 'java', 'md', 'json', 'yaml', 'toml', 'txt', 'html', 'bin']) assert.ok(extensions.has(kind), kind);
    assert.ok(Buffer.byteLength(files['data/huge.js']) > 256 * 1024, 'one file is over what a view reads');
});

test('a root fold of the stress project costs a listing, then only the files it opens', { skip: !exe && 'build the native CLI' }, async () => {
    const { stressProject } = await import('../tools/stress-project.mjs');
    const documents = Object.entries(stressProject()).filter(([, body]) => typeof body === 'string' && body.length < 200 * 1024).map(([path, text]) => ({ path, text }));
    const fold = (fields) => JSON.parse(execFileSync(exe, ['fold', '--request'], { input: JSON.stringify({ root: '', documents, ...fields }), maxBuffer: 64 << 20 }));
    const overview = fold({ level: 'names' });
    assert.equal(overview.files, documents.length);
    assert.equal(overview.read, 0, 'the project at its default level reads nothing');
    assert.ok(overview.rows.some((row) => row.text === 'wide/  150 files'), 'the wide folder is one closed row');
    const opened = fold({ level: 'names', requests: [{ target: 'wide/', fold: 'names' }] });
    assert.equal(opened.rows.filter((row) => row.text.startsWith('wide/f')).length, 150, 'a folder asked for by name lists each file');
    assert.equal(opened.read, 0);
    const passed = fold({ level: 'names', requests: [{ target: 'wide/f000.txt', fold: 'line' }] });
    assert.ok(passed.rows.some((row) => row.text === '... 149 files: f001.txt .. f149.txt (wide/)'), 'a folder passed through keeps its run');
    const focused = fold({ level: 'names', requests: [{ target: 'src/core/mod001/', fold: 'declarations' }, { target: 'web/js/mod003.js', fold: 'full' }] });
    assert.equal(focused.read, 17, 'the 16 files of one module and the one named file');
    assert.ok(focused.rows.some((row) => row.kind === 'source' && row.path === 'web/js/mod003.js' && row.text.includes('function compute3')));
    assert.ok(!focused.rows.some((row) => row.kind === 'source' && row.path === 'web/js/mod004.js'));
    const deep = fold({ level: 'line', requests: [{ target: Array.from({ length: 12 }, (_, d) => `deep${d}`).join('/') + '/leaf.js', fold: 'signatures' }] });
    assert.equal(deep.rows.filter((row) => row.kind === 'tree' && row.text.endsWith('/  1 file')).length >= 12, true, 'every folder of a deep chain keeps its line');
});
