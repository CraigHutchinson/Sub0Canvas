# Follow-up session: the Canvas viewer as the front door, the backbone of the portal view

**Part of the next milestone, the Canvas backbone** (owner, 2026-12-01: "the next milestone is the Canvas backbone which includes the Canvas Viewer as the
backbone of the portal view"). The squad's side of the whole milestone is its [backbone plan](https://github.com/CraigHutchinson/Sub0Squad/blob/main/docs/sessions/canvas-backbone-adoption.md).

Backlog: item 1. Design (why, and the whole plan across repositories): Sub0Squad's
[canvas-front-door.md](https://github.com/CraigHutchinson/Sub0Squad/blob/main/docs/sessions/canvas-front-door.md). **This brief holds what Sub0Canvas has
left**; if the two lists differ, this one is current. Planned 2026-12-01.

## Goal

The viewer becomes the front door to a workflow: a **shell** that a consumer extends with **data** (pages, panels, view specs, commands, live feeds) and serves
through a **provider**. A reader can follow a chosen worker, see layers drawn by view specs (the task graph among them), and see which links between layers are
stale or broken. Forward only: no loader or fallback for formats from before this. The core stays free of I/O, and the shell names no consumer.

Standing of the plan: it is the viewer part of the next milestone. All eight of the design's owner decisions are answered (2026-12-02; the design, section 11).
Those that shape the items here: the viewer may control runs on loopback (F2, F4), with a new-project panel where the prompt is iterated with a scoping agent session worker
(not yet an item); the consumer's old portal is replaced in F1, so its run, home, evidence and engine views are missing until F2; a person's live position is published by
default, on this machine only, never logged (F5); the first-party squad extension may run script in the shell for development convenience (isolation for third-party and user
script is later, backlog item 21; the extension registry stays data only); where a person looked is not recorded. The rest of the owner's order for other work is not changed by this brief.

## Left

What is built is [the viewer shell](../VIEWER.md). Each item is a change of its own, with its test seen failing first.

| work | needs |
|---|---|
| **Windowing and event-scoped updates:** lists and the code pane draw what is on screen, and one event costs its change rather than a document's whole entries (`createProviderReader`) | until `node tools/k0/run.mjs` reports PASS ([K0.md](../K0.md)) |
| **A pushed channel:** the shell polls every second; another actor's event in 50 ms needs the server to push (R-PIN-8) | Fabric W4 |
| **Replay by frontier:** a pin reopens a cut and offline replay steps by turn and touch; stepping a live source through earlier frontiers is open | nothing |
| **Anchors across several receiving documents** need an explicit binding of each to its source | nothing |
| **Forms for an extension's declared commands**; the one command today is `document.edit` | an extension that declares one |
| **Producer capture:** nothing writes captured text into the growing-text binding; verify an immutable body once across its pages, authorizing each request | [capture and lifetime](capture-and-lifetime.md) |
| **The consumer's pages** (run, home, evidence, engine) and the new-project panel, where a prompt is iterated with a scoping agent | Sub0Squad F1–F5 (SQ0–SQ7) landed 2026-12-13 (viewer shell, concerns layer, controls + scoping preview, `presence@1` + live claims, `resolve` deep links, `?archive=1` archive mode); declarative shell-side command forms remain |

## Done means

The design's phases F1 to F5. On close of each, move what holds into the design documents here and shorten this brief.

## Environment and constraints

[AGENTS.md](../../AGENTS.md) ("Rules"). In particular: no dependencies and no build in the viewer; the library core does no I/O; one implementation of the
store's rules, in C++; one current account of each format; the repository is public.
