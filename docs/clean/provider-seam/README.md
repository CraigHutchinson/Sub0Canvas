# Provider seam

How the viewer gets what it shows: the functions a source supplies, the checks the page makes on its replies, and the page's half of a command. A host that
implements them needs no other part of the viewer.

| file | holds |
|---|---|
| [spec.md](spec.md) | what is promised, rules S1 to S31 |
| [consumer.md](consumer.md) | how to supply a source, with examples |
| [design.md](design.md) | the parts, the decisions and the limits |
| [plan.md](plan.md) | what is left |
| [provenance.md](provenance.md) | the old sources and what may be removed |

## Known issues

* **A source the reader may no longer see stays readable on the page**, marked as such, until it is read again or replaced; removing it at once is not offered ([plan](plan.md) P1).
* **The page's memory only grows** with the files opened and the live text received (P2).
* **Without `changes` a source is read once** (S9, by design).
* **The source's fold call takes documents with their texts, not a root** (S25 reads folders and blocks page by page; `fold` is for a file already read). A project
  fold must list a folder, never read the bodies of a closed one ([FOLDING.md](../../FOLDING.md) 11.6); the call takes the root and no documents.
* **An edit whose answer was lost can be reported as refused** though it was made, when the server also closed the session in between (P5).

**Owns (code):** `src/provider.js`, `src/commands.js`, `src/local-session.js`, `src/boot.js`.
**Tests:** `test/provider.test.js`, `test/commands.test.js`, and the provider cases of `test/view-shell.test.js` and `test/serve.test.js`.
**Depends on:** the query protocol and the local server ([QUERY.md](../../QUERY.md)), not yet captured. **Used by:** the viewer shell (not yet captured);
[views and extensions](../views-and-extensions/README.md) for contributions.
