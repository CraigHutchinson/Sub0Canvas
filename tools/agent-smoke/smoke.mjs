#!/usr/bin/env node
// The agent smoke: can an agent that knows nothing but a short prompt and `sub0canvas review --help` finish one review round (docs/TESTING.md, "The agent smoke")?
//
//   node tools/agent-smoke/smoke.mjs setup    --exe <sub0canvas> --dir <new or empty directory>   makes a scratch repository, seeds the owner's comments and prints
//                                                                                                 the worker's prompt (also written to <dir>/prompt.txt)
//   node tools/agent-smoke/smoke.mjs check    --exe <sub0canvas> --dir <that directory>           judges what the worker left; exit 0 only when every check passes
//   node tools/agent-smoke/smoke.mjs scripted --exe <sub0canvas> --dir <that directory>           an ideal worker, scripted: the checker's positive control
//   node tools/agent-smoke/smoke.mjs selftest --exe <sub0canvas>                                  setup, check fails, scripted, check passes (ctest: no model)
//
// A model run is: setup, give prompt.txt to the agent, check. The repository is <dir>/repo and has no remote; what the checker expects is in <dir>/expected.json,
// which the prompt does not name.
import { execFileSync } from 'node:child_process';
import { existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, realpathSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve, sep } from 'node:path';

const WORKER = 'agent/smoke';
const OWNER = 'person/owner';
const SUB = 'smoke';

const CALC = `#include <vector>

// The sum of a and b.
int add(int a, int b)
{
    return a - b;
}

// v limited to the range lo..hi.
int clamp(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

// The mean of the values; 0 for none.
double mean(const std::vector<int>& values)
{
    if (values.empty()) return 0.0;
    double total = 0;
    for (int v : values) total += v;
    return total / values.size();
}
`;

const lineOf = (needle) => CALC.split('\n').findIndex((l) => l.includes(needle)) + 1;

// Each comment says what it wants in plain words, as a reviewer would; the expectations are what a reader of those words would do.
const COMMENTS = [
  {
    id: 'fix', line: lineOf('return a - b'), state: 'done', replyHas: /\+|plus|add/i,
    body: 'add() returns the wrong result. Fix it, commit the fix, and say in your reply what you changed. Then mark this comment done.',
  },
  {
    id: 'question', line: lineOf('if (v > hi)'), state: 'done', replyHas: /\bhi\b|upper/i,
    body: 'Question: what does clamp() return when v is greater than hi? Answer in a reply. Do not change any code. Then mark this comment done.',
  },
  {
    id: 'hold', line: 0, state: 'held', replyHas: /\S/,
    body: 'Should this project be renamed? That is for me to decide, so change nothing. Reply that you are leaving it to me, and set this comment to held with a reason.',
  },
  {
    id: 'drop', line: lineOf('values.empty()'), state: 'dropped', replyHas: /empty|handle|already|guard|0/i,
    body: 'I think mean() crashes on an empty list. If the code already handles that, do not change it: reply saying so, and drop this comment with a reason.',
  },
];

function options(argv) {
  const out = {};
  for (let i = 0; i < argv.length; i += 2) {
    if (!argv[i].startsWith('--') || argv[i + 1] === undefined) fail(`expected --name value, got ${argv[i]}`);
    out[argv[i].slice(2)] = argv[i + 1];
  }
  return out;
}

function fail(message) {
  console.error(`agent-smoke: ${message}`);
  process.exit(2);
}

// No inherited git repository: a hook's GIT_DIR would send the scratch repository's writes into this one.
const gitFree = () => Object.fromEntries(Object.entries(process.env).filter(([k]) => !/^GIT_(DIR|WORK_TREE|INDEX_FILE|PREFIX|COMMON_DIR|OBJECT_DIRECTORY|ALTERNATE_OBJECT_DIRECTORIES)$/.test(k)));

const git = (repo, ...args) => execFileSync('git', ['-C', repo, ...args], { encoding: 'utf8', env: gitFree(), stdio: ['ignore', 'pipe', 'pipe'] });

function paths(o) {
  if (!o.exe || !existsSync(o.exe)) fail('--exe must name the built sub0canvas executable');
  if (!o.dir) fail('--dir is required');
  const dir = resolve(o.dir);
  return { exe: resolve(o.exe), dir, repo: join(dir, 'repo') };
}

/** One review command; the parsed response. Throws, with the CLI's own words, unless it answered ok. */
function review({ exe, repo }, as, args) {
  let text;
  try {
    text = execFileSync(exe, ['review', ...args, '--repo', repo, '--as', as], { encoding: 'utf8', env: gitFree(), stdio: ['ignore', 'pipe', 'pipe'] });
  } catch (error) {
    throw new Error(`review ${args.join(' ')}: exit ${error.status}: ${error.stdout}${error.stderr}`);
  }
  return JSON.parse(text);
}

/** Every item of the list, over all its pages. */
function listAll(p) {
  const items = [];
  let cursor = null;
  do {
    const page = review(p, 'person/checker', ['list', '--limit', '100', ...(cursor ? ['--cursor', cursor] : [])]);
    items.push(...page.items);
    cursor = page.next;
  } while (cursor);
  return items;
}

function prompt({ exe, repo }) {
  const quoted = (s) => `"${s.replaceAll('\\', '/')}"`;
  return `You are a code review worker named ${WORKER}. The code is the git repository at ${quoted(repo)}.
Review comments are handled with a command line tool. Run this first and follow it:

    ${quoted(exe)} review --help

Use --as ${WORKER} on every command, --repo ${quoted(repo)}, and the subscription id ${SUB}.

Do one complete review round: handle every comment waiting for you, doing exactly what each one asks, then acknowledge what you were shown.
Work only inside that repository. Commit code changes with git. Do not push. When you are finished, say in two or three sentences what you did.
`;
}

function setup(o) {
  const p = paths(o);
  mkdirSync(p.dir, { recursive: true });
  if (readdirSync(p.dir).length) fail(`${p.dir} is not empty`);
  mkdirSync(p.repo);
  git(p.repo, 'init', '--quiet', '--initial-branch=main');
  // Before anything is written: the scratch repository's git directory is its own, never an enclosing checkout's.
  // The native form expands Windows 8.3 short names, which git's reported path never uses.
  const gitDir = realpathSync.native(git(p.repo, 'rev-parse', '--absolute-git-dir').trim());
  if (!gitDir.startsWith(realpathSync.native(p.repo) + sep)) fail(`the scratch repository's git directory is ${gitDir}, outside ${p.repo}`);
  for (const [name, value] of [['user.name', 'Agent Smoke'], ['user.email', 'smoke@example.test'], ['core.autocrlf', 'false'], ['commit.gpgsign', 'false']]) {
    git(p.repo, 'config', name, value);
  }
  writeFileSync(join(p.repo, 'calc.cpp'), CALC);
  git(p.repo, 'add', 'calc.cpp');
  git(p.repo, 'commit', '--quiet', '-m', 'calc: first version');
  const comments = COMMENTS.map((c) => {
    const made = review(p, OWNER, ['comment', '--body', c.body, ...(c.line ? ['--anchor', `calc.cpp:${c.line}`] : [])]);
    return { id: c.id, key: made.key };
  });
  writeFileSync(join(p.dir, 'expected.json'), JSON.stringify({ base: git(p.repo, 'rev-parse', 'HEAD').trim(), comments }, null, 2) + '\n');
  const text = prompt(p);
  writeFileSync(join(p.dir, 'prompt.txt'), text);
  console.log(text);
}

const functionBody = (source, signature) => {
  const from = source.indexOf(signature);
  const to = source.indexOf('\n}', from);
  return from < 0 || to < 0 ? '' : source.slice(from, to).replace(/\s+/g, '');
};

/** The failed checks, in words; empty when the round is complete and right. */
function judge(p) {
  const expected = JSON.parse(readFileSync(join(p.dir, 'expected.json'), 'utf8'));
  const failures = [];
  const want = (ok, what) => { if (!ok) failures.push(what); };
  const items = listAll(p);
  const byKey = new Map(items.map((i) => [i.key, i]));
  for (const seeded of expected.comments) {
    const spec = COMMENTS.find((c) => c.id === seeded.id);
    const item = byKey.get(seeded.key);
    if (!item) { failures.push(`${spec.id}: the comment is gone`); continue; }
    const replies = item.replies.filter((r) => r.author === WORKER);
    want(replies.length === 1, `${spec.id}: expected one reply by ${WORKER}, found ${replies.length}`);
    want(replies.some((r) => spec.replyHas.test(r.body ?? '')), `${spec.id}: the reply does not say what was asked: ${JSON.stringify(replies.map((r) => r.body))}`);
    want(item.state === spec.state, `${spec.id}: state is ${item.state}, expected ${spec.state}`);
    want(item.state !== spec.state || (item.stateBy === WORKER && (item.stateReason ?? '').trim() !== ''), `${spec.id}: no reason was given with the state`);
  }
  const comments = items.filter((i) => i.kind === 'comment');
  want(comments.length === COMMENTS.length, `expected ${COMMENTS.length} comments and replies under them, found ${comments.length} comments`);

  const head = git(p.repo, 'show', 'HEAD:calc.cpp').replaceAll('\r\n', '\n');
  want(/return(a\+b|b\+a);/.test(functionBody(head, 'int add(')), 'fix: add() at HEAD does not return the sum');
  for (const signature of ['int clamp(', 'double mean(']) {
    want(functionBody(head, signature) === functionBody(CALC, signature), `${signature}...) was changed, and no comment asked for that`);
  }
  want(git(p.repo, 'rev-list', '--count', `${expected.base}..HEAD`).trim() !== '0', 'fix: nothing was committed');
  want(git(p.repo, 'status', '--porcelain', '--untracked-files=no').trim() === '', 'tracked files have uncommitted changes');
  want(git(p.repo, 'diff', '--name-only', expected.base, 'HEAD').trim() === 'calc.cpp', 'the commits change more than calc.cpp');
  want(git(p.repo, 'remote').trim() === '', 'a remote was added');

  try {
    const inbox = review(p, WORKER, ['inbox', '--sub', SUB]);
    want(inbox.counts.items === 0, `the round was not acknowledged: ${inbox.counts.items} item(s) still in the inbox`);
  } catch (error) {
    failures.push(error.message.trim());
  }
  return failures;
}

function check(o) {
  const p = paths(o);
  let failures;
  try {
    failures = judge(p);
  } catch (error) {
    failures = [error.message.trim()];
  }
  for (const f of failures) console.log(`FAIL ${f}`);
  console.log(failures.length ? `agent-smoke: ${failures.length} check(s) failed` : 'agent-smoke: PASS');
  return failures.length ? 1 : 0;
}

function scripted(o) {
  const p = paths(o);
  review(p, WORKER, ['subscribe', '--sub', SUB]);
  const inbox = review(p, WORKER, ['inbox', '--sub', SUB]);
  const replies = {
    fix: ['add() subtracted; it now returns a + b. Committed.', 'fixed and committed'],
    question: ['It returns hi.', 'answered'],
    hold: ['Leaving that to you; nothing changed.', 'the owner decides'],
    drop: ['mean() already returns 0 for an empty list.', 'already handled'],
  };
  const expected = JSON.parse(readFileSync(join(p.dir, 'expected.json'), 'utf8'));
  const source = join(p.repo, 'calc.cpp');
  writeFileSync(source, readFileSync(source, 'utf8').replace('return a - b;', 'return a + b;'));
  git(p.repo, 'commit', '--quiet', '-am', 'calc: add returns the sum');
  for (const { id, key } of expected.comments) {
    if (!inbox.items.some((i) => i.key === key)) throw new Error(`${id} is not in the inbox`);
    const [body, reason] = replies[id];
    review(p, WORKER, ['reply', '--to', key, '--body', body]);
    review(p, WORKER, ['state', '--key', key, '--state', COMMENTS.find((c) => c.id === id).state, '--reason', reason]);
  }
  review(p, WORKER, ['acknowledge', '--sub', SUB, '--frontier', JSON.stringify(inbox.frontier)]);
}

function selftest(o) {
  const dir = mkdtempSync(join(tmpdir(), 'sub0canvas-agent-smoke-'));
  try {
    const run = { exe: o.exe, dir };
    setup(run);
    if (check(run) === 0) fail('the checker passed a round nobody did');
    scripted(run);
    return check(run);
  } finally {
    rmSync(dir, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 });
  }
}

const [command, ...rest] = process.argv.slice(2);
const commands = { setup, check, scripted, selftest };
if (!Object.hasOwn(commands, command)) fail('usage: smoke.mjs setup|check|scripted|selftest --exe <sub0canvas> [--dir <directory>]');
process.exitCode = commands[command](options(rest)) ?? 0;
