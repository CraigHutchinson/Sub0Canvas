// Requirement traceability: needs against the rules that promise them and the files that cite them. Pure (text in, data out) and free of any project's names,
// so it can move to a shared library; a project supplies its files and settings (README.md beside this).

const REQUIREMENT_ROW = /^\| (R-[A-Z0-9]+-\d+[a-z]?) \|(.*)\|\s*$/;
const RULE_START = /^(?:\* |\| )\*\*([A-Z]\d+[a-z]?)\b/;
const MARK = /\[((?:[^[\]]|\[[^\]]*\])*)\]\s*\|?\s*$/;
const ID = /\bR-[A-Z0-9]+-\d+[a-z]?\b/g;

export const familyOf = (id) => id.slice(0, id.lastIndexOf('-'));

/** `{id, text}` for every table row of a requirements document that starts with an id. */
export const requirements = (markdown) => markdown.split('\n').flatMap((line) => {
    const row = REQUIREMENT_ROW.exec(line);
    return row ? [{ id: row[1], text: row[2].split('|')[0].trim() }] : [];
});

/** The numbered rules of a spec, each with its closing `[mark]` when it has one on its last line. */
export function rules(markdown) {
    const out = new Map();
    let open = null;
    for (const line of markdown.split('\n')) {
        const start = RULE_START.exec(line);
        if (start) out.set(open = start[1], '');
        else if (!line.startsWith('  ')) open = null;
        const mark = open && MARK.exec(line);
        if (mark) out.set(open, mark[1]);
    }
    return out;
}

/** `S1, S3 to S5` as the rule ids it names; a range counts through the rules the spec has, suffixed ones included. */
function expand(cell, known) {
    const order = [...known.keys()];
    const number = (id) => Number(id.slice(1).replace(/[a-z]$/, ''));
    return cell.split(',').map((part) => part.trim()).filter(Boolean).flatMap((part) => {
        const range = /^([A-Z]\d+[a-z]?) to ([A-Z]\d+[a-z]?)$/.exec(part);
        if (!range) return [part];
        const [, from, to] = range;
        const within = order.filter((id) => id[0] === from[0] && number(id) >= number(from) && number(id) <= number(to));
        return within.length ? within : [part];
    });
}

/** The rows of a spec's `## Requirements` table: `| requirement | rules | open |`. */
export function mapping(markdown) {
    const section = markdown.split(/^## (?:\d+\. )?Requirements$/m)[1];
    if (section === undefined) return [];
    const known = rules(markdown);
    return section.split(/^## /m)[0].split('\n').flatMap((line) => {
        const cells = line.split('|').slice(1, -1).map((c) => c.trim());
        return cells.length === 3 && /^R-/.test(cells[0]) ? [{ id: cells[0], rules: expand(cells[1], known), open: cells[2] }] : [];
    });
}

/**
 * The matrix and its faults.
 * @param {object} input `requirements` (markdown), `areas` ([{name, spec}]), `sources` ([{path, text}]), `covered` (families every need of which an area maps).
 */
export function trace({ requirements: catalogue, areas, sources = [], covered = [] }) {
    const faults = [];
    const needs = new Map();
    for (const need of requirements(catalogue)) {
        if (needs.has(need.id)) faults.push(`${need.id} is defined twice`);
        needs.set(need.id, { ...need, areas: [], cited: [] });
    }
    for (const { name, spec } of areas) {
        const known = rules(spec);
        for (const row of mapping(spec)) {
            const need = needs.get(row.id);
            if (!need) {
                faults.push(`${name} maps ${row.id}, which is not a requirement`);
                continue;
            }
            for (const rule of row.rules) if (!known.has(rule)) faults.push(`${name} maps ${row.id} to ${rule}, which its spec does not have`);
            if (!row.rules.length && !row.open) faults.push(`${name} maps ${row.id} to no rule and no open item`);
            need.areas.push({ area: name, rules: row.rules.map((rule) => ({ rule, mark: known.get(rule) ?? '' })), open: row.open });
        }
    }
    for (const { path, text } of sources)
        for (const id of new Set(text.match(ID) ?? [])) needs.get(id)?.cited.push(path);
    for (const need of needs.values())
        if (covered.includes(familyOf(need.id)) && !need.areas.length) faults.push(`${need.id} is in a covered family and no area maps it`);
    return { needs: [...needs.values()], faults };
}

/** The matrix as a Markdown table, one row a requirement that an area maps or a file cites. */
export function markdownMatrix({ needs }) {
    const rows = needs.filter((n) => n.areas.length || n.cited.length).map((n) => {
        const where = n.areas.map((a) => `${a.area} ${a.rules.map((r) => r.rule).join(', ')}${a.open ? ` (open: ${a.open})` : ''}`).join('; ');
        return `| ${n.id} | ${where} | ${[...n.cited].sort().join(', ')} |`;
    });
    return ['| requirement | rules | cited by |', '|---|---|---|', ...rows, ''].join('\n');
}
