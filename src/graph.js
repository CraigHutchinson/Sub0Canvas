// Compound dependency layout over a bounded window of layer items. Geometry uses only keys and links.
'use strict';

const graphPadding = 16;
const nodeWidth = 224;
const columnGap = 44;
const rowGap = 14;
const root = -1;

// A malformed containment loop cannot contain any of its own members.
function cutContainmentCycles(parents) {
    const visited = new Set();
    let removed = 0;
    for (let index = 0; index < parents.length; ++index) {
        const path = new Set();
        for (let at = index; at !== root && !visited.has(at); at = parents[at]) {
            if (path.has(at)) {
                let member = at;
                do {
                    const next = parents[member];
                    parents[member] = root;
                    member = next;
                    ++removed;
                } while (member !== at);
                break;
            }
            path.add(at);
        }
        for (const member of path) visited.add(member);
    }
    return removed;
}

function layoutGraph(items, spec, budget, headerHeight) {
    const shown = items.slice(0, budget.rows);
    const byKey = new Map();
    shown.forEach((item, index) => byKey.set(item.id, byKey.has(item.id) ? root : index));
    const parentChoices = shown.map(() => new Set());
    const dependencies = [];
    let outside = 0, limited = 0, examined = 0;
    shown.forEach((item, index) => {
        if (!spec.contain && !spec.edges.size) return;
        const links = Array.isArray(item.links) ? item.links : [];
        const take = Math.min(links.length, budget.edges - examined);
        examined += take;
        limited += links.length - take;
        for (let i = 0; i < take; ++i) {
            const link = links[i];
            if (link === null || typeof link !== 'object') continue;  // Not a link record.
            const { kind, key } = link;  // One read of each, so the scan budget counts exactly.
            if (typeof kind !== 'string' || typeof key !== 'string') continue;
            const contains = kind === spec.contain;
            const direction = spec.edges.get(kind);
            if (!contains && direction === undefined) continue;
            const target = byKey.get(key);
            if (target === undefined || target === root) {
                ++outside;
                continue;
            }
            if (contains) parentChoices[index].add(target);
            if (direction !== undefined) dependencies.push(direction === 'target-first' ? [target, index] : [index, target]);
        }
    });

    let invalid = 0;
    const parents = parentChoices.map((choices) => {
        if (choices.size === 1) return choices.values().next().value;
        invalid += choices.size;
        return root;
    });
    invalid += cutContainmentCycles(parents);
    const children = new Map([[root, []]]);
    parents.forEach((parent, index) => {
        if (!children.has(parent)) children.set(parent, []);
        children.get(parent).push(index);
    });
    const paths = parents.map((parent, index) => {
        const path = [index];
        for (let at = parent; at !== root; at = parents[at]) path.push(at);
        return path.reverse();
    });
    const edgesBySource = shown.map(() => new Map());
    for (const [from, to] of dependencies) {
        const a = paths[from], b = paths[to];
        let depth = 0;
        while (depth < a.length && depth < b.length && a[depth] === b[depth]) ++depth;
        if (depth === a.length || depth === b.length) {
            ++invalid;  // An edge to an ancestor or descendant cannot order two peers.
            continue;
        }
        const targets = edgesBySource[a[depth]];
        targets.set(b[depth], (targets.get(b[depth]) || 0) + 1);
    }

    let cyclic = 0;
    const measure = (units) => {
        const { rank, cycles } = layerRanks(units, edgesBySource);
        cyclic += cycles;
        const columns = [];
        for (const index of units) {
            const nested = children.has(index) ? measure(children.get(index)) : null;
            const width = nested ? Math.max(nodeWidth, nested.width + 2 * graphPadding) : nodeWidth;
            const height = headerHeight + (nested ? nested.height + 2 * graphPadding : 0);
            const column = columns[rank(index)] ??= { units: [], width: 0, height: 0 };
            column.height += height + (column.units.length ? rowGap : 0);
            column.width = Math.max(column.width, width);
            column.units.push({ index, nested, width, height });
        }
        orderColumns(columns, units, edgesBySource);
        return {
            columns,
            width: columns.reduce((total, column) => total + column.width + columnGap, -columnGap),
            height: Math.max(0, ...columns.map((column) => column.height)),
        };
    };
    const layout = measure(children.get(root));
    const nodes = [];
    const place = (scope, left, top) => {
        let x = left;
        for (const column of scope.columns) {
            let y = top + Math.floor((scope.height - column.height) / 2);
            for (const { index, nested, width, height } of column.units) {
                const item = shown[index];
                nodes[index] = {
                    item, x, y, width, height, group: Boolean(nested), depth: paths[index].length,
                    parent: parents[index] === root ? undefined : shown[parents[index]].id,
                    key: byKey.get(item.id) === root ? index : item.id,
                };
                if (nested) place(nested, x + graphPadding, y + headerHeight + graphPadding);
                y += height + rowGap;
            }
            x += column.width + columnGap;
        }
    };
    place(layout, graphPadding, graphPadding);
    const edges = edgesBySource.flatMap((targets, from) => [...targets].map(([to, count]) => ({ from, to, count })));
    return {
        nodes, edges, width: Math.max(0, layout.width) + 2 * graphPadding + columnGap,
        height: layout.height + 2 * graphPadding,
        outside, limited, invalid, cyclic,
    };
}

// Order peers by the mean position of their neighbours in each traversal direction.
// Source order breaks ties, and nodes with no neighbours keep their current score.
function orderColumns(columns, units, edges) {
    if (columns.length < 2) return;
    const incoming = new Map(units.map((unit) => [unit, []]));
    const positions = new Map(), ranks = new Map();
    const place = (column) => column.units.forEach((unit, index) =>
        positions.set(unit.index, index / Math.max(1, column.units.length - 1)));
    columns.forEach((column, rank) => {
        place(column);
        column.units.forEach((unit) => ranks.set(unit.index, rank));
    });
    for (const unit of units)
        for (const next of edges[unit].keys()) if (ranks.get(next) !== ranks.get(unit)) incoming.get(next).push(unit);

    const sweep = (ordered, neighbours) => {
        for (const column of ordered) {
            const scores = new Map(column.units.map(({ index }) => {
                const adjacent = neighbours(index);
                const mean = adjacent.length ? adjacent.reduce((total, other) => total + positions.get(other), 0) / adjacent.length
                    : positions.get(index);
                return [index, mean];
            }));
            column.units.sort((a, b) => scores.get(a.index) - scores.get(b.index) || a.index - b.index);
            place(column);
        }
    };
    sweep(columns, (unit) => incoming.get(unit));
    sweep(columns.slice().reverse(), (unit) => [...edges[unit].keys()].filter((next) => ranks.get(next) !== ranks.get(unit)));
}

// Tarjan's components keep cyclic peers on one rank. Longest path through the
// resulting acyclic graph assigns a column while preserving dependency direction.
function layerRanks(units, edges) {
    const active = new Set(), stack = [], discovered = new Map(), component = new Map();
    const ranks = [];
    let clock = 0, cycles = 0;
    const visit = (unit) => {
        let low = ++clock;
        discovered.set(unit, low);
        active.add(unit);
        stack.push(unit);
        for (const next of edges[unit].keys()) {
            if (!discovered.has(next)) low = Math.min(low, visit(next));
            else if (active.has(next)) low = Math.min(low, discovered.get(next));
        }
        if (low === discovered.get(unit)) {
            let member;
            const index = ranks.length;
            let count = 0;
            do {
                member = stack.pop();
                active.delete(member);
                component.set(member, index);
                ++count;
            } while (member !== unit);
            if (count > 1) ++cycles;
            ranks.push(0);
        }
        return low;
    };
    for (const unit of units) if (!discovered.has(unit)) visit(unit);
    const outgoing = ranks.map(() => new Set());
    for (const unit of units) {
        const source = component.get(unit);
        for (const next of edges[unit].keys()) {
            const target = component.get(next);
            if (target !== source) outgoing[source].add(target);
        }
    }
    for (let source = ranks.length - 1; source >= 0; --source)
        for (const target of outgoing[source]) ranks[target] = Math.max(ranks[target], ranks[source] + 1);
    return { rank: (unit) => ranks[component.get(unit)], cycles };
}

if (typeof module === 'object' && module.exports) module.exports = { layoutGraph };
else window.S0CanvasGraph = { layoutGraph };
