// Read-only local HTTP transport for the native, revision-pinned archive provider.
import { createLineWorker } from './line-worker.mjs';
import { json, readRequest } from './local-json.mjs';

const schema = 'canvas-archive-provider-1';

export function archiveProviderRoute(archive, executable) {
    let worker;

    return async (req, res) => {
        const replyError = (status, code, message, request) => {
            if (res.destroyed) return;
            const { id, op } = request ?? {};
            json(res, status, {
                schema, id: typeof id === 'string' || Number.isSafeInteger(id) ? id : undefined,
                op: typeof op === 'string' ? op : undefined, ok: false, error: { code, field: '', message },
            });
        };
        if (req.method !== 'POST') return replyError(405, 'bad-request', 'Archive provider requests use POST.');
        if (req.headers.origin && req.headers.origin !== `http://${req.headers.host}`) {
            return replyError(403, 'not-available', 'The archive provider only accepts requests from this viewer origin.');
        }
        if (req.headers['content-type']?.split(';')[0].trim() !== 'application/json') {
            return replyError(415, 'bad-request', 'Expected application/json.');
        }
        let request;
        try { request = await readRequest(req); }
        catch (error) { return replyError(400, 'bad-request', error.message); }
        if (!archive) return replyError(404, 'not-available', 'Configure SUB0CANVAS_ARCHIVE on the local server.', request);
        const exe = executable();
        if (!exe) return replyError(503, 'not-available', 'Build the native Canvas executable.', request);
        worker ??= createLineWorker(exe, ['scope', 'provider', archive], {
            name: 'Archive', onClose() { worker = undefined; },
        });

        try {
            const body = await worker.send(request);
            if (!res.destroyed) res.writeHead(200, { 'content-type': 'application/json', 'cache-control': 'no-store' }).end(body);
        } catch {
            replyError(503, 'not-available', 'The native archive is invalid or the provider is unavailable.', request);
        }
    };
}
