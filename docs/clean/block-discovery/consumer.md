# Consumer guide: block discovery

Rule numbers (S#) point into [spec.md](spec.md).

## 1. Choose which blocks carry identity

You need to do nothing: functions in code, headings in Markdown and landmark elements in HTML carry identity, and data files carry none (spec section 5).
To change that, commit `.sub0canvas/config.json` in the repository being read:

```json
{"identity": {"python": ["class", "function"], "yaml": {"kinds": ["property"], "depth": 2}}}
```

With a `route.py` holding `class Route` (a method `load`) and a function `read`, and a `ci.yaml` holding `jobs: build: runs-on`, this gives the blocks
`Route`, `Route.load`, `read`, `jobs` and `jobs/build`. `jobs/build/runs-on` is below the depth.

| you want | write |
|---|---|
| classes as well as functions | `"python": ["class", "function"]` |
| only the top level | `"python": {"depth": 1}` |
| keys of a data file | `"yaml": ["property"]` (add `depth` to a large one) |
| no identities for a language | `"markdown": []` |

The kinds each language offers are in spec section 5. To try a setting before committing it, edit the file and run `snapshot --worktree`:

```bash
sub0canvas snapshot --repo . --worktree -- .
```

**Changing it later is safe to undo.** Blocks the new setting drops are held, not retired, and get their ids back when it takes them in again (S57, S58).
The setting counts from the commit that writes it, in every clone alike.

## 2. Read what a repository declares and where a name is used

```bash
sub0canvas declared --repo .
```

```bash
sub0canvas uses read --repo .
```

`declared` prints one line per function or type: `route.py:2  function  Route.load  def load(self):`, with `-- ` and the first doc line when there is one.
`uses` prints each site as `file:line:column  kind  in <declaration>`, then names the files it could not read reliably. "None found" covers only what a tree
shows (S61 to S63). Both take `--rev`, `--json` and pathspecs after `--`.

To see how much of a repository a grammar reads:

```bash
sub0canvas coverage --repo .
```

## 3. Mark your own regions

In any file's comments:

```js
// #region app.core  loop and timers
function tick() { return 1; }
// #endregion
```

The name is the first word. Views and claims that ask for markers see a `region` node; identities do not change (S39). A wrong marker is reported and makes
no node (S41).

## 4. Call it from C++

```cpp
#include "sub0canvas/blocks.hpp"

const auto& languages = sub0canvas::defaultLanguages();
const auto blocks = languages.outline("engine.cpp", text);                                             // what carries identity by default
const auto folds  = languages.outline("engine.cpp", text, sub0canvas::OutlineDetail::foldTargets);     // what a view can close
```

Check `support` before treating an empty outline as "no blocks": `none` means nothing read it. `partial` means it was recovered from damage (S7, S8).

To apply a document's setting to your own index, validate it first:

```cpp
sub0canvas::IdentityPolicy policy;
policy.kinds["python"] = {"class", "function"};
if (const auto valid = languages.validate(policy); !valid) report(valid.error());
const auto identities = languages.identityOutline("route.py", text, policy);
```

`parseIdentityPolicy` (in `block_index.hpp`) reads the JSON form, and `BlockIndex::setIdentityPolicy` applies it. For a replay of history, set
`RevisionIndex::Options::identity`, or `policyPath` and `readPolicy` to follow a committed file.

## 5. Add a language

Register a provider and how to recognise it, on a copy of the default registry:

```cpp
sub0canvas::Languages mine = sub0canvas::defaultLanguages();
mine.detects("notebook", {".nb"});
mine.add("notebook", std::make_shared<Notebook>(), 1);
```

`Notebook` is an `OutlineProvider`: `name()` returns `notebook@1`, and `outline(text)` returns nodes, or only `embedded` regions with the word each uses.
The registry then reads each region in its own language at your file's lines (S19 to S24); the example in `lib/tests/test_blocks.cpp` reads a notebook's
Python and C++ cells that way. Your duties: never throw, give the same answer for the same text, and raise the version when an answer changes (S66).
Declare `identityKinds()` if a document should be able to choose (S67). Finish registering before any index uses the registry.

A **built-in** language is a change to this repository: pin its grammar in `treesitter/CMakeLists.txt`, ship its licence notice in `treesitter/NOTICES.md`,
add the provider and extensions, set `OutlineNode::separator`, and add its rows to the name table of `lib/tests/test_folding.cpp`. If it replaces another
reader, read the identity reconciliation report (R-BLK-10). Data and markup need a rule for which nodes are worth showing, so a large file is not thousands of
blocks. The licence rule for grammars is in [AGENTS.md](../../../AGENTS.md).

## 6. When something looks wrong

| you see | meaning | do |
|---|---|---|
| `.sub0canvas/config.json: identity.python: 'method' is not a kind it offers` | the setting names a kind the language lacks | use a kind of spec section 5 |
| `.sub0canvas/config.json: not a JSON object` | the file does not parse, often a trailing comma | fix the JSON |
| `snapshot ... the policy before it stays` | an earlier commit holds an unusable setting | nothing, unless that history matters to you |
| no blocks in a data file | data carries none by default | name `property` or `element` |
| a nested Python function is not a block | it belongs to the function around it (S26) | nothing |
| a file read as the wrong language | a content sign or extension decided | check section 3 of the spec; register `detects` or `sign` in your own registry |
| `partial` | the source is damaged there | fix the source; blocks away from the damage are usually kept |
| `markerPartial` | a region marker is unnamed, repeated, stray or crossed | fix the markers |
