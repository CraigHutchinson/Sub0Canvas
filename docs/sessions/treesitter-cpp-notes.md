# Working notes: the C and C++ tree-sitter provider

Brief: [treesitter-language-rollout.md](treesitter-language-rollout.md) steps 0 to 2. Deleted at close.

## Work done

* Engine: leading targets are language data (`LeadingSyntax`, `kPythonLeading`, `kCFamilyLeading` in `outline_targets.hpp`) in place of a `bool python`.
  The per-language provider headers folded into `treesitter_engine.hpp`; `namedChild` moved from the CMake projection into the engine.

## Defects and smells met

## Unproven
