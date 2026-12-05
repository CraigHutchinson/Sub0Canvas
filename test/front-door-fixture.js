'use strict';

const { execFileSync } = require('node:child_process');
const fs = require('node:fs');
const path = require('node:path');
const { blobId, fileRef } = require('../tools/format/layered_doc.js');
const scenario = require('../fixtures/front-door/scenario.json');

function createFrontDoorFixture(exe, directory) {
    const root = path.join(directory, 'scopes');
    const feeds = path.join(directory, 'feeds');
    const archive = path.join(directory, 'archive');
    const segmentDir = path.join(root, scenario.scope);
    const snapshotFile = path.join(directory, 'snapshot.json');
    for (const dir of [segmentDir, path.join(root, '.canvas-scopes'), feeds]) fs.mkdirSync(dir, { recursive: true });

    const run = (...args) => execFileSync(exe, ['scope', ...args], { encoding: 'utf8' }).trim();
    const { capture } = scenario;
    const feed = { key: capture.key, subject: capture.key, label: capture.title, phase: 'waiting' };
    function announce() {
        const staging = path.join(feeds, 'next.json');
        fs.writeFileSync(staging, JSON.stringify([feed]));
        fs.renameSync(staging, path.join(feeds, 'feeds.json'));
    }
    announce();

    function append(lane, lamport, kind, subject, payload) {
        const segment = path.join(segmentDir, lane + '.ndjson');
        if (!fs.existsSync(segment)) {
            fs.writeFileSync(segment, JSON.stringify({ schema: 'canvas-events-1', document: scenario.document, scope: scenario.scope }) + '\n');
        }
        const event = { writer: { namespace: scenario.scope, writer: lane }, lamport, kind, subject, payload };
        fs.appendFileSync(segment, JSON.stringify(event) + '\n');
    }

    function advance(stage) {
        const { revision, touches } = scenario.stages[stage - 1];
        const texts = {
            [scenario.codePath]: `int route() { return ${revision}; }\n`,
            [scenario.testPath]: `int check() { return ${revision * 10}; }\n`,
        };
        const files = Object.fromEntries(Object.entries(texts).map(([name, text]) => [name, fileRef(revision, blobId(text))]));
        const byId = Object.fromEntries(Object.values(texts).map((text) => [blobId(text), text]));
        const turn = { schema: 'layered-doc-1', turn: 1, files, blocks: [], texts: byId, layers: {}, eventsFrom: 0 };
        fs.writeFileSync(snapshotFile, JSON.stringify([{ path: `${scenario.document}/layers/turn-1.json`, text: JSON.stringify(turn) }]));
        const sourceVersion = run('publish-source', root, scenario.scope, snapshotFile);
        for (const { lane, clock } of touches) {
            const changed = lane === 'developer' ? scenario.codePath : scenario.testPath;
            const target = { document: scenario.document, path: changed, revision: `r${revision}`, sourceDocument: 'source', sourceVersion };
            append(lane, clock, 'activity.touch@1', changed, {
                actor: { kind: 'agent', id: lane }, conversation: { part: lane, attempt: 1 }, part: lane,
                attempt: 1, verb: stage === 3 ? 'edit' : 'read', outcome: stage === 3 ? 'committed' : 'served', targets: [target],
            });
        }
        if (stage === 1) {
            fs.writeFileSync(path.join(feeds, 'thinking'), capture.thinking);
            Object.assign(feed, { phase: 'thinking', thinking: { file: 'thinking', start: 0 } });
            announce();
        }
        if (stage === 4) {
            append('policy', 1, 'item.put@1', 'review/hidden', { layer: 'review', title: 'Private fixture note' });
            append('policy', 2, 'item.tag@1', 'review/hidden', { tag: 'private/fixture' });
        }
    }

    function body(text) {
        const id = blobId(text);
        const dir = path.join(root, '.bodies', id.slice(0, 2));
        fs.mkdirSync(dir, { recursive: true });
        fs.writeFileSync(path.join(dir, id.slice(2)), text);
        return id;
    }

    function finish() {
        const thinkingTextId = body(capture.thinking);
        const answerTextId = body(capture.answer);
        append('capture', 1, 'item.put@1', capture.key, {
            layer: 'control', kind: 'transcript', title: capture.title, data: { thinkingTextId, answerTextId },
        });
        fs.writeFileSync(path.join(feeds, 'answer'), capture.answer);
        Object.assign(feed, { phase: 'ended', answer: { file: 'answer', start: 0 }, record: {
            key: capture.key, document: scenario.document, layer: 'control',
        } });
        announce();
        run('seal', root, scenario.scope);
        run('archive', root, scenario.scope, archive, '--body', thinkingTextId, '--body', answerTextId);
    }

    return {
        advance, finish, append,
        replay: () => [{ path: 'route/canvas-replay.json', text: run('replay', archive) }],
        environment: {
            SUB0CANVAS_SCOPE_ROOT: root, SUB0CANVAS_LIVE_SOURCE_SCOPE: scenario.scope, SUB0CANVAS_LIVE_FEEDS: feeds, SUB0CANVAS_ARCHIVE: archive,
        },
    };
}

module.exports = { createFrontDoorFixture, scenario };
