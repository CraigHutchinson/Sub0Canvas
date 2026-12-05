// HTTP façade over a revision-pinned, read-only local Git worker.
import { randomUUID } from 'node:crypto';
import { createLineWorker } from './line-worker.mjs';

export function browseRoutes(repositories, executable) {
    const sessions = new Map();
    const send = (res, status, body, elapsed) => {
        if (res.destroyed || res.writableEnded) return;
        const headers = { 'content-type': 'application/json', 'cache-control': 'no-store', 'content-length': Buffer.byteLength(body) };
        if (elapsed !== undefined) headers['server-timing'] = 'git-browse;dur=' + elapsed.toFixed(3);
        res.writeHead(status, headers).end(body);
    };
    const failure = (res, status, error) => send(res, status, JSON.stringify({ ok: false, error }));
    function touch(session) {
        clearTimeout(session.timer);
        session.timer = setTimeout(() => session.close(), 60_000).unref();
    }
    return async (req, url, res) => {
        const q = url.searchParams;
        if (url.pathname === '/browse/session' && req.method === 'POST') {
            const repos = repositories(), alias = q.get('repo') ?? 'self';
            const revision = q.get('rev') ?? 'HEAD', backend = q.get('backend') ?? 'cli';
            const exe = executable();
            if (!exe) return failure(res, 503, 'sub0canvas is not built');
            if (!Object.hasOwn(repos, alias) || typeof repos[alias] !== 'string' || repos[alias].includes('\0')
                || !revision || revision.length > 1024 || /[\u0000-\u001f]/.test(revision) || !['cli', 'libgit2'].includes(backend))
                return failure(res, 400, 'invalid repository, revision or backend');
            if (sessions.size >= 8) return failure(res, 429, 'too many Git sessions');
            const id = randomUUID(), now = performance.now();
            const session = createLineWorker(exe, ['browse', repos[alias], revision, backend], {
                name: 'Git', banner: true,
                onClose() { clearTimeout(session.timer); sessions.delete(id); },
            });
            sessions.set(id, session);
            touch(session);
            try {
                const initial = JSON.parse(await session.ready);
                if (!initial.ok) {
                    session.close();
                    return failure(res, 422, initial.error);
                }
                if (res.destroyed) { session.close(); return; }
                return send(res, 201, JSON.stringify({ ...initial, id }), performance.now() - now);
            } catch {
                session.close();
                return failure(res, 503, 'could not start Git session');
            }
        }
        const session = sessions.get(q.get('id'));
        if (!session) return failure(res, 404, 'Git session not found');
        if (url.pathname === '/browse/session' && req.method === 'DELETE') {
            session.close();
            return send(res, 200, '{"ok":true}');
        }
        if (url.pathname !== '/browse/read' || req.method !== 'GET') return failure(res, 405, 'unsupported browse request');
        const op = q.get('op'), path = q.get('path') ?? '', cursor = q.get('cursor') ?? '0';
        if (!['tree', 'file', 'stats'].includes(op) || path.length > 1024 || !/^\d{1,9}$/.test(cursor))
            return failure(res, 400, 'invalid browse request');
        touch(session);
        const now = performance.now();
        try {
            const answer = await session.send({ op, path, cursor: Number(cursor) });
            send(res, 200, answer, performance.now() - now);
        } catch {
            failure(res, 503, 'Git session unavailable or busy');
        }
    };
}
