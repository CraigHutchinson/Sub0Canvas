# Working notes: the C and C++ tree-sitter provider

Brief: [treesitter-language-rollout.md](treesitter-language-rollout.md) steps 0 to 2. Deleted at close.

## Work done

* Engine: leading targets are language data (`LeadingSyntax`, `kPythonLeading`, `kCFamilyLeading` in `outline_targets.hpp`) in place of a `bool python`.
  The per-language provider headers folded into `treesitter_engine.hpp`; `namedChild` moved from the CMake projection into the engine.
* The C-family provider moved from `lib/tests` into the blocks module; the C and C++ grammars build into `sub0canvas_treesitter_c` with the others, and the
  test-only `sub0canvas_treesitter_c_family` target is gone.
* Naming: template scopes without arguments, conversion operators without parameters, access sections only inside a class body (a base clause's `public`
  was read as a section).
* Preprocessor: declaration macros before a declarator are not damage; class macros (`class EXPORT_API Widget : public Base {`) and directives the grammar
  cannot place are overwritten with spaces and the text parsed again.
* Partial: only errors that can change which blocks exist or where they end (DECISIONS.md section 9). 113 of 503 sample files were partial under "any
  error"; 14 are now.

## Defects and smells met

* `.h` is detected as C, which the C grammar cannot read for C++ headers: 1,263 unplaced identities on the private sample against 414 with `.h` as C++.
  The switch maps it to C++ (DECISIONS.md section 9).
* The base-clause `public` phantom access section existed in the test-only candidate.
* `qualifiedName` asks each node for its parent repeatedly (`ts_node_parent` walks down from the root): quadratic in nesting depth per block. Not measured as
  a cost; the projection is about a quarter of the provider's time.
* Many `TEST(Suite, Name)` blocks in one file all get the name `TEST`, as under `braces@5`; the address grammar then needs ordinals.

## Unproven

* The default registry switch: `test_golden_replay` fails ten checks with C and C++ registered, as before; the real re-capture is the owner's gate.
* Layer items attached to unplaced identities: none exist on the corpora measured, so nothing was checked.
* Sub0Squad's tests with the provider registered.
* Incremental reparsing; memory beyond the one retained tree per thread.
