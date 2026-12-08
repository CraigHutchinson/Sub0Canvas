// A page's half of a command (docs/AUTHORING.md section 3): name the request, have the server prepare it, ask the reader to confirm what it says it will
// do, then do it. A classic script and a CommonJS module.
(function () {
    'use strict';

    /** A name for one request, so that asking again does it once. */
    function requestName() {
        return Array.from(globalThis.crypto.getRandomValues(new Uint8Array(16)), (byte) => byte.toString(16).padStart(2, '0')).join('');
    }

    /** The command that replaces lines `from` to `to` (inclusive) of the text `textId` with `text`. */
    function replaceLines(path, textId, from, to, text) {
        return { schema: 'session-1', op: 'edit', path, base: { textId }, ops: [{ op: 'replaceLines', from, to, with: text }] };
    }

    /**
     * Does `request`, a command of id `command`. `source` has `prepare(command, name, request)` and `run(name, confirmation, request)`;
     * `confirm(summary)` resolves true to go on. The answer, or null when it was not confirmed. A request whose answer was lost is asked again under
     * the same name, which does it once.
     */
    async function perform(source, command, request, confirm, name = requestName()) {
        const { confirmation, summary } = await source.prepare(command, name, request);
        if (!await confirm(summary)) return null;
        try {
            return await source.run(name, confirmation, request);
        } catch (error) {
            if (error.code) throw error;   // the server answered: it refused
            return source.run(name, confirmation, request);
        }
    }

    const commands = { requestName, replaceLines, perform };
    if (typeof module === 'object' && module.exports) module.exports = commands;
    else window.S0Commands = commands;
}());
