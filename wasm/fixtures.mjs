import { execFileSync } from 'node:child_process';
import '../tools/git-env.mjs';
import { mkdtempSync, mkdirSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';

export const root = fileURLToPath(new URL('../', import.meta.url));
const opts = { maxBuffer: 32 * 1024 * 1024 };
const git = (repo, ...args) => execFileSync('git', ['-C', repo, ...args], opts).toString().trim();

export function gitFrame(executable, repo, scope) {
    const revision = git(repo, 'rev-parse', 'HEAD');
    return execFileSync(executable, ['history', '--repo', repo, '--rev', revision, '--max', '5', '--blocks-native', '--', scope], opts);
}

export function makeFrames(executable, { includeReference = false } = {}) {
    const repo = mkdtempSync(join(tmpdir(), 'sub0canvas-wasm-'));
    try {
        git(repo, 'init', '-q');
        mkdirSync(join(repo, 'small'));
        mkdirSync(join(repo, 'large'));
        const code = (rows, from = 0) => Array.from({ length: rows }, (_, j) => 'int row' + (from + j) + '() { return ' + (from + j) + '; }\n').join('');
        writeFileSync(join(repo, 'small', 'café.cpp'), code(1));
        writeFileSync(join(repo, 'large', 'café.cpp'), code(4800));
        if (includeReference) {
            for (let file = 0; file < 160; file++) {
                const folder = join(repo, 'reference', 'module' + Math.floor(file / 10));
                mkdirSync(folder, { recursive: true });
                writeFileSync(join(folder, 'café' + file + '.cpp'), code(125, file * 125));
            }
        }
        git(repo, 'add', '.');
        const stamp = '2020-01-01T00:00:00Z';
        execFileSync('git', ['-C', repo, '-c', 'user.name=Canvas Fixture', '-c', 'user.email=fixture@example.test', '-c', 'commit.gpgsign=false',
            'commit', '-qm', 'Wasm block tables'], { ...opts, env: { ...process.env, GIT_AUTHOR_DATE: stamp, GIT_COMMITTER_DATE: stamp } });
        const frames = { one: gitFrame(executable, repo, 'small'), large: gitFrame(executable, repo, 'large') };
        if (includeReference) frames.reference = gitFrame(executable, repo, 'reference');
        return frames;
    } finally {
        rmSync(repo, { recursive: true, force: true });
    }
}
