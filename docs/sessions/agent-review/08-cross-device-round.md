# Follow-up session: the review round across two clones

Backlog: item 7. Design: [AGENT_REVIEW.md](../../AGENT_REVIEW.md) sections 5 and 6; [AUTHORING.md](../../AUTHORING.md) section 1. Package 08 of
[the agent review work](README.md). Needs packages 06 and 07, and the owner's answer to question 3 there.

## Goal
Show that a comment made in one clone reaches an agent working in another, then close the agent review work.

## Left
Read first: what packages 06 and 07 built, package 06's working notes, `.githooks/pre-push`.

* Two clones and a local bare repository, with explicit refspecs for fetch and push (git's defaults carry none of `refs/sub0canvas/`), without force. Both sides
  comment before either fetches; the agent's inbox shows the late comment; the owner verifies or reopens.
* Only if the owner allows it: first the guard over annotation ref contents, then the real remote.
* Close: the README documents the sync commands; evidence goes to [RESUME.md](../../RESUME.md) and the "As built" paragraphs of AGENT_REVIEW and AUTHORING; remaining
  findings become backlog items; this folder and its working notes are deleted.

## Done means
The round passes as a smoke test over temporary repositories, the owner has run it once, and no document still calls the work planned.

## Environment and constraints
[AGENTS.md](../../../AGENTS.md). Out of scope: the viewer (V1); the scenario runner of AUTHORING section 6 (the round becomes a recorded scenario when that exists, so
keep that on the backlog).
