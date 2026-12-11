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

test('every top-level document and captured block appears in an index', () => {
    // AGENTS.md "What this is" is the one list of what each document holds; docs/README.md (P2-A6) routes by task.
    // VIEWER.md is the recorded exception (2026-12-11): its AGENTS row is added by the P2-A6 draft; remove the exception when that lands.
    const exceptions = new Set(['VIEWER.md']);
    const faults = [];
    const agents = read(path.join(root, 'AGENTS.md'));
    const indexFile = path.join(root, 'docs', 'README.md');
    const index = fs.existsSync(indexFile) ? read(indexFile) : null;
    for (const entry of fs.readdirSync(path.join(root, 'docs'), { withFileTypes: true })) {
        if (!entry.isFile() || !entry.name.endsWith('.md') || entry.name === 'README.md') continue;
        if (!agents.includes(`(docs/${entry.name})`) && !exceptions.has(entry.name)) faults.push(`${entry.name}: not in the AGENTS.md document table`);
        if (index !== null && !index.includes(`(${entry.name})`)) faults.push(`${entry.name}: not routed in docs/README.md`);
    }
    const cleanReadme = read(path.join(root, 'docs', 'clean', 'README.md'));
    for (const entry of fs.readdirSync(path.join(root, 'docs', 'clean'), { withFileTypes: true })) {
        if (entry.isDirectory() && !cleanReadme.includes(`(${entry.name}/README.md)`)) faults.push(`${entry.name}: not in the docs/clean/README.md Blocks table`);
    }
    assert.deepEqual(faults, []);
});

test('quoted-title references resolve to a real heading', () => {
    // The D5 failure mode: a link followed by a quoted section title, which the anchor check cannot see.
    const faults = [];
    const headings = (file) => [...read(file).matchAll(/^#+ (.*)$/gm)].map((m) => m[1].trim());
    for (const file of markdown(root)) {
        const text = read(file);
        const refs = [
            ...[...text.matchAll(/\]\(([^)\s]+\.md)(?:#[^)]*)?\)\s*["“]([^"”]{3,80})["”]/g)].map((m) => [path.join(path.dirname(file), m[1]), m[2]]),
            ...[...text.matchAll(/\b([A-Z][A-Za-z0-9_-]*\.md)\s+["“]([^"”]{3,80})["”]/g)]
                .map((m) => [path.join(path.dirname(file), m[1]), m[2]]).filter(([dest]) => fs.existsSync(dest)),
        ];
        for (const [dest, title] of refs) {
            if (!fs.existsSync(dest)) continue; // the link check above owns missing files
            if (!headings(dest).some((h) => h === title || h.startsWith(`${title} `) || h.startsWith(`${title} (`)))
                faults.push(`${path.relative(root, file)}: ${path.basename(dest)} has no heading "${title}"`);
        }
    }
    assert.deepEqual(faults, []);
});

test('a captured block does not restate a legacy document', () => {
    // 8-word shingles shared between a block's spec/consumer and any one legacy top-level document.
    // Measured 2026-12-11: the largest overlap is 11 (block-discovery/spec.md against CLI.md); the threshold flags restatement, not shared terms.
    const threshold = 20;
    const shingles = (text) => {
        const words = text.toLowerCase().match(/[a-z0-9]+/g) ?? [];
        return new Set(words.slice(0, -7).map((_, i) => words.slice(i, i + 8).join(' ')));
    };
    const legacy = fs.readdirSync(path.join(root, 'docs'), { withFileTypes: true })
        .filter((e) => e.isFile() && e.name.endsWith('.md'))
        .map((e) => [e.name, shingles(read(path.join(root, 'docs', e.name)))]);
    const faults = [];
    const clean = path.join(root, 'docs', 'clean');
    for (const entry of fs.readdirSync(clean, { withFileTypes: true }).filter((e) => e.isDirectory())) {
        for (const name of ['spec.md', 'consumer.md']) {
            const mine = shingles(read(path.join(clean, entry.name, name)));
            for (const [doc, theirs] of legacy) {
                const shared = [...mine].filter((s) => theirs.has(s)).length;
                if (shared > threshold) faults.push(`${entry.name}/${name}: ${shared} 8-word runs shared with ${doc} (threshold ${threshold})`);
            }
        }
    }
    assert.deepEqual(faults, []);
});
