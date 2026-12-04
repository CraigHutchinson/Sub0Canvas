import { foldBackActions, foldBackFileActions, isFileAction } from './fold-lab-actions.mjs';
import { combineSignatureRows, compactBlankRows } from './fold-lab-rows.mjs';
import { setupSavedViews } from './saved-views.mjs';
const byId = (id) => document.getElementById(id);
const controls = new Map();
let savedViews, capabilities, current, applied = [], selectedRange, selectedHeader, generation = 0;
const folderOf = (path) => path.slice(0, path.lastIndexOf('/') + 1);
const value = (name) => controls.get(name).value;
const status = (message) => { byId('status').textContent = message; };

function element(tag, text, className) {
    const node = document.createElement(tag);
    if (text !== undefined) node.textContent = text;
    if (className) node.className = className;
    return node;
}

function options(select, entries, selected) {
    select.replaceChildren(...entries.map(({ value, label, available }) => {
        const option = element('option', label);
        option.value = value;
        option.disabled = available === false;
        return option;
    }));
    if (entries.some((entry) => entry.value === selected)) select.value = selected;
}

function chooseFiles(path) {
    const folder = value('folder');
    const files = capabilities.files.filter((file) => folderOf(file) === folder);
    options(controls.get('file'), files.map((file) => ({ value: file, label: file.slice(folder.length) })), path);
}

function selectTarget(target, first, last, header) {
    controls.get('target').value = target;
    selectedRange = first === undefined ? undefined : { first, last };
    selectedHeader = header;
    for (const row of byId('rows').children) {
        const chosen = first !== undefined && Number(row.dataset.first) === first && Number(row.dataset.last) === last;
        row.classList.toggle('selected', chosen);
    }
}

function button(label, callback) {
    const node = element('button', label);
    node.type = 'button';
    node.addEventListener('click', callback);
    return node;
}

async function run(request, mode = value('mode')) {
    const response = await fetch('/fold-lab/run', {
        method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify({ ...request, mode }),
    });
    const result = await response.json();
    if (!response.ok) throw new Error(result.error);
    return result;
}

function contains(range, first, last = first) {
    return range && range.first <= first && last <= range.last;
}

function removeAction(index) {
    applied.splice(index, 1);
    refresh();
}

function foldBack(index) {
    applied = foldBackActions(applied, index, value('file'));
    refresh();
}

function foldBackFile() {
    const remaining = foldBackFileActions(applied, value('file'));
    if (remaining.length === applied.length) { status('The file already shows its summary.'); return; }
    applied = remaining;
    refresh();
}

function showStructure(result) {
    const pane = byId('file-structure');
    const structure = result.structure;
    pane.hidden = !structure;
    const list = byId('structure-scopes');
    list.replaceChildren();
    if (!structure) return;
    byId('structure-provider').textContent =
        [structure.provider || structure.language || 'Plain text', structure.partial ? 'Recovered outline' : ''].filter(Boolean).join(' · ');
    byId('file-unfold').onclick = () => {
        selectTarget(result.path);
        perform('unfold');
    };
    byId('file-fold-back').disabled = foldBackFileActions(applied, result.path).length === applied.length;
    byId('file-fold-back').onclick = foldBackFile;
    byId('file-one-line').onclick = () => {
        selectTarget(result.path);
        perform('one-line');
    };
    const branches = [];
    const labels = new Map([['#docstring', 'Module docstring'], ['#imports', 'Imports'], ['#includes', 'Includes'], ['#header', 'Header']]);
    for (const scope of structure.scopes) {
        const item = element('li');
        const title = labels.get(scope.name) ?? (scope.name || scope.kind);
        const target = button(title + ' · ' + (scope.first === scope.last ? scope.first : scope.first + '–' + scope.last), () => {
            selectTarget(scope.target, scope.first, scope.last);
            perform('unfold');
        });
        target.title = scope.kind + ' · ' + scope.target;
        const children = element('ul');
        const summarize = button('One line', () => summarizeScope(scope));
        summarize.setAttribute('aria-label', 'One-line summary for ' + title);
        item.append(target, summarize, children);
        (branches[scope.parent] ?? list).append(item);
        branches.push(children);
    }
}

function summarizeScope(scope) {
    selectTarget(scope.target, scope.first, scope.last, scope.nameLine);
    perform('one-line');
}

function show(result) {
    const activeLine = document.activeElement.closest('#rows .row')?.dataset.first;
    const scopes = result.structure?.scopes ?? [];
    const scopeByTarget = new Map(scopes.map((scope) => [scope.target, scope]));
    const scopeByLine = new Map(scopes.filter((scope) => scope.last > scope.first).map((scope) => [scope.nameLine, scope]));
    const displayed = compactBlankRows(combineSignatureRows(result.rows, scopes));
    showStructure(result);
    const openedAt = new Map();
    for (const [index, entry] of applied.entries()) {
        if (entry.action.kind === 'summary') continue;
        const inSection = (row) => row.kind === 'source' && (isFileAction(entry, result.path) || contains(entry.range, row.line));
        const source = result.rows.find((row) => inSection(row) && row.text.trim()) ?? result.rows.find(inSection);
        const header = source && displayed.find(({ row }) => row.kind === 'source' && row.line === entry.header);
        const anchor = header ?? (source && displayed.find(({ first, last }) => first <= source.line && source.line <= last));
        if (!anchor) continue;
        if (!openedAt.has(anchor)) openedAt.set(anchor, []);
        openedAt.get(anchor).push(index);
    }
    const rows = displayed.map((display) => {
        const { row } = display;
        const line = element('div', undefined, 'row ' + row.kind);
        if (row.kind === 'notice') {
            line.append(element('span'), element('code', row.text));
            return line;
        }
        const first = row.first ?? row.line;
        const last = row.last ?? first;
        const rangeTarget = first + '-' + last;
        line.dataset.first = first;
        line.dataset.last = last;
        const lineLabel = first === last ? String(first) : first + '–' + last;
        const wholeFile = row.target === result.path && first === 1 && last === result.structure?.lines;
        const scoped = row.target && (wholeFile || row.target !== result.path);
        const select = () => wholeFile ? selectTarget(result.path) :
            selectTarget(scoped ? row.target : rangeTarget, first, last, row.displayFirst);
        const displayLabel = row.signature ? display.first + '–' + last :
            row.kind === 'source' && display.first !== display.last ? display.first + '–' + display.last : lineLabel;
        const gutter = button(displayLabel, select);
        gutter.className = 'gutter';
        gutter.setAttribute('aria-label', 'Select ' + (row.kind === 'fold' ? 'lines ' : 'line ') + lineLabel);
        if (display.first !== (row.displayFirst ?? first) || display.last !== last) {
            gutter.title = 'Includes adjacent blank source lines';
        }
        const actions = element('div', undefined, 'row-actions');
        if (row.kind === 'fold') {
            const name = wholeFile ? 'file' : scoped ? scopeByTarget.get(row.target)?.name || row.target : 'lines ' + lineLabel;
            const unfold = button('Unfold', () => { select(); perform('unfold'); });
            unfold.setAttribute('aria-label', 'Unfold ' + name);
            actions.append(unfold);
            if (scoped) {
                const full = button('Full unfold', () => { select(); perform('full-unfold'); });
                full.setAttribute('aria-label', 'Full unfold ' + name);
                actions.append(full);
            }
        }
        if (openedAt.has(display)) {
            line.classList.add('opened');
            for (const index of openedAt.get(display)) {
                const { range } = applied[index];
                const label = isFileAction(applied[index], result.path) ? 'file' : range.first === range.last ? 'line ' + range.first :
                    'lines ' + range.first + '–' + range.last;
                const fold = button('Fold back', () => foldBack(index));
                fold.setAttribute('aria-label', 'Fold back ' + label);
                actions.append(fold);
            }
        } else if (row.kind === 'source') {
            const index = applied.findLastIndex((entry) => entry.action.kind !== 'summary' &&
                (isFileAction(entry, result.path) || contains(entry.range, first)));
            if (index >= 0) actions.append(button('Fold back', () => foldBack(index)));
        }
        const scope = row.kind === 'source' ? scopeByLine.get(row.line) : scopeByTarget.get(row.target);
        if (scope && (row.kind === 'source' || row.level !== 'line')) {
            const summarize = button('One line', () => summarizeScope(scope));
            summarize.setAttribute('aria-label', 'One-line summary for ' + (scope.name || scope.kind));
            actions.append(summarize);
            if (row.kind === 'source') line.classList.add('scope-heading');
        }
        const text = row.signature ?? (row.role === 'file-content' ? 'File content' : row.text);
        line.append(gutter, element('code', text), actions);
        return line;
    });
    byId('rows').replaceChildren(...rows);
    const focused = displayed.findIndex((display) => openedAt.get(display)?.some((index) =>
        applied[index].range?.first === Number(activeLine)));
    const fallback = focused >= 0 ? focused : displayed.findIndex((display) => contains(display, Number(activeLine)));
    rows[fallback]?.querySelector('.gutter').focus({ preventScroll: true });
    byId('applied').replaceChildren(...applied.map(({ action }, index) => {
        const item = element('li', ({ detail: 'Unfold', expand: 'Full unfold', summary: 'Summary' })[action.kind] + ' · ' + (action.target || 'whole file') +
            (action.level ? ' · ' + action.level : '') + ' ');
        item.append(button('Remove', () => removeAction(index)));
        return item;
    }));
    if (!applied.length) byId('applied').append(element('li', 'None'));
    if (selectedRange) selectTarget(value('target'), selectedRange.first, selectedRange.last, selectedHeader);
    return displayed.length;
}

async function refresh() {
    const ticket = ++generation;
    current = undefined;
    const path = value('file');
    if (byId('file-title').textContent !== path) {
        byId('rows').replaceChildren();
        byId('file-structure').hidden = true;
    }
    byId('file-title').textContent = path;
    if (!value('mode')) {
        status('Build the CLI or configure the Python SDK to run the lab.');
        return;
    }
    status('Rendering…');
    const budget = controls.get('budget');
    const threshold = controls.get('autoExpandBodyLines');
    try {
        if (!budget.value || !budget.validity.valid) throw new Error('Enter a whole-file budget from 0 to 1048576 bytes.');
        if (!threshold.value || !threshold.validity.valid) throw new Error('Enter a nonnegative short-body line limit.');
        const request = { path, structure: true, level: value('level'), budget: budget.valueAsNumber,
            autoExpandBodyLines: threshold.valueAsNumber, requests: applied.map((entry) => entry.action) };
        const result = savedViews?.active ? await savedViews.project(request) : await run(request);
        if (ticket !== generation) return;
        current = result;
        const rowCount = show(result);
        const counts = result.rows.filter((row) => row.kind === 'fold').length;
        status(rowCount + (rowCount === 1 ? ' row · ' : ' rows · ') + counts + (counts === 1 ? ' folded span' : ' folded spans'));
    } catch (error) {
        if (ticket !== generation) return;
        byId('rows').replaceChildren();
        byId('file-structure').hidden = true;
        status(error.message);
    }
}

function rangeFor(target) {
    if (target === current?.path && current.structure?.lines) return { first: 1, last: current.structure.lines };
    const match = /^(\d+)-(\d+)$/.exec(target);
    if (match) return { first: Number(match[1]), last: Number(match[2]) };
    const scopes = current?.structure?.scopes ?? [];
    const exact = scopes.find((scope) => scope.target === target);
    const named = scopes.filter((scope) => scope.name === target);
    const row = exact ?? (named.length === 1 ? named[0] : undefined) ??
        current?.rows.find((row) => row.kind === 'fold' && row.target === target);
    return row ? { first: row.first, last: row.last } : undefined;
}

async function perform(id) {
    const spec = capabilities.actions.find((action) => action.id === id);
    const target = value('target').trim();
    if (spec.kind) {
        if (spec.target === 'selection' && !target) { status('Select a line or enter a target.'); return; }
        if (applied.length >= 64) { status('Remove an applied action before adding another.'); return; }
        const action = { kind: spec.kind, target: spec.target === 'file' ? '' : target };
        if (spec.levelControl) action.level = value(spec.levelControl);
        if (spec.level) action.level = spec.level;
        applied.push({ action, range: action.target ? rangeFor(action.target) ?? selectedRange : undefined, header: selectedHeader });
    } else if (id === 'refold') {
        const range = selectedRange ?? rangeFor(target);
        const path = value('file');
        if (!target || target === path) { foldBackFile(); return; }
        const index = applied.findLastIndex((entry) => entry.action.kind !== 'summary' &&
            (entry.action.target === target ||
            (range && (isFileAction(entry, path) || contains(entry.range, range.first, range.last)))));
        if (index < 0) { status('This target has no applied action to undo.'); return; }
        foldBack(index);
        return;
    } else if (id === 'reset') {
        applied = [];
        controls.get('level').value = capabilities.controls.find((control) => control.key === 'level').initial;
        for (const key of ['budget', 'autoExpandBodyLines'])
            controls.get(key).value = capabilities.controls.find((control) => control.key === key).initial;
        selectTarget('');
    } else if (id === 'copy') {
        if (!current) return;
        try { await navigator.clipboard.writeText(current.rendered); status('Canvas copied.'); }
        catch (error) { status(error.message); }
        return;
    } else if (id === 'check') {
        await runChecks();
        return;
    }
    await refresh();
}

async function runChecks() {
    const trigger = byId('action-check');
    const results = byId('results');
    const heading = byId('check-status');
    const modes = capabilities.choices.modes.filter((mode) => mode.available);
    const selected = modes.find((mode) => mode.value === value('mode'));
    const comparison = modes.filter((mode) => mode !== selected);
    trigger.disabled = true;
    byId('checks').hidden = false;
    byId('checks').open = true;
    results.replaceChildren();
    heading.textContent = 'Running checks…';
    let passed = 0;
    for (const { label, request, expect } of capabilities.scenarios) {
        try {
            if (!selected) throw new Error('No API mode available');
            const result = await run(request, selected.value);
            const match = result.rows.some((row) => row.kind === expect.kind &&
                (expect.line === undefined || row.line === expect.line) && row.text.includes(expect.contains));
            if (!match) throw new Error('Expected ' + expect.kind + ' row containing ' + expect.contains);
            for (const mode of comparison) {
                const other = await run(request, mode.value);
                if (JSON.stringify(result) !== JSON.stringify(other)) throw new Error(mode.label + ' returned a different view');
            }
            passed++;
            results.append(element('li', 'Pass · ' + label));
        } catch (error) {
            results.append(element('li', 'Fail · ' + label + ' · ' + error.message));
        }
    }
    heading.textContent = passed + '/' + capabilities.scenarios.length + ' passed · ' +
        (modes.map((mode) => mode.label).join(' + ') || 'no API mode');
    trigger.disabled = false;
}

function setup() {
    byId('project').textContent = capabilities.project;
    for (const spec of capabilities.controls) {
        const select = ['select', 'folder', 'file'].includes(spec.type);
        const control = element(select ? 'select' : 'input');
        control.id = 'control-' + spec.key;
        controls.set(spec.key, control);
        const label = element('label', spec.label);
        label.htmlFor = control.id;
        byId('controls').append(label, control);
        if (spec.type === 'select') {
            const choices = capabilities.choices[spec.choices];
            const initial = choices.find((choice) => choice.value === spec.initial && choice.available !== false) ??
                choices.find((choice) => choice.available !== false);
            options(control, choices, initial?.value);
            if (!initial) control.selectedIndex = -1;
        } else if (!select) {
            control.type = spec.type;
            if (spec.initial !== undefined) control.value = spec.initial;
            if (spec.min !== undefined) control.min = spec.min;
            if (spec.max !== undefined) {
                if (spec.type === 'text') control.maxLength = spec.max;
                else control.max = spec.max;
            }
            if (spec.placeholder) control.placeholder = spec.placeholder;
        }
    }
    const folders = [...new Set(capabilities.files.map(folderOf))];
    options(controls.get('folder'), folders.map((folder) => ({ value: folder, label: folder || 'Project root' })),
        folderOf(capabilities.initialFile));
    chooseFiles(capabilities.initialFile);
    const changeFile = () => { applied = []; selectTarget(''); refresh(); };
    controls.get('folder').addEventListener('change', () => { chooseFiles(); changeFile(); });
    controls.get('file').addEventListener('change', changeFile);
    for (const key of ['mode', 'level', 'budget', 'autoExpandBodyLines']) controls.get(key).addEventListener('change', refresh);
    const target = controls.get('target');
    target.addEventListener('input', () => { selectTarget(target.value); });
    target.addEventListener('keydown', (event) => { if (event.key === 'Enter') perform('unfold'); });
    for (const action of capabilities.actions) {
        const trigger = button(action.label, () => perform(action.id));
        trigger.id = 'action-' + action.id;
        byId('actions').append(trigger);
    }
}

try {
    const response = await fetch('/fold-lab/capabilities');
    if (!response.ok) throw new Error('Start the local Canvas server to load the folding lab.');
    capabilities = await response.json();
    setup();
    savedViews = setupSavedViews({ mode: () => value('mode'), refresh, selectFile(path) {
        controls.get('folder').value = folderOf(path);
        chooseFiles(path);
        applied = [];
        selectTarget('');
    } });
    await refresh();
} catch (error) {
    status(error.message);
}
