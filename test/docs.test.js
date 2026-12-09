// The documentation checks the clean-room workflow relies on (docs/clean/WORKFLOW.md): every relative link and anchor in a Markdown file resolves, and each
// captured block holds its six files, numbers its rules once and cites only plan items it has.
'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const root = path.join(__dirname, '..');
const skip = new Set(['node_modules', 'build', 'out']);
const markdown = (dir) => fs.readdirSync(dir, { withFileTypes: true }).flatMap((e) => {
    // The project's own files: a dot directory other than .github is a tool's or a dependency cache (CI keeps one in the checkout).
    if (skip.has(e.name) || (e.isDirectory() && e.name.startsWith('.') && e.name !== '.github')) return [];
    const full = path.join(dir, e.name);
    return e.isDirectory() ? markdown(full) : e.name.endsWith('.md') ? [full] : [];
});
const read = (file) => fs.readFileSync(file, 'utf8');
const slug = (heading) => heading.trim().toLowerCase().replace(/\[([^\]]*)\]\([^)]*\)/g, '$1').replace(/[^\p{L}\p{N}_\- ]/gu, '').replace(/ /g, '-');
const anchors = (file) => new Set([...read(file).matchAll(/^#+ (.*)$/gm)].map((m) => slug(m[1])));

test('every relative link and anchor in the Markdown resolves', () => {
    const broken = [];
    for (const file of markdown(root)) {
        for (const [, url] of read(file).matchAll(/\]\(([^)\s]+)\)/g)) {
            if (/^(https?|mailto):/.test(url)) continue;
            const [target, anchor] = url.split('#');
            const dest = target ? path.join(path.dirname(file), target) : file;
            if (!fs.existsSync(dest) || (anchor && dest.endsWith('.md') && !anchors(dest).has(anchor))) broken.push(`${path.relative(root, file)}: ${url}`);
        }
    }
    assert.deepEqual(broken, []);
});

test('each captured block is whole, numbers its rules once and cites plan items it has', () => {
    const clean = path.join(root, 'docs', 'clean');
    const faults = [];
    for (const entry of fs.readdirSync(clean, { withFileTypes: true }).filter((e) => e.isDirectory())) {
        const at = (name) => path.join(clean, entry.name, name);
        const missing = ['README.md', 'spec.md', 'consumer.md', 'design.md', 'plan.md', 'provenance.md'].filter((name) => !fs.existsSync(at(name)));
        if (missing.length) {
            faults.push(`${entry.name}: missing ${missing.join(', ')}`);
            continue;
        }
        const rules = [...read(at('spec.md')).matchAll(/^(?:\* |\| )\*\*([A-Z]\d+[a-z]?)\b/gm)].map((m) => m[1]);
        for (const rule of new Set(rules.filter((r, i) => rules.indexOf(r) !== i))) faults.push(`${entry.name}: rule ${rule} is numbered twice`);
        const items = new Set([...read(at('plan.md')).matchAll(/^\| (P\d+) \|/gm)].map((m) => m[1]));
        // Every open item is in the one list of what is left: the numbers written after this block's plan, up to the next link.
        const listed = new Set(read(path.join(root, 'docs', 'BACKLOG.md')).split(`](clean/${entry.name}/plan.md)`).slice(1)
            .flatMap((after) => after.split(/\[|\n/)[0].match(/\bP\d+\b/g) ?? []));
        for (const item of items) if (!listed.has(item)) faults.push(`${entry.name}: plan item ${item} is not in BACKLOG.md`);
        const known = read(at('README.md')).split(/^## Known issues$/m)[1];
        if (known === undefined) faults.push(`${entry.name}: README.md has no "Known issues" section`);
        else for (const [item] of known.split(/^\*\*Owns/m)[0].matchAll(/\bP\d+\b/g)) if (!items.has(item)) faults.push(`${entry.name}: Known issues cites ${item}, not in plan.md`);
        for (const [, file] of read(at('spec.md')).matchAll(/^\| T\d+ \| `([^`]+)`/gm)) if (!fs.existsSync(path.join(root, file))) faults.push(`${entry.name}: test ${file} does not exist`);
    }
    assert.deepEqual(faults, []);
});

test('each captured block file is within its size budget', () => {
    const clean = path.join(root, 'docs', 'clean');
    const budgets = { 'spec.md': 200, 'consumer.md': 120 };
    // Over budget when the budgets were set (2026-12-09, #113 P2-B1): a listed file is allowed the count recorded here and no more, so the
    // exception is visible and cannot grow; it leaves the list when the file is split. A file not listed here is held to the budget itself.
    const exceptions = { 'block-discovery/spec.md': 213, 'block-discovery/consumer.md': 121 };
    const faults = [];
    for (const entry of fs.readdirSync(clean, { withFileTypes: true }).filter((e) => e.isDirectory())) {
        for (const [name, budget] of Object.entries(budgets)) {
            const file = path.join(clean, entry.name, name);
            if (!fs.existsSync(file)) continue;
            const text = read(file);
            const lines = text === '' ? 0 : text.split('\n').length - (text.endsWith('\n') ? 1 : 0);
            const key = `${entry.name}/${name}`;
            if (lines > (exceptions[key] ?? budget)) faults.push(exceptions[key] === undefined
                ? `${entry.name}: ${name} is ${lines} lines, over its ${budget}-line budget`
                : `${entry.name}: ${name} is ${lines} lines, over the ${exceptions[key]} lines its size exception allows`);
        }
    }
    assert.deepEqual(faults, []);
});
