// The repository aliases the local tools accept, so a private location is named only outside the tree.
import './git-env.mjs';
import { execFileSync } from 'node:child_process';
import { existsSync, readFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = join(dirname(fileURLToPath(import.meta.url)), '..');

/** The alias table: this checkout as `self`, then `.git/sub0canvas/repos.json`, then SUB0CANVAS_REPOS (`name=path;...`). */
export function repositories() {
    const repos = { self: root };
    try {
        const common = resolve(root, execFileSync('git', ['-C', root, 'rev-parse', '--git-common-dir'], { encoding: 'utf8' }).trim());
        const file = join(common, 'sub0canvas', 'repos.json');
        if (existsSync(file)) Object.assign(repos, JSON.parse(readFileSync(file, 'utf8')));
    } catch { /* not a git checkout: only `self` */ }
    for (const pair of (process.env.SUB0CANVAS_REPOS ?? '').split(';').filter(Boolean)) {
        const at = pair.indexOf('=');
        if (at > 0) repos[pair.slice(0, at)] = pair.slice(at + 1);
    }
    return repos;
}
