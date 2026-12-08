// The requirement trace (tools/trace/): its faults on made-up input, then this repository's own needs, which must have none.
'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const path = require('node:path');
const fs = require('node:fs');
const { pathToFileURL } = require('node:url');

const tool = (name) => import(pathToFileURL(path.join(__dirname, '..', 'tools', 'trace', name)).href);

const spec = [
    '* **S1** One. [built: T1]',
    '| **S2** | two | [planned] |',
    '* **S3 Titled.** Three. [built, no test]',
    '',
    '## 4. Requirements',
    '',
    '| requirement | rules | open |',
    '|---|---|---|',
    '| R-A-1 | S1 to S3 | |',
    '| R-A-2 | S9 | |',
    '| R-A-4 | | |',
    '| R-Z-1 | S1 | |',
].join('\n');
const catalogue = ['| R-A-1 | first |', '| R-A-2 | second |', '| R-A-3 | third |', '| R-A-4 | fourth |', '| R-B-1 | other |'].join('\n') + '\n';

test('the trace expands ranges, reads marks, records citations and names every fault', async () => {
    const { trace, markdownMatrix } = await tool('trace.mjs');
    const result = trace({ requirements: catalogue, areas: [{ name: 'a', spec }], sources: [{ path: 't.js', text: '// R-A-1, R-B-1' }], covered: ['R-A'] });
    const first = result.needs.find((n) => n.id === 'R-A-1');
    assert.deepEqual(first.areas[0].rules, [{ rule: 'S1', mark: 'built: T1' }, { rule: 'S2', mark: 'planned' }, { rule: 'S3', mark: 'built, no test' }]);
    assert.deepEqual(first.cited, ['t.js']);
    assert.deepEqual(result.faults, [
        'a maps R-A-2 to S9, which its spec does not have',
        'a maps R-A-4 to no rule and no open item',
        'a maps R-Z-1, which is not a requirement',
        'R-A-3 is in a covered family and no area maps it',
    ]);
    assert.match(markdownMatrix(result), /\| R-B-1 \|  \| t\.js \|/);
});

test('this repository has no trace fault', async () => {
    const { trace } = await tool('trace.mjs');
    const { gather } = await tool('cli.mjs');
    const root = path.join(__dirname, '..');
    const settings = JSON.parse(fs.readFileSync(path.join(root, 'tools', 'trace', 'settings.json'), 'utf8'));
    assert.deepEqual(trace(gather(root, settings)).faults, []);
});
