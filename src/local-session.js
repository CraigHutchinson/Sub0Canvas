// The local server's token, in a page (tools/guard.mjs). The link the server prints carries it after the `#`, which is never sent to any server; the
// page takes it out of the address, keeps it for this origin, and sends it with its requests to its own origin and nowhere else. The server picks
// a new token at each start, so a stored token lasts until the server restarts: a 401 from this origin drops it.
//
// Load this before anything that reads the address. Works as a classic script (window.S0Session) and as a module import or CommonJS module.
(function (root, factory) {
    if (typeof module === 'object' && module.exports) module.exports = factory;
    else root.S0Session ??= factory(root);
})(typeof globalThis !== 'undefined' ? globalThis : this, function (root) {
    'use strict';

    const key = 'sub0canvas.token';
    let token = '';
    try { token = root.localStorage.getItem(key) ?? ''; } catch { /* no storage: the token lasts as long as the page */ }

    /** Take `token=` out of the fragment, leaving the rest of it for the page. */
    function take() {
        const parts = String(root.location?.hash ?? '').slice(1).split('&');
        const found = parts.find((part) => part.startsWith('token='));
        if (!found) return;
        token = found.slice('token='.length);
        try { root.localStorage.setItem(key, token); } catch { /* as above */ }
        const rest = parts.filter((part) => part !== found).join('&');
        root.history.replaceState(root.history.state, '', root.location.pathname + root.location.search + (rest ? '#' + rest : ''));
    }
    /** Drop the stored token; the next link the server prints supplies a new one. */
    function forget() {
        token = '';
        try { root.localStorage.removeItem(key); } catch { /* as above */ }
    }
    take();
    root.addEventListener?.('hashchange', take);

    return {
        /** The token, for a link the person copies to another browser on this machine. The page never displays it. */
        token: () => token,

        /** `fetch`, with the token on a request to this page's own origin. */
        fetch(input, init = {}) {
            if (!token || new URL(input?.url ?? input, root.location.href).origin !== root.location.origin) return root.fetch(input, init);
            const headers = new root.Headers(init.headers);
            headers.set('x-sub0canvas-token', token);
            return root.fetch(input, { ...init, headers }).then((response) => {
                // The server that issued this token has stopped: the page keeps no token it cannot use.
                if (response.status === 401) forget();
                return response;
            });
        },
    };
});
