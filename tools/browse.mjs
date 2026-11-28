// HTTP façade over a revision-pinned, read-only local Git worker.
import { spawn } from 'node:child_process';
import { randomUUID } from 'node:crypto';
import { createInterface } from 'node:readline';

function worker(exe, repo, revision, backend, onClose) {
    const child = spawn(exe, ['browse', repo, revision, backend], { stdio: ['pipe', 'pipe', 'ignore'], windowsHide: true });
    const pending = [];
    let closed = false;
    const end = (error) => {
        if (closed) return;
        closed = true;
        child.kill();
        onClose();
        for (const request of pending.splice(0)) request.reject(error);
    };
    const receive = () => new Promise((resolve, reject) => pending.push({ resolve, reject }));
    const ready = receive();
    const lines = createInterface({ input: child.stdout, crlfDelay: Infinity });
    lines.on('line', (line) => {
        const next = pending.shift();
        if (next) next.resolve(line);
    });
    child.on('error', end);
    child.stdin.on('error', end);
    child.on('close', () => end(new Error('Git worker closed')));
    return {
        ready,
        send(message) {
            if (closed || pending.length >= 8) return Promise.reject(new Error('Git session unavailable or busy'));
            const result = receive();
            child.stdin.write(JSON.stringify(message) + '\n');
            return result;
        },
        close: () => end(new Error('Git session closed')),
    };
}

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
            const session = worker(exe, repos[alias], revision, backend, () => {
                clearTimeout(session.timer);
                sessions.delete(id);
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
