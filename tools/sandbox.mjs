// The folding sandbox: a frozen project (fixtures/sandbox/tree) laid out as a git repository whose commits, working changes and answers are the same in
// every run, so a folding test never reads this repository's own sources. `node tools/sandbox.mjs [DIR]` builds one to try by hand (default
// out/sandbox); `--update` rewrites fixtures/sandbox/expected from the built tool.
import './git-env.mjs';
import { execFileSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { builtExecutable } from './launch.mjs';

const root = path.join(path.dirname(fileURLToPath(import.meta.url)), '..');
const tree = path.join(root, 'fixtures', 'sandbox', 'tree');
export const expected = path.join(root, 'fixtures', 'sandbox', 'expected');

// An empty file, not os.devNull: git on Windows cannot open `\\\\.\\nul` as a configuration file.
function emptyConfig() {
    const file = path.join(os.tmpdir(), 's0c-empty-gitconfig');
    fs.writeFileSync(file, '');
    return file;
}

/** What git is run with in a sandbox: no configuration of the machine's, and a fixed author and date, so commit ids repeat. */
export const gitEnv = {
    ...process.env,
    GIT_CONFIG_NOSYSTEM: '1', GIT_CONFIG_GLOBAL: emptyConfig(),
    GIT_AUTHOR_NAME: 'sandbox', GIT_AUTHOR_EMAIL: 'sandbox@example.invalid', GIT_AUTHOR_DATE: '2001-02-03T04:05:06Z',
    GIT_COMMITTER_NAME: 'sandbox', GIT_COMMITTER_EMAIL: 'sandbox@example.invalid', GIT_COMMITTER_DATE: '2001-02-03T04:05:06Z',
};

const write = (dir, name, content) => {
    fs.mkdirSync(path.dirname(path.join(dir, name)), { recursive: true });
    fs.writeFileSync(path.join(dir, name), content);
};
const edit = (dir, name, from, to) => {
    const text = fs.readFileSync(path.join(dir, name), 'utf8');
    if (!text.includes(from)) throw new Error(`the sandbox's ${name} no longer holds ${JSON.stringify(from)}`);
    write(dir, name, text.replace(from, to));
};

/** The frozen tree alone, in `dir`: a directory that is not a repository. */
export function plainSandbox(dir) {
    fs.cpSync(tree, dir, { recursive: true });
    return dir;
}

/**
 * The repository, in the empty directory `dir`. HEAD~1 is the frozen tree; HEAD adds a function, a binary file and a file over the size a view shows;
 * the working tree on top has an edit, a deletion, an untracked file and an ignored one.
 */
export function makeSandbox(dir) {
    const git = (...args) => execFileSync('git', ['-C', dir, ...args], { env: gitEnv, stdio: ['ignore', 'pipe', 'inherit'] });
    const commit = (message) => { git('add', '-A'); git('commit', '-qm', message); };
    plainSandbox(dir);
    git('init', '-q', '-b', 'main', '--object-format=sha1');
    git('config', 'core.autocrlf', 'false');
    git('config', 'core.filemode', 'false');   // the commit ids in the expected text must not depend on the checkout's file system marking files executable
    commit('the frozen tree');

    edit(dir, 'src/util.js', 'export function total', 'export function largest(values) {\n    return Math.max(...values);\n}\n\nexport function total');
    write(dir, 'assets/logo.bin', Buffer.from([137, 80, 0, 1, 2]));
    write(dir, 'assets/large.js', 'x();\n'.repeat(80000));
    commit('a function and two files a view does not print');

    edit(dir, 'src/app.js', 'const LIMIT = 3;', 'const LIMIT = 5;');
    fs.rmSync(path.join(dir, 'src/gen/table4.csv'));
    write(dir, 'src/added.js', 'export function added() {\n    return true;\n}\n');
    write(dir, 'scratch/ignored.js', 'ignored();\n');
    return dir;
}

// One question each, asked of both callers: the command (`args`) and the server's fold over a view (`request`).
const ask = (name, { dir = '', level = 'names', folds = [], opens = [], reveals = [], budget, floor, nearest = [], rev } = {}) => ({
    name, rev,
    commandOnly: opens.length > 0,   // the server's request has no `open`
    args: ['fold', dir || '.', level, ...folds.flatMap(([target, to]) => ['--fold', target, to]), ...opens.flatMap((at) => ['--open', at]),
        ...reveals.flatMap((at) => ['--reveal', at]),
        ...(budget === undefined ? [] : ['--budget', String(budget)]), ...(floor === undefined ? [] : ['--floor', String(floor)]),
        ...nearest.flatMap((file) => ['--nearest', file]), ...(rev ? ['--rev', rev] : [])],
    request: { root: dir, level, requests: [...folds.map(([target, fold]) => ({ target, fold })), ...reveals.map((reveal) => ({ reveal }))],
        ...(budget === undefined ? {} : { budget }), ...(floor === undefined ? {} : { floor }), ...(nearest.length ? { nearest } : {}) },
});

export const cases = [
    ask('project'),
    ask('folder', { dir: 'src' }),
    ask('declarations', { folds: [['src/', 'declarations']] }),
    ask('subtree', { level: 'line', folds: [['src/**', 'context']] }),
    ask('one-file', { level: 'line', folds: [['src/app.js', 'full']] }),
    ask('one-target', { level: 'line', folds: [['src/app.js#Counter/add', 'full']] }),
    ask('reveal', { folds: [['src/core/engine.cpp', 'context']], reveals: ['src/core/engine.cpp#7-8'] }),
    ask('open', { level: 'line', opens: ['src/app.js#Counter/add'] }),
    ask('run', { level: 'line', folds: [['src/gen/table0.csv', 'line']] }),
    ask('unavailable', { folds: [['assets/', 'full']] }),
    ask('absent', { folds: [['gone/', 'names'], ['src/none.js', 'full']] }),
    ask('budget', { folds: [['src/', 'full']], budget: 300 }),
    // The band: a focus deep in the tree raises what it includes and what sits beside it before the rest; a caller's ranking overrides that.
    ask('focus', { level: 'line', folds: [['src/core/engine.cpp', 'full']], floor: 1500, budget: 2500 }),
    ask('nearest', { level: 'line', folds: [['src/core/engine.cpp', 'full']], floor: 1500, budget: 2500, nearest: ['docs/guide.md'] }),
    ask('documents', { dir: 'docs', level: 'declarations' }),
    ask('edges-context', { level: 'line', folds: [['edge/**', 'context']] }),
    ask('edges-full', { level: 'line', folds: [['edge/**', 'full']] }),
    ask('head', { folds: [['src/', 'declarations']], rev: 'HEAD' }),
    ask('parent', { folds: [['src/', 'declarations']], rev: 'HEAD~1' }),
];

/** Every file of `tree/edge`, by repository path: each is folded on its own, as an agent folds a file. */
export const edgeFiles = fs.readdirSync(path.join(tree, 'edge'), { recursive: true })
    .map((name) => 'edge/' + name.replaceAll('\\', '/')).filter((name) => fs.statSync(path.join(tree, name)).isFile()).sort();

export const edgeLevels = ['line', 'names', 'context', 'declarations', 'full'];

/** One file at one level, from the command alone. */
export const fileCases = edgeFiles.flatMap((file) => edgeLevels.map((level) =>
    ({ name: `file/${file.slice('edge/'.length).replaceAll('/', '-').replaceAll(' ', '_')}.${level}`, args: ['fold', file, level] })));

/** The text the built command prints for a case in the sandbox at `dir`. */
export const printed = (exe, dir, { args }) => {
    const text = execFileSync(exe, [...args, '--root', dir], { encoding: 'utf8', env: gitEnv, cwd: dir });
    // Only Windows' own text mode is undone: a carriage return the source holds is part of the answer.
    return process.platform === 'win32' ? text.replaceAll('\r\n', '\n') : text;
};

if (process.argv[1] === fileURLToPath(import.meta.url)) {
    const update = process.argv.includes('--update');
    const given = process.argv.slice(2).find((arg) => arg !== '--update');
    const dir = update ? fs.mkdtempSync(path.join(os.tmpdir(), 's0c-sandbox-')) : path.resolve(given ?? path.join(root, 'out', 'sandbox'));
    if (fs.existsSync(dir) && fs.readdirSync(dir).length) throw new Error(`${dir} is not empty`);
    fs.mkdirSync(dir, { recursive: true });
    if (!update) {
        makeSandbox(dir);
        console.log(dir);
    } else {
        try {
            makeSandbox(dir);
            const exe = builtExecutable();
            if (!exe) throw new Error('build the native CLI first');
            const answers = [...cases, ...fileCases].map((one) => [one.name, printed(exe, dir, one)]);   // all, before the ones held are removed
            fs.rmSync(expected, { recursive: true, force: true });
            fs.mkdirSync(path.join(expected, 'file'), { recursive: true });
            for (const [name, text] of answers) fs.writeFileSync(path.join(expected, `${name}.txt`), text);
            console.log(`${answers.length} answers written to ${path.relative(root, expected)}`);
        } finally {
            fs.rmSync(dir, { recursive: true, force: true });
        }
    }
}
