// Exhaustive local Git viewer walk. All inputs go through the same DOM controls as the reader.
import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdirSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { repositories } from '../repos.mjs';
import { median, percentile } from './judge.mjs';

const walkPage = String.raw`
    const done = arguments[arguments.length - 1];
    (async () => {
        const app = window.S0GitBrowser;
        const control = arguments[0];
        if (control.replay) await app.replay();
        const firstRequest = app.metrics.length;
        const frame = () => new Promise(resolve => requestAnimationFrame(() => setTimeout(resolve, 0)));
        const folderPaint = [], filePaint = [], blockLayout = [], blockPaint = [];
        const files = [], folders = [];
        const started = performance.now();
        async function visit(list) {
            for (const row of list.children) {
                const button = row.firstElementChild;
                const t = performance.now();
                button.click();
                await app.pending();
                await frame();
                const elapsed = performance.now() - t;
                if (button.dataset.kind === 'folder') {
                    if (button.getAttribute('aria-expanded') !== 'true') throw new Error('folder did not expand');
                    folderPaint.push(elapsed);
                    folders.push(button.dataset.path);
                    await visit(row.lastElementChild);
                } else {
                    if (app.file() !== button.dataset.path) throw new Error('wrong file opened');
                    filePaint.push(elapsed);
                    files.push(button.dataset.path);
                    for (const block of document.querySelectorAll('#browse-file [data-block]')) {
                        const blockAt = performance.now();
                        block.click();
                        const preview = block.parentElement.querySelector('pre');
                        if (block.getAttribute('aria-expanded') !== 'true' || !preview) throw new Error('block did not expand');
                        preview.getBoundingClientRect();
                        blockLayout.push(performance.now() - blockAt);
                        if (blockLayout.length % control.paintEvery === 0) {
                            await frame();
                            blockPaint.push(performance.now() - blockAt);
                        }
                        block.click();
                        if (block.getAttribute('aria-expanded') !== 'false') throw new Error('block did not fold');
                    }
                }
            }
        }
        await visit(document.getElementById('browse-tree'));
        const elapsedMs = performance.now() - started;
        const backend = control.replay ? { gitCommands: 0, oidReads: 0, pathReads: 0, entriesListed: 0 } : await app.stats();
        if (!control.keep) await app.close();
        return { elapsedMs, files, folders, folderPaint, filePaint, blockLayout, blockPaint, backend, requests: control.replay ? app.metrics.slice(firstRequest) : app.metrics };
    })().then(done, error => done({ error: error.message }));
`;

export async function measureWalk({ go, waitFor, asyncScript, browser, root }) {
    const repository = process.env.SUB0CANVAS_WALK_REPO ?? 'self';
    const aliases = repositories();
    if (!Object.hasOwn(aliases, repository) || typeof aliases[repository] !== 'string') {
        throw new Error('unknown walk repository: ' + repository);
    }
    const repo = resolve(root, aliases[repository]);
    const revision = execFileSync('git', ['-C', repo, 'rev-parse', '--verify', '--end-of-options', (process.env.SUB0CANVAS_WALK_REV ?? 'HEAD') + '^{commit}'], { encoding: 'utf8' }).trim();
    const expected = execFileSync('git', ['-C', repo, 'ls-tree', '-rz', revision], { encoding: 'utf8', maxBuffer: 64 * 1024 * 1024 })
        .split('\0').filter((line) => /^100(644|755) blob /.test(line)).map((line) => line.slice(line.indexOf('\t') + 1)).sort();
    const folderTruth = [...new Set(expected.flatMap((path) => {
        const parts = path.split('/');
        return parts.slice(0, -1).map((_, i) => parts.slice(0, i + 1).join('/'));
    }))].sort();
    const modes = (process.env.SUB0CANVAS_WALK_MODES || 'cli,libgit2,prefetch,control').split(',');
    const paintEvery = Number(process.env.SUB0CANVAS_WALK_BLOCK_PAINT ?? 64);
    if (!Number.isInteger(paintEvery) || paintEvery < 1 || paintEvery > 1024) throw new Error('block paint interval must be 1 to 1024');
    const results = [];
    let blocks;
    let canReplay = false;
    for (const [index, mode] of modes.entries()) {
        const control = mode === 'control';
        if (!['cli', 'libgit2', 'prefetch', 'control'].includes(mode)) throw new Error('unknown walk mode: ' + mode);
        const keep = modes[index + 1] === 'control' && !control;
        if (!control) {
            const params = new URLSearchParams({ repo: repository, rev: revision, backend: mode === 'cli' ? 'cli' : 'libgit2',
                prefetch: mode === 'prefetch' ? '1' : '0', trace: '1', replay: keep ? '1' : '0' });
            await go('/git-browser.html?' + params);
            await waitFor("return !!document.querySelector('#browse-tree[data-loaded]')");
            canReplay = keep;
        } else if (!canReplay) throw new Error('the replay control requires a preceding live walk');
        const measured = await asyncScript(walkPage, [{ replay: control, keep, paintEvery }]);
        assert.ok(measured.files, measured.error);
        assert.deepEqual([...measured.files].sort(), expected, 'all versioned documents walked exactly once');
        assert.deepEqual([...measured.folders].sort(), folderTruth, 'all document folders expanded exactly once');
        blocks ??= measured.blockLayout.length;
        assert.equal(measured.blockLayout.length, blocks, 'all backends expose identical block counts');
        const stats = (items) => items.length ? { p50: median(items), p95: percentile(items, 95) } : null;
        const stage = (kind, property) => stats(measured.requests.filter((entry) => entry.kind === kind).map((entry) => entry[property]));
        measured.summary = { mode, files: expected.length, folders: folderTruth.length, blocks,
            elapsedMs: measured.elapsedMs, paintedBlocks: measured.blockPaint.length, requests: measured.requests.filter((item) => item.kind !== 'rootPaint').length,
            bytes: measured.requests.reduce((sum, item) => sum + item.bytes, 0),
            initialSession: stage('session', 'elapsedMs'), rootPaint: stage('rootPaint', 'elapsedMs'), backendFile: stage('file', 'serverMs'), fetchFile: stage('file', 'elapsedMs'),
            fileJson: stage('file', 'parseMs'), folderPaint: stats(measured.folderPaint), filePaint: stats(measured.filePaint),
            blockLayout: stats(measured.blockLayout), blockPaint: stats(measured.blockPaint), gitCommands: measured.backend.gitCommands,
            oidReads: measured.backend.oidReads, pathReads: measured.backend.pathReads, entriesListed: measured.backend.entriesListed };
        console.log(JSON.stringify(measured.summary));
        results.push(measured);
    }
    const report = resolve(root, process.env.SUB0CANVAS_WALK_REPORT ?? join('out', 'wasm', 'git-walk.json'));
    mkdirSync(dirname(report), { recursive: true });
    writeFileSync(report, JSON.stringify({ browser, repository, revision, blockPaintInterval: paintEvery, unit: 'ms', results }, null, 2) + '\n');
}
