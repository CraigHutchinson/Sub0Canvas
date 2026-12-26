export function setupSavedViews({ mode, refresh, selectFile, baseFile, resetActions }) {
    const node = (id) => document.getElementById('saved-' + id);
    let opened, session, connection, preview, catalog = [], active = false, cursor;
    const resource = () => node('resource').value;
    const report = (message) => { node('status').textContent = message; };
    const resetPreview = () => { preview = undefined; node('accept').disabled = true; node('changes').replaceChildren(); };

    const endpoint = '/fold-lab/views';
    const envelope = (op, fields) => ({ schema: 'saved-view-1', op, mode: mode(), ...fields });
    const request = (op, fields) => send(envelope(op, fields));

    async function send(body) {
        const response = await S0Session.fetch(endpoint, {
            method: 'POST', headers: { 'content-type': 'application/json',
                ...(session && { authorization: 'Bearer ' + session.token }) },
            body: JSON.stringify(body),
        });
        const value = await response.json();
        if (!response.ok) throw new Error(value.error.message);
        return value;
    }

    async function list() {
        const selected = resource();
        const tag = node('tag').value.trim();
        catalog = (await request('list', tag ? { tag } : undefined)).entries;
        node('resource').replaceChildren(...catalog.map((entry) => new Option(entry.name, entry.id)));
        if (catalog.some((entry) => entry.id === selected)) node('resource').value = selected;
        else if (catalog.some((entry) => entry.id === 'math-geometry')) node('resource').value = 'math-geometry';
    }

    async function applyRefresh() {
        const state = await request('refresh');
        if (state.blocked) report('Automatic update paused · ' + state.blocked);
        if (state.followed?.length) {
            active = true;
            report('Followed ' + state.followed.map((entry) => entry.id).join(', '));
            await refresh();
        }
    }

    async function changes(batch) {
        cursor = batch.cursor;
        await request('ack', { cursor });
        resetPreview();
        if (batch.entries.some((entry) => entry.unavailable)) {
            report('A watched resource is unavailable.');
            await refresh();
            return;
        }
        if (batch.entries.length) {
            report('Update available · ' + batch.entries.map((entry) => entry.id).join(', '));
            await list();
            await applyRefresh();
        }
    }

    // The feed is server-sent events read with `fetch`: `EventSource` cannot carry the page's token.
    function connect() {
        connection?.abort();
        const feed = connection = new AbortController();
        const params = new URLSearchParams({ session: session.token, key: session.feed, cursor });
        const lost = () => { if (!feed.signal.aborted) reconnect().catch((error) => report(error.message)); };
        S0Session.fetch('/fold-lab/views/events?' + params, { signal: feed.signal }).then(async (response) => {
            if (!response.ok) throw new Error((await response.json()).error.message);
            const reader = response.body.pipeThrough(new TextDecoderStream()).getReader();
            for (let pending = '';;) {
                const { value, done } = await reader.read();
                if (done) break;
                pending += value;
                for (let end; (end = pending.indexOf('\n\n')) >= 0; pending = pending.slice(end + 2)) {
                    const lines = pending.slice(0, end).split('\n');
                    const field = (name) => lines.find((line) => line.startsWith(name + ': '))?.slice(name.length + 2);
                    if (field('event') === 'reset') return lost();
                    if (field('event') === 'changes') changes(JSON.parse(field('data'))).catch((error) => report(error.message));
                }
            }
            lost();
        }).catch((error) => {
            if (feed.signal.aborted) return;
            report(error.message);
            setTimeout(lost, 3000);
        });
    }

    async function reconnect() {
        connection?.abort();
        try { await changes(await request('changes', { cursor })); }
        catch {
            const state = await request('heads');
            cursor = state.cursor;
            const effective = await request('evaluate');
            const refs = new Map(effective.dependencies.map((entry) => [entry.id, entry.revision]));
            report(state.heads.some((entry) => entry.unavailable || refs.get(entry.id) !== entry.revision) ?
                'Review the current catalog heads.' : 'Catalog connection restored.');
            await applyRefresh();
        }
        connect();
    }

    async function open() {
        let identity;
        try { identity = localStorage.getItem('sub0canvas-fold-lab-actor') ?? undefined; } catch {}
        session = await request('open', { identity });
        try { localStorage.setItem('sub0canvas-fold-lab-actor', session.identity); } catch {}
        cursor = session.cursor;
        await list();
        connect();
        report('Append a saved view to the canvas.');
    }

    /** The one session, opened at first use; a failed opening is forgotten, so the next use tries again. */
    const ensureOpen = () => (opened ??= open().catch((error) => { opened = undefined; throw error; }));

    function action(id, handler) {
        node(id).addEventListener(node(id).tagName === 'SELECT' ? 'change' : 'click', async () => {
            try { await ensureOpen(); await handler(); }
            catch (error) { report(error.message); }
        });
    }

    document.getElementById('saved-views').addEventListener('toggle', (event) => {
        if (event.target.open) ensureOpen().catch((error) => report(error.message));
    });
    node('resource').addEventListener('change', resetPreview);
    node('tag').addEventListener('change', async () => {
        try { await ensureOpen(); resetPreview(); await list(); }
        catch (error) { report(error.message); }
    });
    const append = (as) => async () => {
        await request('append', { resource: resource(), as, ...(!active && { base: baseFile() }) });
        active = true;
        resetPreview();
        report(as === 'copy' ? 'Appended an independent copy.' : 'Appended a reference.');
        await refresh();
    };
    action('attach', append('reference'));
    action('copy-selection', append('copy'));
    action('context', async () => {
        const context = node('context').value;
        const path = 'game/' + context + '.cpp';
        await request('patch', { expression: context ? { op: 'file', mount: 'sample', path, level: 'full' } : null });
        active = true;
        selectFile(context ? path : 'game/geometry.cpp');
        resetPreview();
        await refresh();
    });
    action('policy', async () => {
        await request('policy', { resource: resource(), policy: node('policy').value });
        await applyRefresh();
    });
    action('preview', async () => {
        resetPreview();
        const selected = resource();
        const result = await request('preview', { resource: selected });
        if (selected !== resource()) return;
        preview = result.fingerprint;
        node('accept').disabled = result.from === result.to;
        const items = [
            ...result.definition.entries.map((entry) => (entry.key ?? entry.field) + ' changed'),
            ...result.effective.entries.map((entry) => entry.path + ' ' + entry.first + '–' + entry.last + ' · ' +
                (entry.before ?? 'excluded') + ' → ' + (entry.after ?? 'excluded')),
            ...result.masked.entries.map((entry) => entry.path + ' ' + entry.first + '–' + entry.last + ' · masked by local selection'),
        ];
        for (const text of items) {
            const item = document.createElement('li');
            item.textContent = text;
            node('changes').append(item);
        }
        report(result.from === result.to ? 'This revision is already applied.' :
            'Review ' + result.from.slice(0, 8) + ' → ' + result.to.slice(0, 8));
    });
    action('accept', async () => {
        await request('accept', { resource: resource(), fingerprint: preview });
        resetPreview();
        report('Update accepted.');
        await refresh();
    });
    action('publish', async () => {
        const selected = resource();
        const head = catalog.find((entry) => entry.id === selected);
        await request('publish-example', { resource: selected, expected: head?.revision });
        await list();
    });
    action('bookmark', async () => {
        const { bookmark } = await request('bookmark');
        node('payload').value = JSON.stringify(bookmark, null, 2);
        try { await navigator.clipboard.writeText(node('payload').value); report('Bookmark copied.'); }
        catch { report('Bookmark is ready to copy from the field.'); }
    });
    action('export', async () => {
        const value = await request('export-definition', { resource: resource() });
        node('payload').value = JSON.stringify(value.package, null, 2);
        report('Definition and its references are ready to copy.');
    });
    action('import', async () => {
        const value = JSON.parse(node('payload').value);
        const id = value.document.id;
        await request('import-definition', { resource: id, expected: catalog.find((entry) => entry.id === id)?.revision ?? null, package: value });
        await list();
        node('resource').value = id;
        report('Imported definition ' + id);
    });
    action('save', async () => {
        const document = JSON.parse(node('payload').value);
        await request('publish', { resource: document.id, expected: catalog.find((entry) => entry.id === document.id)?.revision ?? null, document });
        await list();
        node('resource').value = document.id;
        report('Published definition ' + document.id);
    });
    action('apply', async () => {
        await request('patch', { expression: JSON.parse(node('payload').value) });
        active = true;
        resetPreview();
        await refresh();
    });
    action('restore', async () => {
        await request('restore', { bookmark: JSON.parse(node('payload').value) });
        resetActions();
        active = true;
        resetPreview();
        await refresh();
        report('Bookmark restored.');
    });
    return {
        get active() { return active; },
        async project(fields) {
            const request = envelope('project-workspace', fields);
            const { documents, budgetAudit } = await send(request);
            const file = documents.find(({ path }) => path === fields.path) ?? { path: fields.path, rows: [] };
            const rendered = documents.map((document) => '=== ' + document.path + ' ===\n' + document.rendered).join('');
            return { result: { ...file, documents, rendered, budgetAudit }, invocation: { command: 'POST ' + endpoint, request } };
        },
    };
}
