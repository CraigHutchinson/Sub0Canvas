// The viewer writes the same block reference as the library: both read fixtures/block-reference/vectors.tsv.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { reference, targetOf } = require('../src/block-reference.js');

const vectors = fs.readFileSync(path.join(__dirname, '..', 'fixtures', 'block-reference', 'vectors.tsv'), 'utf8')
    .split(/\r?\n/).filter(Boolean).map((line) => line.split('\t'));

test('a reference is the text the shared vectors give', () => {
    assert.ok(vectors.length > 0);
    for (const [file, target, first, last, revision, expected] of vectors)
        assert.equal(reference(file, target, Number(first), Number(last), revision || undefined), expected);
});

test('a block whose name another block of the file has is named by its lines', () => {
    const outer = { name: 'Notes', first: 1, last: 9 };
    const inner = { name: 'Notes', first: 3, last: 9 };
    const other = { name: 'Use', first: 10, last: 12 };
    assert.equal(targetOf([outer, inner, other], inner), '3-9');
    assert.equal(targetOf([outer, inner, other], other), 'Use');
    assert.equal(targetOf([{ name: '', first: 2, last: 4 }], { name: '', first: 2, last: 4 }), '2-4');
});
