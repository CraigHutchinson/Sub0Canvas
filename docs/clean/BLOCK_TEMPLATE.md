# Block template

Copy the directory `views-and-extensions/` as a model; keep the file names and the order of sections. Replace the content, not the shape.

**README.md**: one paragraph of purpose; a rules line (*specified*, *built*, *planned* counts); a table of the other five files; the code and test paths the block owns; a **Known issues** section ([WORKFLOW.md](WORKFLOW.md) 1.2).

**spec.md**: normative. Numbered rules (`S1`, `S2`, ...) so a test or review can cite one. Each rule carries a mark: `[specified]`, `[built: <test>]` or `[planned]`.
Sections: vocabulary, data forms, behaviour, limits and budgets, errors and refusals, compatibility. No rationale.

**consumer.md**: tasks in the order a consumer meets them (author, host, provide, diagnose). Every example is a runnable fixture or quoted from a test.
States what is not supported, and what to use instead.

**design.md**: the parts and their responsibilities, the data flow, decisions with the alternatives rejected and why, known limits, risks. No task lists.

**plan.md**: open work only, ordered, each with the test to be seen failing first and the dependency. Nothing done stays here.

**provenance.md**: (1) sources covered, with the sections used; (2) conflicts between sources and the code, and which way each was settled; (3) gaps no source covers;
(4) the removal ledger, quantitative: one row per old text that may go once the block is accepted — `| old text still standing | lines | remove when | replaced by | log home |`.
`lines` is the old text's line count when ledgered; `log home` names where a decision-log or status copy of the topic lives after step 14 (WORKFLOW.md step 7e), or `-`.
A row not carried out within the next two captures after acceptance becomes a BACKLOG item (WORKFLOW.md step 14).
