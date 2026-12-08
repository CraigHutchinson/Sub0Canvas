// What tools/serve.mjs lets another process or page on this machine reach: the viewer's own files without the token, and nothing else.
const test = require('node:test');
const assert = require('node:assert/strict');
const { spawn } = require('node:child_process');
const { once } = require('node:events');
const fs = require('node:fs');
const http = require('node:http');
const path = require('node:path');

const root = path.join(__dirname, '..');

async function serve(t) {
    const child = spawn(process.execPath, ['tools/serve.mjs', '0'], { cwd: root, env: { ...process.env, PORT: '0' }, stdio: ['ignore', 'pipe', 'inherit'] });
    t.after(async () => {
        if (child.exitCode === null && child.signalCode === null) {
            const closed = once(child, 'close');
            child.kill();
            await closed;
        }
    });
    const [output] = await once(child.stdout, 'data', { signal: AbortSignal.timeout(5000) });
    const link = /http:\/\/127\.0\.0\.1:(\d+)\/index\.html#token=([A-Za-z0-9_-]{43})\s/.exec(output.toString());
    assert.ok(link, 'the server prints the link that carries its token: ' + output);
    return { port: Number(link[1]), token: link[2] };
}

// node:http, not fetch: a test has to send any Host, Origin and path it likes.
function get(port, target, headers = {}, method = 'GET') {
    return new Promise((resolve, reject) => {
        const request = http.request({ host: '127.0.0.1', port, path: target, method, headers }, (response) => {
            let body = '';
            response.on('data', (chunk) => { body += chunk; });
            response.on('end', () => resolve({ status: response.statusCode, headers: response.headers, body }));
        });
        request.on('error', reject);
        request.end();
    });
}

const token = (value) => ({ 'x-sub0canvas-token': value });

test('the viewer\'s files are served without a token, and nothing else of the checkout is', async (t) => {
    const server = await serve(t);
    for (const file of ['/', '/index.html', '/fold-lab.html', '/src/view.js', '/src/styles.css', '/fixtures/demo.js',
        '/fixtures/front-door/extension.json', '/wasm/outline.html']) {
        assert.equal((await get(server.port, file)).status, 200, file);
    }
    // A local file that is not the viewer's, and every way of naming it.
    fs.mkdirSync(path.join(root, 'out', 'serve-test'), { recursive: true });
    fs.writeFileSync(path.join(root, 'out', 'serve-test', 'private.txt'), 'private');
    t.after(() => fs.rmSync(path.join(root, 'out', 'serve-test'), { recursive: true, force: true }));
    for (const file of ['/out/serve-test/private.txt', '/src/../out/serve-test/private.txt', '/src/%2e%2e/out/serve-test/private.txt',
        '/src%2f..%2fout%2fserve-test%2fprivate.txt', '/src%5c..%5cout%5cserve-test%5cprivate.txt', '/AGENTS.md', '/package.json', '/tools/serve.mjs',
        '/.git/config', '/.git', '/.claude/launch.json', '/src/.hidden', '/test/support.js', '/%E0%A4%A', '/src']) {
        for (const headers of [{}, token(server.token)]) {
            const reply = await get(server.port, file, headers);
            assert.equal(reply.status, 404, file);
            assert.doesNotMatch(reply.body, /private/);
        }
    }
});

test('built output the viewer reads needs the token', async (t) => {
    const server = await serve(t);
    fs.mkdirSync(path.join(root, 'out', 'mirror'), { recursive: true });
    const bundle = path.join(root, 'out', 'mirror', 'serve-test.bundle.json');
    fs.writeFileSync(bundle, '[]');
    t.after(() => fs.rmSync(bundle, { force: true }));
    assert.equal((await get(server.port, '/out/mirror/serve-test.bundle.json')).status, 404);
    assert.equal((await get(server.port, '/out/mirror/serve-test.bundle.json', token(server.token))).status, 200);
});

test('every route that reads or runs something needs the token, this server\'s own address and its own pages', async (t) => {
    const server = await serve(t);
    const routes = ['/outline?repo=self&paths=src', '/rpc',
        '/fold-lab/capabilities', '/fold-lab/run', '/fold-lab/views', '/fold-lab/views/events'];
    for (const route of routes) {
        for (const headers of [{}, token('x'.repeat(43)), token(server.token.slice(1)), { authorization: 'Bearer ' + server.token }]) {
            const reply = await get(server.port, route, headers, 'POST');
            assert.equal(reply.status, 401, route);
            assert.equal(JSON.parse(reply.body).error.code, 'not-authorized', route);
        }
        assert.equal((await get(server.port, route + (route.includes('?') ? '&' : '?') + 'token=' + server.token)).status, 401, 'no token in a query');
    }
    const ok = (headers) => get(server.port, '/fold-lab/capabilities', { ...token(server.token), ...headers });
    assert.equal((await ok({})).status, 200);
    assert.equal((await ok({ host: 'localhost:' + server.port })).status, 200);
    assert.equal((await ok({ origin: 'http://127.0.0.1:' + server.port, 'sec-fetch-site': 'same-origin' })).status, 200);
    for (const host of ['evil.example', '127.0.0.1', '127.0.0.1:1', 'localhost:' + (server.port + 1)]) {
        assert.equal((await ok({ host })).status, 403, host);
    }
    for (const headers of [{ origin: 'http://127.0.0.1:1' }, { origin: 'https://evil.example' }, { origin: 'null' }, { 'sec-fetch-site': 'cross-site' },
        { 'sec-fetch-site': 'same-site' }]) {
        assert.equal((await ok(headers)).status, 403, JSON.stringify(headers));
    }
});

test('replies say a page may run only this server\'s scripts, and none carries the token', async (t) => {
    const server = await serve(t);
    for (const target of ['/index.html', '/fold-lab/capabilities', '/nothing', '/wasm/outline.html']) {
        const reply = await get(server.port, target, token(server.token));
        const policy = reply.headers['content-security-policy'];
        assert.match(policy, /default-src 'self'; script-src 'self'/, target);
        assert.match(policy, /frame-ancestors 'none'/, target);
        assert.equal(policy.includes('wasm-unsafe-eval'), target === '/wasm/outline.html', target);
        assert.equal(reply.headers['x-content-type-options'], 'nosniff');
        assert.equal(reply.headers['x-frame-options'], 'DENY');
        assert.equal(reply.headers['referrer-policy'], 'no-referrer');
        assert.equal(reply.headers['cache-control'], 'no-store');
        assert.ok(!JSON.stringify(reply).includes(server.token), target);
    }
    // The page that runs under that policy has no script of its own in it.
    for (const page of ['index.html', 'fold-lab.html', 'wasm/outline.html']) {
        assert.doesNotMatch(fs.readFileSync(path.join(root, page), 'utf8'), /<script(?![^>]*\ssrc=)[^>]*>|\son[a-z]+="/, page);
    }
});

// R-AUTH-9
test('a page takes the token out of its address, keeps it, and sends it to its own origin only', () => {
    const makeSession = require('../src/local-session.js');
    const kept = new Map(), sent = [];
    const page = {
        location: new URL('http://127.0.0.1:1/index.html?repo=self#token=abc&turn=2'), Headers,
        localStorage: { getItem: (key) => kept.get(key) ?? null, setItem: (key, value) => kept.set(key, value), removeItem: (key) => kept.delete(key) },
        history: { state: null, replaceState: (state, title, url) => { page.location = new URL(url, page.location); } },
        fetch: (input, init) => { sent.push([String(input), init?.headers?.get?.('x-sub0canvas-token') ?? null]); return Promise.resolve({ status: 200 }); },
    };
    const session = makeSession(page);
    assert.equal(page.location.href, 'http://127.0.0.1:1/index.html?repo=self#turn=2');
    session.fetch('/fold-lab/capabilities');
    session.fetch('https://other.example/x');
    session.fetch({ url: 'https://other.example/y', toString: () => '[object Request]' });
    // A reload has no token in the address; the tab still holds it.
    makeSession(page).fetch('fixtures/demo.js');
    assert.deepEqual(sent, [['/fold-lab/capabilities', 'abc'], ['https://other.example/x', null], ['[object Request]', null], ['fixtures/demo.js', 'abc']]);
});
