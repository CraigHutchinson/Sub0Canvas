# Folding prior art (searched 2026-12-02)

Record moved out of [FOLDING.md](../../FOLDING.md) section 10 on 2026-12-11 (P2-A4). Dated search notes; nothing here is normative. The elision-syntax comparison it informs is FOLDING.md section 5, still live for F7.

**Our own spikes (Sub0Squad).** The first slice (commit `367194e`, 2026-11-11, its `docs/FOLDED_VIEWS.md` of that commit) took the budgeted outline from
Aider's repository map, the window with an explicit move request from SWE-agent, and expand-on-demand from editor folding. A later smoke run saw the same ranges
read again and again and a fold marker copied into a search edit; reads now stay open in the view.

The syntax comparison (its `docs/sessions/canvas-reasoning-workflow.md`, "Folded source syntax experiment"; **one seed, one model, and the marker and the read
command changed together**, so it decides nothing about either alone):

| display | behaviour | read replies | prompt tokens | generated tokens |
|---|---|---:|---:|---:|
| `... (N lines folded: a-b; name)` | 16/16, on the second candidate | 2 | 34,713 | 4,223 |
| `... B5 ...` | 15/16 | 0 | 32,666 | 5,074 |
| `...(B5@5lines)...` | 15/16 | 0 | 31,299 | 4,933 |

For [FOLDING.md section 5](../../FOLDING.md#5-elision-syntax-three-candidates-one-example): the short-id arms saved prompt tokens and their workers **never asked to expand**. So the comparison must vary the marker with the request
wording fixed, and count requests made, not only tokens. Its first compact run silently measured the standard arm because the switch did not reach the worker:
each arm must be checked in the view actually sent.

**Public work** (web pages read by a small search agent; not re-checked here):
* [Aider's repository map](https://aider.chat/docs/repomap.html): ranked definitions and signatures sized to a token budget.
* [LSP 3.17 `FoldingRange`](https://microsoft.github.io/language-server-protocol/specifications/lsp/3.17/specification/): ranges with a kind (comment,
  imports, region) and an optional `collapsedText`, a ready shape for folds returned as data (section 6).
* [SWE-agent](https://arxiv.org/abs/2405.15793) (abstract only read) and [SWE-Pruner](https://arxiv.org/abs/2601.16746) (abstract only; learned pruning, not
  skeletons).
* No published comparison of elision markers, of detail levels against a token budget, or of models copying markers into edits was found. The search was short:
  that is not proof there is none.
