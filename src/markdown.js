// The Markdown the viewer renders: headings, paragraphs, lists, quotes, fenced code, tables and rules, with code, emphasis and links inside them. It
// reads text into data and makes no markup, so a host builds elements and nothing in a document is ever run. Each block keeps its source lines.
//
// Works as a classic browser script (window.S0Markdown) and as a CommonJS module (require('./markdown.js')).
(function (root, factory) {
    const api = factory();
    if (typeof module === 'object' && module.exports) module.exports = api;
    else root.S0Markdown = api;
})(typeof globalThis !== 'undefined' ? globalThis : this, function () {
    'use strict';

    const atx = /^ {0,3}(#{1,6})(?:[ \t]+(.*?))?(?:[ \t]+#+)?[ \t]*$/;
    const setext = /^ {0,3}(=+|-+)[ \t]*$/;
    const fence = /^ {0,3}(`{3,}|~{3,})[ \t]*([^`]*)$/;
    const rule = /^ {0,3}([-*_])(?:[ \t]*\1){2,}[ \t]*$/;
    const quoted = /^ {0,3}>[ \t]?/;
    const listed = /^( {0,3})([-*+]|\d{1,9}[.)])(?:[ \t]+(.*))?$/;
    const tableRule = /^[ \t]*\|?[ \t]*:?-+:?[ \t]*(\|[ \t]*:?-+:?[ \t]*)*\|?[ \t]*$/;
    const starts = (line) => atx.test(line) || fence.test(line) || rule.test(line) || quoted.test(line) || listed.test(line);

    /** A table row's cells; a `|` escaped or inside backticks is text. */
    function cells(line) {
        const out = [''];
        let code = false;
        for (let i = 0; i < line.length; i++) {
            const c = line[i];
            if (c === '\\' && line[i + 1] === '|') { out[out.length - 1] += '|'; i++; continue; }
            if (c === '`') code = !code;
            if (c === '|' && !code) out.push('');
            else out[out.length - 1] += c;
        }
        if (!out[0].trim()) out.shift();
        if (out.length && !out.at(-1).trim()) out.pop();
        return out.map((cell) => cell.trim());
    }

    /** The blocks of `lines`, the first of which is source line `base`. `depth` bounds quotes inside quotes. */
    function blocks(lines, base, depth) {
        const out = [];
        let i = 0;
        const add = (type, from, extra) => out.push({ type, first: base + from, last: base + i - 1, ...extra });
        while (i < lines.length) {
            const line = lines[i], from = i;
            let match;
            if (!line.trim()) { i++; continue; }
            if ((match = fence.exec(line))) {
                const closes = new RegExp(`^ {0,3}${match[1][0]}{${match[1].length},}[ \\t]*$`);
                const body = [];
                for (i++; i < lines.length && !closes.test(lines[i]); i++) body.push(lines[i]);
                if (i < lines.length) i++;
                add('code', from, { lang: match[2].trim().split(/\s+/)[0], text: body.join('\n') });
            } else if ((match = atx.exec(line))) {
                i++;
                add('heading', from, { level: match[1].length, text: match[2] ?? '' });
            } else if (rule.test(line)) {
                i++;
                add('rule', from);
            } else if (quoted.test(line) && depth < 8) {
                const body = [];
                for (; i < lines.length && quoted.test(lines[i]); i++) body.push(lines[i].replace(quoted, ''));
                add('quote', from, { children: blocks(body, base + from, depth + 1) });
            } else if ((match = listed.exec(line))) {
                const ordered = /\d/.test(match[2]), items = [];
                while (i < lines.length) {
                    const item = listed.exec(lines[i]);
                    if (item && /\d/.test(item[2]) === ordered) items.push({ line: base + i, indent: item[1].length, text: item[3] ?? '' });
                    else if (item) break;
                    else if (/^[ \t]+\S/.test(lines[i])) {
                        const nested = /^[ \t]+([-*+]|\d{1,9}[.)])[ \t]+(.*)$/.exec(lines[i]);
                        if (nested) items.push({ line: base + i, indent: nested[0].length - nested[0].trimStart().length, text: nested[2] });
                        else items.at(-1).text += ` ${lines[i].trim()}`;
                    } else break;
                    i++;
                }
                add('list', from, { ordered, items });
            } else if (line.includes('|') && tableRule.test(lines[i + 1] ?? '')) {
                const rows = [cells(line)];
                for (i += 2; i < lines.length && lines[i].trim() && lines[i].includes('|'); i++) rows.push(cells(lines[i]));
                add('table', from, { rows });
            } else {
                const body = [line.trim()];
                let level = 0;
                for (i++; i < lines.length && lines[i].trim(); i++) {
                    if ((match = setext.exec(lines[i]))) { level = match[1][0] === '=' ? 1 : 2; i++; break; }
                    if (starts(lines[i])) break;
                    body.push(lines[i].trim());
                }
                add(level ? 'heading' : 'paragraph', from, { ...(level && { level }), text: body.join(' ') });
            }
        }
        return out;
    }

    const parse = (text) => blocks(text.split(/\r?\n/), 1, 0);

    // Code first, then images, links, strong and emphasis. An underscore or star inside a word, or beside a space, is text.
    const marks = new RegExp([
        /(`+)([\s\S]*?[^`])\1(?!`)/,
        /!\[([^\]]*)\]\([^()\s]*(?:\([^()\s]*\))?[^()]*\)/,
        /\[((?:[^[\]]|\[[^[\]]*\])*)\]\(\s*([^()\s]*(?:\([^()\s]*\)[^()\s]*)*)[^()]*\)/,
        /\*\*(?=\S)([\s\S]*?\S)\*\*/,
        /(?<![\w*])\*(?=[^\s*])([^*]*[^\s*])\*(?![\w*])/,
        /(?<![\w_])_(?=[^\s_])([^_]*[^\s_])_(?![\w_])/,
    ].map((part) => part.source).join('|'), 'g');

    /** The tokens of one block's text: text, code, strong, em, and link (with `href` only for a web or mail address). */
    function inline(text, depth = 0) {
        const out = [];
        const push = (value) => {
            if (!value) return;
            if (out.at(-1)?.type === 'text') out.at(-1).text += value;
            else out.push({ type: 'text', text: value });
        };
        let at = 0;
        for (const match of text.matchAll(marks)) {
            push(text.slice(at, match.index));
            at = match.index + match[0].length;
            const [whole, ticks, code, alt, label, target, strong, star, under] = match;
            if (ticks) out.push({ type: 'code', text: code.trim() });
            else if (depth > 4) push(whole);
            else if (alt !== undefined) out.push({ type: 'text', text: alt });   // a picture is named, never fetched
            else if (label !== undefined) {
                out.push({ type: 'link', ...(/^(https?:|mailto:)/i.test(target) && { href: target }), children: inline(label, depth + 1) });
            } else if (strong !== undefined) out.push({ type: 'strong', children: inline(strong, depth + 1) });
            else out.push({ type: 'em', children: inline(star ?? under, depth + 1) });
        }
        push(text.slice(at));
        return out;
    }

    return { parse, inline };
});
