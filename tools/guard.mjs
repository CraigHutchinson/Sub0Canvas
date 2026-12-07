// Who the local server answers, and with what. Listening on loopback keeps other machines out, not the other processes, users and browser pages of
// this one: the viewer's own files are public, and everything else takes a token that only the link printed at start carries.
import { randomBytes, timingSafeEqual } from 'node:crypto';

/** The header that carries the token. Not `Authorization`: saved views give that to their own sessions. */
export const tokenHeader = 'x-sub0canvas-token';

/** The routes that read a repository or a store, run a process, or change state. */
export const dataRoute = /^\/(browse|event-provider|fold-lab|fold|outline|snapshot)(\/|$)/;

// The shell: tracked files of a public repository, and the two build outputs a module import loads, which can send no header.
const shell = /^(index\.html|fold-lab\.html|src\/.+|wasm\/.+|fixtures\/demo\.js|fixtures\/front-door\/.+|out\/wasm\/reader\.(mjs|wasm))$/;
// Built output that a page reads with the token. Never the rest of `out/`.
const built = /^out\/(wasm|mirror|k0)\/.+/;

const policy = (script) => [`default-src 'self'`, `script-src 'self'${script}`, `style-src 'self' 'unsafe-inline'`, `connect-src 'self'`,
    `object-src 'none'`, `base-uri 'none'`, `form-action 'none'`, `frame-ancestors 'none'`].join('; ');

/** The file a request's path names, '/'-separated and relative to the root, or null for a path that is not a plain one. */
export function fileOf(pathname) {
    let decoded;
    try { decoded = decodeURIComponent(pathname); } catch { return null; }
    const rel = decoded.slice(1) || 'index.html';
    return /[\\\u0000:]/.test(rel) || rel.split('/').some((part) => !part || part.startsWith('.')) ? null : rel;
}

export function createGuard() {
    const token = randomBytes(32).toString('base64url');
    const expected = Buffer.from(token);

    const authorized = (req) => {
        const given = Buffer.from(String(req.headers[tokenHeader] ?? ''));
        return given.length === expected.length && timingSafeEqual(given, expected);
    };

    return {
        token,
        authorized,

        /** Set on every reply. Only the Wasm experiment may compile Wasm. */
        headers(res, rel) {
            res.setHeader('content-security-policy', policy(rel === 'wasm/outline.html' ? ` 'wasm-unsafe-eval'` : ''));
            res.setHeader('x-content-type-options', 'nosniff');
            res.setHeader('x-frame-options', 'DENY');
            res.setHeader('referrer-policy', 'no-referrer');
            res.setHeader('cache-control', 'no-store');
        },

        /** This server by its own name and port: a page that rebinds a name of its own to loopback sends that name. */
        ownHost: (req, port) => req.headers.host === `127.0.0.1:${port}` || req.headers.host === `localhost:${port}`,

        /** Whether the static file `rel` may be sent to this request. */
        mayRead: (req, rel) => shell.test(rel) || (built.test(rel) && authorized(req)),
    };
}
