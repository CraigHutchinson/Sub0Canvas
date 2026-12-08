// `POST /rpc`: one request object in, `sub0canvas serve`'s answer out (docs/QUERY.md section 10). The bridge reads neither: the process owns every session
// and view, so it is the one that refuses. It is started at the first request and again after it ends, and a slow request does not hold the others.
import { createLineWorker } from './line-worker.mjs';
import { json, readBody } from './local-json.mjs';
import { repositories } from './repos.mjs';

export function rpcRoute(executable, events = []) {
    let worker;
    const failure = (res, status, code, message) => { if (!res.destroyed) json(res, status, { ok: false, error: { code, field: '', message } }); };
    function start(exe) {
        const repos = Object.entries(repositories()).filter(([name, path]) => !name.includes('=') && typeof path === 'string' && !path.includes('\0'));
        const mine = createLineWorker(exe, ['serve', '--workers', '4', ...repos.flatMap(([name, path]) => ['--repo', `${name}=${path}`]), ...events],
            { name: 'serve', most: 64, tagged: true, onClose() { if (worker === mine) worker = undefined; } });
        return mine;
    }
    return async (req, res) => {
        if (req.method !== 'POST') return failure(res, 405, 'bad-request', 'rpc takes one request object by POST');
        let line;
        try {
            // A newline is only ever space between JSON tokens, and the process reads one request a line.
            line = (await readBody(req, 2 * 1024 * 1024)).replace(/[\r\n]+/g, ' ');
        } catch (error) { return failure(res, 413, 'too-large', error.message); }
        if (!line.trim()) return failure(res, 400, 'bad-request', 'rpc takes one request object by POST');
        const exe = executable();
        if (!exe) return failure(res, 503, 'not-available', 'sub0canvas is not built');
        const started = performance.now();
        try {
            const answer = await (worker ??= start(exe)).sendLine(line);
            if (res.destroyed) return;
            res.writeHead(200, { 'content-type': 'application/json', 'cache-control': 'no-store', 'content-length': Buffer.byteLength(answer),
                'server-timing': 'serve;dur=' + (performance.now() - started).toFixed(3) }).end(answer);
        } catch (error) { failure(res, 503, 'not-available', error.message); }
    };
}
