// Content ids of the `layered-doc-1` format: a text's id is its git blob id (the same id lib/src/content_id.cpp computes), so a producer, the generators
// and the tests agree on it. CommonJS, like tools/mirror, because tests `require` it. node:crypto only computes bytes: no I/O.
const crypto = require('node:crypto');

/** The git object id of `bytes` (a Buffer) stored as `type` ('blob', 'tree' or 'commit'). */
function gitObjectId(type, bytes) {
    return crypto.createHash('sha1').update(`${type} ${bytes.length}\0`).update(bytes).digest('hex');
}

/** The id of a text: its git blob id over the UTF-8 bytes. */
function blobId(text) {
    return gitObjectId('blob', Buffer.from(text, 'utf8'));
}

/** A turn's entry for one file: its revision number, the producer's name for that revision and its text's id. */
function fileRef(revision, textId) {
    return { revision, revisionId: `r${revision}`, textId };
}

/** The name of a file's text at a revision under `canvas/`: `<path>.r<N>`, with `%` as `%25` and `/` as `%2F` (the library's `revisionFileName`). */
function revisionFileName(path, revision) {
    return `${path.replaceAll('%', '%25').replaceAll('/', '%2F')}.r${revision}`;
}

module.exports = { gitObjectId, blobId, fileRef, revisionFileName };
