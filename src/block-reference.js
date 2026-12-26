// A reference to a block that a person pastes into a chat (FOLDING.md 14.5), and the context menu that copies it. The library's `blockReference` writes
// the same text; fixtures/block-reference/vectors.tsv holds both to it. Used by the viewer (`S0BlockRef`) and the folding lab.
(function (root, factory) {
    const api = factory();
    if (typeof module === 'object' && module.exports) module.exports = api;
    else root.S0BlockRef = api;
})(typeof globalThis !== 'undefined' ? globalThis : this, function () {
    'use strict';

    /** `path#target` in code ticks, its lines and, when known, the revision. */
    function reference(path, target, first, last, revision) {
        const address = `${path}#${target}`;
        const longest = Math.max(0, ...(address.match(/`+/g) || []).map((run) => run.length));
        const fence = '`'.repeat(longest + 1);
        const pad = longest ? ' ' : '';
        const lines = first === last ? `line ${first}` : `lines ${first}-${last}`;
        // `worktree` is no revision to name: what it holds is committed nowhere.
        const named = revision === 'worktree' ? '' : revision;
        const short = named && /^([0-9a-f]{40}|[0-9a-f]{64})$/i.test(named) ? named.slice(0, 12) : named;
        return `${fence}${pad}${address}${pad}${fence} (${lines}${short ? `, rev ${short}` : ''})`;
    }

    /** What names a block of a layered document, whose rows carry no address: its name when no other block of the file has it, else its lines. */
    function targetOf(fileBlocks, block) {
        return block.name && fileBlocks.filter((other) => other.name === block.name).length === 1 ? block.name : `${block.first}-${block.last}`;
    }

    let open = null;

    function close() {
        if (!open) return;
        const { menu, opener, stop } = open;
        open = null;
        stop.abort();
        menu.remove();
        if (opener?.isConnected) opener.focus?.();
    }

    /** Replaces the browser's context menu at `event` with `items`, each `{label, run}`. */
    function menu(event, items) {
        event.preventDefault();
        event.stopPropagation();
        close();
        const box = document.createElement('div');
        box.className = 'block-menu';
        box.setAttribute('role', 'menu');
        for (const item of items) {
            const choice = document.createElement('button');
            choice.type = 'button';
            choice.setAttribute('role', 'menuitem');
            choice.textContent = item.label;
            choice.onclick = () => { close(); item.run(); };
            box.append(choice);
        }
        // A keyboard's menu key gives no pointer position: open at the element.
        const at = event.target.getBoundingClientRect?.();
        const x = event.clientX || at?.left || 0;
        const y = event.clientY || at?.bottom || 0;
        document.body.append(box);
        box.style.left = `${Math.max(0, Math.min(x, window.innerWidth - box.offsetWidth - 4))}px`;
        box.style.top = `${Math.max(0, Math.min(y, window.innerHeight - box.offsetHeight - 4))}px`;
        const stop = new AbortController();
        const options = { capture: true, signal: stop.signal };
        open = { menu: box, opener: document.activeElement, stop };
        document.addEventListener('pointerdown', (e) => { if (!box.contains(e.target)) close(); }, options);
        document.addEventListener('keydown', (e) => { if (e.key === 'Escape') { e.stopPropagation(); close(); } }, options);
        window.addEventListener('resize', close, options);
        box.firstElementChild?.focus();
    }

    function flash(message) {
        const note = document.createElement('div');
        note.className = 'block-copied';
        note.setAttribute('role', 'status');
        note.textContent = message;
        document.body.append(note);
        const timer = setTimeout(() => note.remove(), 1500);
        if (typeof timer === 'object') timer?.unref?.();
    }

    /** Puts `text` on the clipboard and says so, calling it `name`; where the page may not, shows it selected for the person to copy. */
    async function copy(text, name = text) {
        try {
            await navigator.clipboard.writeText(text);
            flash('Copied ' + name);
            return true;
        } catch {
            window.prompt?.('Copy ' + (name === text ? 'the reference' : name), text);
            return false;
        }
    }

    return { reference, targetOf, menu, close, copy };
});
