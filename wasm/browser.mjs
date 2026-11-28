// Local K0-style experiment using an installed Firefox and geckodriver. No optional npm packages.
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { setTimeout as delay } from 'node:timers/promises';
import { decide, readPower, sampleBusy } from '../tools/k0/env.mjs';
import { median, percentile } from '../tools/k0/judge.mjs';
import { root } from './fixtures.mjs';

const driverPath = process.env.GECKODRIVER;
const firefox = process.env.FIREFOX;
if (!driverPath || !firefox) throw new Error('set GECKODRIVER and FIREFOX to the installed executables');
const allowed = decide({ power: readPower(), busy: await sampleBusy() });
if (!allowed.ok) {
    console.log('SKIP timing: ' + allowed.reason);
    process.exit(0);
}
const server = spawn(process.execPath, ['tools/serve.mjs', '0'], { cwd: root, stdio: ['ignore', 'pipe', 'inherit'] });
const driver = spawn(driverPath, ['--host', '127.0.0.1', '--port', '0'], { stdio: ['ignore', 'pipe', 'inherit'] });
function address(child, pattern) {
    return new Promise((resolve, reject) => {
        const timer = setTimeout(() => reject(new Error('timed out waiting for local service')), 10000);
        child.once('error', (error) => { clearTimeout(timer); reject(error); });
        child.once('exit', (code) => { clearTimeout(timer); reject(new Error('local service exited ' + code)); });
        let output = '';
        child.stdout.on('data', (chunk) => {
            output += chunk;
            const match = pattern.exec(output);
            if (match) { clearTimeout(timer); resolve('http://127.0.0.1:' + match[1]); }
        });
    });
}
let session, endpoint;
async function request(path, body, method = body === undefined ? 'GET' : 'POST') {
    const response = await fetch(endpoint + path, {
        method, headers: { 'content-type': 'application/json' }, body: body === undefined ? undefined : JSON.stringify(body),
        signal: AbortSignal.timeout(45000),
    });
    const { value } = await response.json();
    if (!response.ok) throw new Error(value?.message || path);
    return value;
}
try {
    const [origin, webdriver] = await Promise.all([address(server, /127\.0\.0\.1:(\d+)/), address(driver, /127\.0\.0\.1:(\d+)/)]);
    endpoint = webdriver;
    const created = await request('/session', { capabilities: { alwaysMatch: {
        browserName: 'firefox',
        'moz:firefoxOptions': { binary: firefox, args: ['-headless'], prefs: {
            'network.proxy.type': 1, 'network.proxy.http': '127.0.0.1', 'network.proxy.http_port': 1,
            'network.proxy.ssl': '127.0.0.1', 'network.proxy.ssl_port': 1, 'network.proxy.no_proxies_on': 'localhost,127.0.0.1',
        } },
    } } });
    session = '/session/' + created.sessionId;
    const execute = (script, args = []) => request(session + '/execute/sync', { script, args });
    const asyncScript = (script, args = []) => request(session + '/execute/async', { script, args });
    const go = (path) => request(session + '/url', { url: origin + path });
    const waitFor = async (script) => {
        for (let i = 0; i < 200; i++) {
            const value = await execute(script);
            if (value) return value;
            await delay(25);
        }
        throw new Error('viewer did not reach expected state: ' + await execute('return document.body.innerText'));
    };
    const report = { browser: created.capabilities.browserName + ' ' + created.capabilities.browserVersion, unit: 'ms', frames: {} };
    const content = await fetch(origin + '/out/wasm/reader.wasm');
    assert.equal(content.headers.get('content-type'), 'application/wasm');
    const orders = [['json', 'js', 'wasm'], ['js', 'wasm', 'json'], ['wasm', 'json', 'js'],
        ['wasm', 'js', 'json'], ['json', 'wasm', 'js'], ['js', 'json', 'wasm']];
    for (const [scale, frame] of [['one', 'one'], ['large', 'outline'], ['reference', 'reference']]) {
        const samples = { json: [], js: [], wasm: [] };
        for (let round = 0; round < 24; round++) {
            for (const decoder of orders[round % orders.length]) {
                const suffix = decoder === 'json' ? '.json' : '.bin';
                await go('/wasm/outline.html?decoder=' + decoder + '&frame=/out/wasm/' + frame + suffix);
                const start = await waitFor("return document.querySelector('#status')?.dataset.timing");
                if (round >= 3) samples[decoder].push(JSON.parse(start));
            }
        }
        report.frames[scale] = samples;
    }

    report.pageToPaint = {};
    report.pageSamples = {};
    for (const [scale, frame] of [['large', 'outline'], ['reference', 'reference']]) {
        const turns = { json: [], js: [], wasm: [] };
        for (const decoder of ['json', 'js', 'wasm', 'wasm', 'js', 'json']) {
            const suffix = decoder === 'json' ? '.json' : '.bin';
            await go('/wasm/outline.html?decoder=' + decoder + '&frame=/out/wasm/' + frame + suffix);
            await waitFor("return document.querySelector('#status')?.dataset.timing");
            const page = await asyncScript(String.raw`
                const done = arguments[arguments.length - 1];
                const settle = () => new Promise(resolve => requestAnimationFrame(() => setTimeout(resolve, 0)));
                (async () => {
                    const list = document.querySelector('#blocks');
                    const next = document.querySelector('#next'), previous = document.querySelector('#previous');
                    const selected = () => list.querySelector('[aria-pressed=true]')?.textContent;
                    list.querySelector('button').click();
                    const samples = [];
                    for (let i = 0; i < 12; i++) {
                        await settle();
                        const start = performance.now();
                        (i % 2 === 0 ? next : previous).click();
                        await settle();
                        const elapsed = performance.now() - start;
                        if (list.start !== (i % 2 === 0 ? 129 : 1) || list.children.length !== 128 ||
                            selected() !== (i % 2 === 0 ? undefined : 'row0')) throw new Error('paging or selection did not take effect');
                        if (i >= 2) samples.push(elapsed);
                    }
                    return { samples };
                })().then(done, error => done({ error: error.message }));
            `);
            assert.ok(page.samples, page.error);
            turns[decoder].push(...page.samples);
        }
        report.pageSamples[scale] = turns;
        report.pageToPaint[scale] = Object.fromEntries(Object.entries(turns).map(([name, times]) => [name, { p50: median(times), p95: percentile(times, 95) }]));
    }
    for (const frame of ['/missing-frame', '/out/wasm/incompatible.bin']) {
        await go('/wasm/outline.html?frame=' + frame + '&bundle=' + encodeURIComponent('/snapshot?repo=self&paths=app&history=1'));
        const fallback = await waitFor("return location.pathname === '/index.html' && !!document.querySelector('.code .line')");
        assert.ok(fallback, 'failed frame redirects to the JSON viewer');
    }
    writeFileSync(join(root, 'out/wasm/browser-timing.json'), JSON.stringify(report, null, 2) + '\n');
    for (const [scale, samples] of Object.entries(report.frames))
        for (const [decoder, values] of Object.entries(samples))
            console.log(scale, decoder, 'cold first paint median', median(values.map((x) => x.firstPaintMs)).toFixed(2), 'ms');
    console.log('Page-to-paint', report.pageToPaint, 'and JSON fallback passed');
} finally {
    try { if (session) await request(session, undefined, 'DELETE'); }
    finally { driver.kill(); server.kill(); }
}
