const test = require('node:test');
const assert = require('node:assert/strict');
const { parse, inline } = require('../src/markdown.js');

const shape = (nodes) => nodes.map((node) => [node.type, node.first, node.last]);

test('Markdown is read into blocks that keep their source lines', () => {
    const text = ['Title', '=====', '', 'One', 'two.', '', '## Sub ##', '- a', '- b', '  more', '1. one', '', '> quoted', '> # inside', '',
        '```js', '# not a heading', '```', '', '---', '| a | b |', '|---|:-:|', '| 1 | `x|y` |', '~~~', 'open'].join('\n');
    const nodes = parse(text);
    assert.deepEqual(shape(nodes), [['heading', 1, 2], ['paragraph', 4, 5], ['heading', 7, 7], ['list', 8, 10], ['list', 11, 11], ['quote', 13, 14],
        ['code', 16, 18], ['rule', 20, 20], ['table', 21, 23], ['code', 24, 25]]);
    assert.deepEqual([nodes[0].level, nodes[0].text, nodes[2].level, nodes[2].text], [1, 'Title', 2, 'Sub']);
    assert.equal(nodes[1].text, 'One two.');
    assert.deepEqual(nodes[3].items.map((item) => item.text), ['a', 'b more']);
    assert.deepEqual([nodes[3].ordered, nodes[4].ordered], [false, true]);
    assert.deepEqual(shape(nodes[5].children), [['paragraph', 13, 13], ['heading', 14, 14]]);
    assert.deepEqual([nodes[6].lang, nodes[6].text], ['js', '# not a heading']);
    assert.deepEqual(nodes[8].rows, [['a', 'b'], ['1', '`x|y`']]);
});

test('inline Markdown is tokens; only a web or mail address becomes a link', () => {
    assert.deepEqual(inline('a `<b>` **bold _in_** [site](https://example.test/x) ![shot](a.png)'), [
        { type: 'text', text: 'a ' }, { type: 'code', text: '<b>' }, { type: 'text', text: ' ' },
        { type: 'strong', children: [{ type: 'text', text: 'bold ' }, { type: 'em', children: [{ type: 'text', text: 'in' }] }] },
        { type: 'text', text: ' ' }, { type: 'link', href: 'https://example.test/x', children: [{ type: 'text', text: 'site' }] },
        { type: 'text', text: ' ' }, { type: 'text', text: 'shot' },
    ]);
    for (const target of ['javascript:alert(1)', 'data:text/html,x', '../other.md', '#here']) {
        assert.equal(inline(`[go](${target})`)[0].href, undefined, target);
    }
    assert.deepEqual(inline('snake_case_name and 2 * 3 * 4'), [{ type: 'text', text: 'snake_case_name and 2 * 3 * 4' }]);
});
