import { json, invoke, readRequest } from './local-json.mjs';
import { readFile } from 'node:fs/promises';
import { join } from 'node:path';

const sdkCommand = 'import sys; from sub0canvas import fold_json; sys.stdout.buffer.write(fold_json(sys.stdin.buffer.read().decode("utf-8")).encode("utf-8"))';

export function foldLabRoutes(root, executable) {
    const directory = join(root, 'fixtures', 'fold-lab');
    return async function foldLab(req, url, res) {
        try {
            const manifest = JSON.parse(await readFile(join(directory, 'capabilities.json'), 'utf8'));
            const modes = {
                cli: { command: executable(), args: ['fold', '--request'] },
                python: { command: process.env.SUB0CANVAS_SDK_PYTHON, args: ['-c', sdkCommand] },
            };
            if (url.pathname === '/fold-lab/capabilities') {
                if (req.method !== 'GET') return json(res, 405, { error: 'Use GET for capabilities' });
                manifest.choices.modes = manifest.choices.modes.map((mode) => ({
                    ...mode, available: Boolean(modes[mode.value].command),
                }));
                return json(res, 200, manifest);
            }
            if (url.pathname !== '/fold-lab/run') return json(res, 404, { error: 'Unknown lab endpoint' });
            if (req.method !== 'POST') return json(res, 405, { error: 'Use POST to run a folding action' });
            if (req.headers['content-type']?.split(';')[0].trim() !== 'application/json')
                return json(res, 415, { error: 'Expected application/json' });

            let input;
            try { input = await readRequest(req); } catch (error) { return json(res, 400, { error: error.message }); }
            const { path, mode, level, requests, budget, structure, autoExpandBodyLines, textFormat, lineNumbers, budgetAudit } = input;
            if (!manifest.files.includes(path)) return json(res, 400, { error: 'Select a file from the worked project' });
            if (typeof mode !== 'string' || !Object.hasOwn(modes, mode)) return json(res, 400, { error: 'Unknown API mode' });
            const { command, args } = modes[mode];
            if (!command) return json(res, 503, { error: 'This API mode needs a local build' });
            const text = await readFile(join(directory, 'sample', path), 'utf8');
            const request = { path, text, level, requests, budget, structure, textFormat, lineNumbers, budgetAudit,
                ...(autoExpandBodyLines === 0 ? {} : { autoExpandBodyLines }) };
            try {
                const result = await invoke(command, args, request, res);
                if (input.inspect !== true) return json(res, 200, result);
                const entryPoint = mode === 'cli' ? 'sub0canvas ' + args.join(' ') + ' < request.json' :
                    'sub0canvas.fold_json(request_json)';
                return json(res, 200, { result, invocation: { command: entryPoint, request } });
            } catch (error) { if (!res.destroyed) return json(res, 422, { error: error.message }); }
        } catch {
            if (!res.headersSent && !res.destroyed) json(res, 500, { error: 'Could not load the folding lab sample' });
        }
    };
}
