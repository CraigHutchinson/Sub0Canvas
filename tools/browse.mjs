// HTTP transport of the pinned Git `query-1` source (docs/QUERY.md section 10): it opens and closes sessions, takes each request as a POST body and passes
// it and the reply through unread.
import { randomUUID } from 'node:crypto';
import { createLineWorker } from './line-worker.mjs';
import { readBody, repositoryPath, validRevision } from './local-json.mjs';

export function browseRoutes(executable) {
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
            const repo = repositoryPath(q.get('repo') ?? 'self');
            const revision = q.get('rev') ?? 'HEAD', backend = q.get('backend') ?? 'cli';
            const exe = executable();
            if (!exe) return failure(res, 503, 'sub0canvas is not built');
            if (!repo || !validRevision(revision) || !['cli', 'libgit2'].includes(backend)) return failure(res, 400, 'invalid repository, revision or backend');
            if (sessions.size >= 8) return failure(res, 429, 'too many Git sessions');
            const id = randomUUID(), now = performance.now();
            const session = createLineWorker(exe, ['browse', repo, revision, backend], {
                name: 'Git', banner: true,
                onClose() { clearTimeout(session.timer); sessions.delete(id); },
            });
            sessions.set(id, session);
            touch(session);
            try {
                const initial = JSON.parse(await session.ready);
                if (!initial.ok) {
                    session.close();
                    return failure(res, 422, initial.error?.message);
                }
                if (res.destroyed) { session.close(); return; }
                return send(res, 201, JSON.stringify({ ok: true, id, info: initial }), performance.now() - now);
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
        if (url.pathname !== '/browse/read' || req.method !== 'POST') return failure(res, 405, 'unsupported browse request');
        let request;
        try {
            // A newline is only ever space between JSON tokens, and the worker reads one request a line.
            request = (await readBody(req, 64 * 1024)).replace(/[\r\n]+/g, ' ');
        } catch (error) {
            return failure(res, 413, error.message);
        }
        if (!request.trim()) return failure(res, 400, 'a browse request is a query-1 object');
        touch(session);
        const now = performance.now();
        try {
            const answer = await session.sendLine(request);
            send(res, 200, answer, performance.now() - now);
        } catch {
            failure(res, 503, 'Git session unavailable or busy');
        }
    };
}
