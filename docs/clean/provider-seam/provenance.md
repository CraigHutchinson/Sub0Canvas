# Provenance: the provider seam

## 1. Sources covered

| source | used for | covered |
|---|---|---|
| `src/provider.js`, `commands.js`, `local-session.js`, `boot.js`, `index.html` | every rule | whole |
| `src/view.js` | how the reader is polled, committed and refused | the calls of the seam only |
| T1 to T4 | the marks | at the assertions cited |
| `docs/VIEWER.md` "Hosting", "The provider", "Growing text and saved transcripts" | reasons | yes |
| `docs/QUERY.md` "The server and its sessions", "Live scoped event provider", "Live text channels", "Saved transcripts" | what the local server answers | the reader's side; the protocol stays there |
| `docs/REQUIREMENTS.md` R-AUTH-9, 14, R-SRC-7 | status | yes |

Not read: `tools/serve.mjs` and the C++ providers (the server's half), `src/saved-views.mjs` and `src/fold-lab.mjs` (folding).

## 2. Conflicts between sources and the code

| # | where | conflict | settled |
|---|---|---|---|
| C1 | `createRepositoryReader` | `textId` is "the id of what was read", and a working tree's file changed mid-read gave one version's text with another's blocks | fixed in this change: S27, T1 |
| C2 | `docs/VIEWER.md` "Growing text" | "Revoking a declaration or refusing access discards that live text": true of live text, and a refused source stays on the page | spec S12: the owner chose to keep it, marked (DECISIONS section 6); removal as an option is plan P1 |
| C3 | `createRepositoryReader` | a source that gave no content id was answered with the first file it had read | fixed in this change: S26, T1 |
| C4 | `createRepositoryReader` | a file that grew shorter between pages showed the server's page error until clicked again | fixed in this change: S27, T1 |
| C5 | `createProviderReader` | after a refusal, a manifest that named no extensions left the old ones | fixed in this change: S11, T1 |
| C6 | `createHttpProvider` | the local server's guard refusals carried no status, so nothing was withdrawn | fixed in this change: S23, S12, T1 |
| C7 | `src/local-session.js` | a `Request` for another origin was given the token; no caller passed one | fixed in this change: S31, T4 |

## 3. Gaps no source covers

* The shapes of the event provider and the repository source in one place.
* Limits on what the page keeps (plan P2).

## 4. Removal ledger

Carried out:

| old text | replaced by |
|---|---|
| `docs/VIEWER.md` "The provider": the reader's rules | a link to the block; what the native server and the event panel do stays |
| `docs/VIEWER.md` "Growing text and saved transcripts": the feed rules | a link to spec section 3; what the panel shows stays for the viewer shell |
| the comment in `src/provider.js` listing a repository source's functions | a link to spec section 5 |
