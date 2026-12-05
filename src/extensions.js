// Compile extension-1 data into qualified shell contributions. The viewer owns all rendering.
'use strict';

const viewLimits = Object.freeze({ rows: 100, chars: 32_768, edges: 400 });
const maxFields = 12;
const maxCellChars = 512;
const scalarFields = new Set(['id', 'number', 'kind', 'title', 'detail', 'source', 'state']);

const isRecord = (value) => value !== null && typeof value === 'object' && !Array.isArray(value);
const id = (value) => typeof value === 'string' && /^[a-z][a-z0-9-]{0,63}$/.test(value);
const label = (value) => typeof value === 'string' && value.trim().length > 0 && value.length <= 160;
const fields = (value, required, optional = []) => isRecord(value) && required.every((name) => Object.hasOwn(value, name)) &&
    Object.keys(value).every((name) => required.includes(name) || optional.includes(name));
const requireData = (condition, message) => { if (!condition) throw new Error('Canvas extension: ' + message); };

function fieldPath(value) {
    requireData(typeof value === 'string' && value.length <= 160, 'invalid view field.');
    const path = value.split('.');
    requireData(scalarFields.has(value) || (path[0] === 'data' && path.length >= 2 && path.length <= 5 &&
        path.slice(1).every((part) => /^[A-Za-z_][A-Za-z_0-9-]*$/.test(part))), 'invalid view field.');
    return path;
}

function compileGraphSpec({ contain, edges = [], badges = [], live }, badgeLimit) {
    requireData(contain === undefined || (fields(contain, ['link']) && label(contain.link)), 'invalid graph containment.');
    requireData(Array.isArray(edges) && edges.length <= maxFields, 'invalid graph edges.');
    const directions = new Map();
    for (const edge of edges) {
        requireData(fields(edge, ['link', 'direction']) && label(edge.link) &&
            ['source-first', 'target-first'].includes(edge.direction) && !directions.has(edge.link) &&
            edge.link !== contain?.link, 'invalid graph edge.');
        directions.set(edge.link, edge.direction);
    }
    requireData(Array.isArray(badges) && badges.length <= badgeLimit, 'invalid graph badges.');
    const marks = Array.from(badges, (badge) => {
        requireData(fields(badge, ['field', 'tone', 'when'], ['label']) && ['neutral', 'warn', 'ok'].includes(badge.tone) &&
            ['present', 'nonzero'].includes(badge.when) && (badge.label === undefined || label(badge.label)), 'invalid graph badge.');
        return { path: fieldPath(badge.field), label: badge.label, tone: badge.tone, when: badge.when };
    });
    requireData(live === undefined || (fields(live, ['key'], ['label']) && (live.label === undefined || label(live.label))), 'invalid graph live mark.');
    return { contain: contain?.link, edges: directions, badges: marks, live: live && { path: fieldPath(live.key), label: live.label ?? 'Live' } };
}

function compileViewSpec(view) {
    requireData(fields(view, ['schema', 'id', 'label', 'layer', 'renderer'], ['title', 'lines', 'columns', 'budget', 'contain', 'edges', 'badges', 'live']) &&
        view.schema === 'view-spec-1' && id(view.id) && label(view.label) && label(view.layer) && label(view.renderer), 'invalid view-spec-1.');
    const { title = 'title', lines = [], columns, budget = {} } = view;
    requireData(Array.isArray(lines) && lines.length < maxFields, 'invalid view lines.');
    requireData(fields(budget, [], ['rows', 'chars', 'edges']), 'invalid view budget.');
    const { rows = viewLimits.rows, chars = viewLimits.chars, edges = viewLimits.edges } = budget;
    requireData(Number.isSafeInteger(rows) && rows >= 1 && rows <= viewLimits.rows &&
        Number.isSafeInteger(chars) && chars >= 1 && chars <= viewLimits.chars &&
        Number.isSafeInteger(edges) && edges >= 0 && edges <= viewLimits.edges, 'invalid view budget.');

    const titlePath = fieldPath(title);
    let tableFields = [{ label: 'Item', path: titlePath }];
    if (columns !== undefined) {
        requireData(Array.isArray(columns) && columns.length > 0 && columns.length <= maxFields, 'invalid view columns.');
        tableFields = Array.from(columns, (column) => {
            requireData(fields(column, ['label', 'field']) && label(column.label), 'invalid view column.');
            return { label: column.label, path: fieldPath(column.field) };
        });
    }
    return {
        id: view.id, label: view.label, layer: view.layer, renderer: view.renderer,
        listFields: [titlePath, ...Array.from(lines, fieldPath)], tableFields, budget: { rows, chars, edges },
        graph: compileGraphSpec(view, maxFields - lines.length - 1),
    };
}

function readViewField(item, path) {
    let value = item;
    for (const part of path) {
        if (!isRecord(value) || !Object.hasOwn(value, part)) return undefined;
        value = value[part];
    }
    return typeof value === 'string' || typeof value === 'number' || typeof value === 'boolean' ? value : undefined;
}

function clipCell(text, limit) {
    if (text.length <= limit) return text;
    if (limit === 0) return '';
    let end = limit - 1;
    const last = text.charCodeAt(end - 1);
    if (last >= 0xd800 && last <= 0xdbff) --end;
    return text.slice(0, end) + '…';
}

// Renderers share the same bounded read. The array length accounts for omitted rows
// without inspecting them. Text limits count UTF-16 code units, including ellipses.
function projectViewRows(items, paths, budget, select = readViewField) {
    const rows = [];
    let remaining = budget.chars;
    let shortened = 0;
    const stop = Math.min(items.length, budget.rows);
    for (let index = 0; index < stop && remaining > 0; ++index) {
        const item = items[index];
        const cells = paths.map((path, field) => {
            const text = String(select(item, path, field) ?? '');
            const cell = clipCell(text, Math.min(maxCellChars, remaining));
            shortened += cell.length < text.length ? 1 : 0;
            remaining -= cell.length;
            return cell;
        });
        rows.push({ key: item.id, cells });
    }
    return { rows, total: items.length, shortened };
}

function compileCanvasExtensions(extensions) {
    const ids = new Set();
    const pages = new Map();
    const panels = [];
    let hasLiveMarks = false;

    requireData(Array.isArray(extensions), 'expected an array of extension-1 manifests.');
    for (const extension of extensions) {
        requireData(fields(extension, ['schema', 'id', 'views', 'pages', 'panels'])
            && extension.schema === 'extension-1' && id(extension.id)
            && [extension.views, extension.pages, extension.panels].every(Array.isArray), 'invalid extension-1 manifest.');
        requireData(!ids.has(extension.id), `duplicate extension "${extension.id}".`);
        ids.add(extension.id);
        const views = new Map();
        const panelIds = new Set();
        for (const spec of extension.views) {
            const view = compileViewSpec(spec);
            requireData(!views.has(view.id), `duplicate view "${extension.id}/${view.id}".`);
            views.set(view.id, view);
            hasLiveMarks ||= view.renderer === 'graph@1' && Boolean(view.graph.live);
        }
        for (const page of extension.pages) {
            requireData(fields(page, ['id', 'title', 'views']) && id(page.id) && label(page.title)
                && Array.isArray(page.views) && page.views.length > 0
                && new Set(page.views).size === page.views.length && page.views.every((key) => views.has(key)),
                `invalid page or undefined view in "${extension.id}".`);
            const key = `${extension.id}/${page.id}`;
            requireData(!pages.has(key), `duplicate page "${key}".`);
            pages.set(key, { title: page.title, views: page.views.map((key) => views.get(key)) });
        }
        for (const panel of extension.panels) {
            requireData(fields(panel, ['id', 'title', 'slot', 'view']) && id(panel.id) && label(panel.title)
                && ['nav', 'inspector'].includes(panel.slot) && views.has(panel.view),
                `invalid panel or undefined view in "${extension.id}".`);
            requireData(!panelIds.has(panel.id), `duplicate panel "${extension.id}/${panel.id}".`);
            panelIds.add(panel.id);
            panels.push({ key: `${extension.id}/${panel.id}`, title: panel.title, slot: panel.slot, view: views.get(panel.view) });
        }
    }
    return { pages, panels, hasLiveMarks };
}

const canvasExtensions = { compile: compileCanvasExtensions, compileViewSpec, projectViewRows, readViewField };
if (typeof module === 'object' && module.exports) module.exports = canvasExtensions;
else window.S0CanvasExtensions = canvasExtensions;
