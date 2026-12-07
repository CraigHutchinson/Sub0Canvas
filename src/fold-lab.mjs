import './block-reference.js';
import { compactFoldRequests, foldActionInput, foldBackActions, foldBackFileActions, foldTerminalCommand, isFileAction, levelDrag } from './fold-lab-actions.mjs';
import { combineSignatureRows, compactBlankRows } from './fold-lab-rows.mjs';
import { setupSavedViews } from './saved-views.mjs';
const byId = (id) => document.getElementById(id);
const controls = new Map();
let savedViews, capabilities, current, inspectRequest, applied = [], selectedRange, selectedLevel, generation = 0;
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

const fileActions = new Map();
let nextActionOrder = 1;

function selectFile(path) {
    controls.get('folder').value = folderOf(path);
    chooseFiles(path);
    applied = savedViews?.active ? fileActions.get(path) ?? [] : [];
    selectTarget('');
}

function selectTarget(target, first, last, level) {
    controls.get('target').value = target;
    selectedRange = first === undefined ? undefined : { first, last };
    selectedLevel = level;
    updateLevelStrip();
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
        [structure.provider || structure.language || 'Plain text', structure.partial ? 'Recovered outline' : '',
            structure.support === 'legacy' ? 'legacy outliner' : structure.support === 'none' ? 'no outliner' : ''].filter(Boolean).join(' · ');
    byId('file-select').onclick = () => selectTarget(result.path, undefined, undefined, structure.level);
    byId('file-fold-back').disabled = foldBackFileActions(applied, result.path).length === applied.length;
    byId('file-fold-back').onclick = foldBackFile;
    const branches = [];
    const labels = new Map([['#docstring', 'Module docstring'], ['#imports', 'Imports'], ['#includes', 'Includes'], ['#header', 'Header']]);
    for (const scope of structure.scopes) {
        const item = element('li');
        const title = labels.get(scope.name) ?? (scope.name || scope.kind);
        const target = button(title + ' · ' + (scope.first === scope.last ? scope.first : scope.first + '–' + scope.last), () => {
            selectTarget(scope.target, scope.first, scope.last, scope.nameLine, scope.level);
        });
        target.title = scope.kind + ' · ' + scope.target;
        target.oncontextmenu = (event) => referenceMenu(event, result.path, scope);
        const children = element('ul');
        item.append(target, children);
        (branches[scope.parent] ?? list).append(item);
        branches.push(children);
    }
}

const rangePattern = /^\d+-\d+$/;

/** The context menu of a block or line range of the open file; the lab reads working files, so a reference names no revision. */
function referenceMenu(event, path, { target, first, last }) {
    if (String(window.getSelection())) return;
    const { reference, menu, copy } = globalThis.S0BlockRef;
    menu(event, [{ label: 'Copy block reference', run: () => copy(reference(path, target, first, last)) }]);
}

function addAction(action) {
    if (applied.length >= 64) { status('Remove an applied action before adding another.'); return; }
    applied.push({ action, order: nextActionOrder++, range: action.target ? rangeFor(action.target) ?? selectedRange : undefined,
        parents: parentTargets(action.target) });
    refresh();
}

function changeLevel(level) {
    const target = value('target').trim() || value('file');
    if (rangePattern.test(target)) { status('Select a named scope to change its level.'); return; }
    addAction({ kind: 'setFoldLevel', target, level, scope: value('apply') });
}

function revealRange() {
    const target = value('target').trim();
    if (rangePattern.test(target)) addAction({ kind: 'revealSourceRange', target });
}

function updateLevelStrip() {
    const target = value('target').trim();
    const range = rangePattern.test(target);
    byId('reveal-range').hidden = !range;
    const level = selectedLevel ?? (!target || target === value('file') ? current?.structure?.level : undefined);
    for (const child of byId('summary-levels').children) {
        child.disabled = range;
        if (child.dataset.level) child.setAttribute('aria-pressed', String(child.dataset.level === level));
    }
}

function enableLevelDrag(strip) {
    let drag, suppressClick;
    const levels = capabilities.choices.levels, scopes = capabilities.choices.apply;
    strip.addEventListener('pointerdown', (event) => {
        const choice = event.target.closest('button[data-level]');
        if (!choice || choice.disabled || event.button !== 0 || drag) return;
        suppressClick = undefined;
        drag = { choice, pointer: event.pointerId, x: event.clientX, y: event.clientY,
            level: levels.findIndex((entry) => entry.value === choice.dataset.level),
            apply: scopes.findIndex((entry) => entry.value === value('apply')), previous: byId('status').textContent };
        choice.setPointerCapture(event.pointerId);
    });
    strip.addEventListener('pointermove', (event) => {
        if (!drag || event.pointerId !== drag.pointer) return;
        const preview = levelDrag(drag.level, drag.apply, event.clientX - drag.x, event.clientY - drag.y, levels.length, scopes.length);
        if (preview) drag.moved = true;
        if (!drag.moved) return;
        drag.preview = preview ?? { level: drag.level, apply: drag.apply };
        for (const chip of strip.querySelectorAll('[data-level]'))
            chip.classList.toggle('preview', chip.dataset.level === levels[drag.preview.level].value);
        status('Preview · ' + levels[drag.preview.level].label + ' · ' + scopes[drag.preview.apply].label);
    });
    const finish = (event) => {
        if (!drag || event.pointerId !== drag.pointer) return;
        const previous = drag;
        drag = undefined;
        for (const chip of strip.querySelectorAll('.preview')) chip.classList.remove('preview');
        if (!previous.moved) return;
        if (event.type === 'pointercancel') { status(previous.previous); return; }
        suppressClick = previous.choice;
        controls.get('apply').value = scopes[previous.preview.apply].value;
        changeLevel(levels[previous.preview.level].value);
    };
    strip.addEventListener('pointerup', finish);
    strip.addEventListener('pointercancel', finish);
    strip.addEventListener('click', (event) => {
        if (suppressClick !== event.target || event.detail === 0) return;
        suppressClick = undefined;
        event.stopImmediatePropagation();
    }, true);
}

function levelStrip() {
    const strip = byId('summary-levels');
    for (const level of capabilities.choices.levels) {
        const choice = button(level.short, () => changeLevel(level.value));
        choice.title = level.label;
        choice.dataset.level = level.value;
        choice.setAttribute('aria-label', level.label);
        strip.append(choice);
    }
    byId('reveal-range').onclick = revealRange;
    enableLevelDrag(strip);
    updateLevelStrip();
}

function addLevelPicker(actions, select, level, name) {
    const choices = element('select');
    choices.setAttribute('aria-label', 'Summary level for ' + name);
    options(choices, capabilities.choices.levels.map((entry) => ({ value: entry.value, label: entry.short })), level);
    choices.addEventListener('change', () => { select(); changeLevel(choices.value); });
    choices.className = 'level-picker';
    actions.append(choices);
}

function show(result, invocation) {
    const activeLine = document.activeElement.closest('#rows .row')?.dataset.first;
    const scopes = result.structure?.scopes ?? [];
    const scopeByTarget = new Map(scopes.map((scope) => [scope.target, scope]));
    const scopeByLine = new Map(scopes.filter((scope) => scope.last > scope.first).map((scope) => [scope.nameLine, scope]));
    const displayed = compactBlankRows(combineSignatureRows(result.rows, scopes));
    showStructure(result);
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
        const select = () => wholeFile ? selectTarget(result.path, undefined, undefined, row.level) :
            selectTarget(scoped ? row.target : rangeTarget, first, last, row.level);
        const displayLabel = row.signature ? display.first + '–' + last :
            row.kind === 'source' && display.first !== display.last ? display.first + '–' + display.last : lineLabel;
        const gutter = button(displayLabel, select);
        gutter.className = 'gutter';
        gutter.setAttribute('aria-label', 'Select ' + (row.kind === 'fold' ? 'lines ' : 'line ') + lineLabel);
        if (display.first !== (row.displayFirst ?? first) || display.last !== last) {
            gutter.title = 'Includes adjacent blank source lines';
        }
        const actions = element('div', undefined, 'row-actions');
        const scope = row.kind === 'source' ? scopeByLine.get(row.line) : scopeByTarget.get(row.target);
        if (wholeFile || (scope && !rangePattern.test(scope.target))) {
            const name = wholeFile ? 'file' : scope.name || scope.kind;
            const level = wholeFile ? result.structure.level : scope.level ?? row.level;
            const selectScope = wholeFile ? select : () => selectTarget(scope.target, scope.first, scope.last, level);
            addLevelPicker(actions, selectScope, level, name);
            if (row.kind === 'source') line.classList.add('scope-heading');
        } else if (row.kind === 'fold') {
            const reveal = button('Reveal', () => { selectTarget(rangeTarget, first, last); revealRange(); });
            reveal.setAttribute('aria-label', 'Reveal lines ' + lineLabel);
            actions.append(reveal);
        }
        const text = row.signature ?? (row.role === 'file-content' ? 'File content' : row.text);
        line.append(gutter, element('code', text), actions);
        // The scope the row names, else the innermost one that holds it, else its own lines.
        const holder = scope ?? scopes.findLast((candidate) => candidate.first <= first && candidate.last >= last) ?? { target: rangeTarget, first, last };
        line.oncontextmenu = (event) => referenceMenu(event, result.path, holder);
        return line;
    });
    byId('rows').replaceChildren(...rows);
    const focused = displayed.findIndex((display) => contains(display, Number(activeLine)));
    rows[focused]?.querySelector('.gutter').focus({ preventScroll: true });
    byId('applied').replaceChildren(...applied.map(({ action, order }, index) => {
        const scope = capabilities.choices.apply.find(({ value }) => value === action.scope)?.label;
        const label = action.kind === 'setFoldLevel' ?
            ['Set fold level', action.target, action.level, scope] : ['Reveal source range', action.target];
        const item = element('li', label.join(' · ') + ' ');
        const command = element('details', undefined, 'action-command');
        command.append(element('summary', 'Command'));
        command.addEventListener('toggle', () => {
            if (!command.open || command.childElementCount > 1) return;
            const { otherActions, requestOrders, ...base } = invocation.request;
            const request = { ...base, requests: [foldActionInput(result.path, action)], ...(requestOrders && { requestOrders: [order] }) };
            if (request.text !== undefined) command.append(element('pre', foldTerminalCommand(request)));
            const input = element('pre', JSON.stringify(request, null, 2));
            input.tabIndex = 0;
            command.append(element('p', invocation.command), input);
        });
        item.append(button('Remove', () => removeAction(index)), command);
        return item;
    }));
    if (!applied.length) byId('applied').append(element('li', 'None'));
    const target = value('target');
    const level = !target || target === result.path ? result.structure?.level :
        scopeByTarget.get(target)?.level ?? result.rows.find((row) => row.kind === 'fold' && row.target === target)?.level;
    selectTarget(target, selectedRange?.first, selectedRange?.last, level);
    return displayed.length;
}

function showWorkspace(documents, activePath) {
    const before = byId('workspace-before');
    const after = byId('workspace-after');
    const currentFile = byId('workspace-current');
    before.replaceChildren();
    after.replaceChildren();
    currentFile.hidden = !documents?.some(({ path }) => path === activePath);
    currentFile.textContent = activePath;
    let container = before;
    for (const document of documents ?? []) {
        if (document.path === activePath) {
            container = after;
            continue;
        }
        const section = element('section', undefined, 'workspace-file');
        const header = element('h3');
        header.append(button(document.path, () => {
            selectFile(document.path);
            refresh();
        }));
        const preview = element('pre', document.rendered);
        preview.tabIndex = 0;
        section.append(header, preview);
        container.append(section);
    }
}

function withFoldRequests(request, requests, ranks) {
    const { requests: previous, requestOrders: previousOrders, ...base } = request;
    return requests.length ? { ...base, requests: requests.map((action) => foldActionInput(base.path, action)),
        ...(ranks && { requestOrders: requests.map((action) => ranks.get(action)) }) } : base;
}

async function refresh() {
    const ticket = ++generation;
    current = undefined;
    inspectRequest = undefined;
    byId('terminal-command').textContent = '';
    byId('terminal-replay').hidden = true;
    byId('raw-command').textContent = '';
    byId('raw-request').textContent = '';
    byId('raw-canvas-text').textContent = '';
    showWorkspace(undefined, '');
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
        if (!budget.value || !budget.validity.valid) throw new Error('Enter a view budget from 0 to 1048576 bytes.');
        if (!threshold.value || !threshold.validity.valid) throw new Error('Enter a nonnegative short-body line limit.');
        const actions = applied.map((entry) => entry.action);
        const projected = savedViews?.active;
        const request = { path, budget: budget.valueAsNumber, textFormat: 'ranges', lineNumbers: byId('line-numbers').value };
        if (!projected) Object.assign(request, { structure: true, level: value('level') });
        else {
            if (applied.length) fileActions.set(path, applied);
            else fileActions.delete(path);
            const otherActions = [...fileActions].filter(([other]) => other !== path).map(([other, entries]) => ({
                path: other, requests: entries.map(({ action }) => foldActionInput(other, action)),
                requestOrders: entries.map(({ order }) => order),
            }));
            if (otherActions.length) request.otherActions = otherActions;
        }
        const ranks = projected ? new Map(applied.map(({ action, order }) => [action, order])) : undefined;
        if (threshold.valueAsNumber) request.autoExpandBodyLines = threshold.valueAsNumber;
        const mode = value('mode');
        const input = withFoldRequests(request, actions, ranks);
        const { result, invocation } = projected ? await savedViews.project(input) :
            await run({ ...input, inspect: true }, mode);
        if (ticket !== generation) return;
        current = result;
        const rowCount = show(result, invocation);
        showWorkspace(result.documents, path);
        byId('raw-command').textContent = invocation.command;
        byId('raw-canvas-text').textContent = result.rendered;
        byId('raw-output').hidden = false;
        const cancelled = () => ticket !== generation;
        let inspection;
        inspectRequest = () => inspection ??= (async () => {
            byId('raw-request').textContent = 'Preparing view request…';
            let compact = actions;
            try {
                const expected = JSON.stringify(result);
                compact = await compactFoldRequests(actions, path, async (candidate) => {
                    const replay = withFoldRequests(request, candidate, ranks);
                    const output = projected ? (await savedViews.project(replay)).result : await run(replay, mode);
                    return JSON.stringify(output) === expected;
                }, { projected, cancelled });
            } catch {
                // The exact original request remains usable if a comparison fails.
            }
            if (cancelled()) return;
            const replay = withFoldRequests(invocation.request, compact, ranks);
            if (!projected) {
                byId('terminal-command').textContent = foldTerminalCommand(replay);
                byId('terminal-replay').hidden = false;
            }
            byId('raw-request').textContent = JSON.stringify(replay, null, 2);
        })();
        if (byId('raw-command-panel').open) inspectRequest();
        const counts = result.rows.filter((row) => row.kind === 'fold').length;
        if (result.documents) {
            const { finalBytes, limit } = result.budgetAudit;
            status(result.documents.length + (result.documents.length === 1 ? ' file · ' : ' files · ') +
                finalBytes + ' / ' + limit + ' content bytes');
        } else status(rowCount + (rowCount === 1 ? ' row · ' : ' rows · ') + counts + (counts === 1 ? ' folded span' : ' folded spans'));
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

function parentTargets(target) {
    const scopes = current?.structure?.scopes;
    const scope = scopes?.find((candidate) => candidate.target === target);
    if (!scope) return undefined;
    const result = [];
    for (let index = scope.parent; index !== undefined; index = scopes[index].parent) result.push(scopes[index].target);
    return result;
}

async function perform(id) {
    const target = value('target').trim();
    if (id === 'refold') {
        const range = selectedRange ?? rangeFor(target);
        const path = value('file');
        if (!target || target === path) { foldBackFile(); return; }
        const index = applied.findLastIndex((entry) => entry.action.target === target ||
            (range && (isFileAction(entry, path) || contains(entry.range, range.first, range.last))));
        if (index < 0) { status('This target has no applied action to undo.'); return; }
        foldBack(index);
        return;
    } else if (id === 'reset') {
        fileActions.clear();
        applied = [];
        controls.get('level').value = capabilities.controls.find((control) => control.key === 'level').initial;
        for (const key of ['budget', 'autoExpandBodyLines', 'apply'])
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
    const changeFile = () => { selectFile(value('file')); refresh(); };
    controls.get('folder').addEventListener('change', () => { chooseFiles(); changeFile(); });
    controls.get('file').addEventListener('change', changeFile);
    for (const key of ['mode', 'level', 'budget', 'autoExpandBodyLines']) controls.get(key).addEventListener('change', refresh);
    byId('line-numbers').addEventListener('change', refresh);
    byId('raw-command-panel').addEventListener('toggle', (event) => {
        if (event.target.open) inspectRequest?.();
    });
    const target = controls.get('target');
    target.addEventListener('input', () => { selectTarget(target.value); });
    target.addEventListener('keydown', (event) => { if (event.key === 'Enter' && rangePattern.test(target.value.trim())) revealRange(); });
    levelStrip();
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
    savedViews = setupSavedViews({
        mode: () => value('mode'), refresh, selectFile, baseFile: () => ({ path: value('file'), level: value('level') }),
        resetActions() { fileActions.clear(); applied = []; selectTarget(''); },
    });
    await refresh();
} catch (error) {
    status(error.message);
}
