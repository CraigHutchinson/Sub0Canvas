# Follow-up session: dependency license registry

Backlog item 24.

## Goal

Generate a third-party license registry, release notices and an SPDX software bill of materials (SBOM) from one inventory of the dependencies used by each build.
Run a CI check that brings new or changed license evidence to review.

## Tooling check

- [CPM.cmake](https://github.com/cpm-cmake/CPM.cmake#usage) exposes dependency source paths and can generate a package lock. Its companion
  [CPMLicenses.cmake](https://github.com/cpm-cmake/CPMLicenses.cmake#usage) collects files named with a `LICENSE` or `LICENCE` prefix from CPM source trees
  and warns on missing files. Try it as a notice collector against the cases below. The registry also needs SPDX expressions, other notice files, build
  usage and evidence for system packages such as Qt.
- [CMake's native SBOM export](https://cmake.org/cmake/help/latest/command/install.html#sbom) arrived in 4.5 and consumes declared target metadata.
  Canvas requires CMake 3.24, so keep the first implementation compatible with that baseline and revisit native export if the minimum rises.
- [ScanCode Toolkit](https://scancode-toolkit.readthedocs.io/en/stable/explanation/scancode-license-detection.html) can identify license expressions
  and return source evidence for CI. Evaluate it against a small fixture set before adding a scanner. Route ambiguous or conflicting findings and
  redistribution decisions to human review.

## Left

1. Inventory the actual versions of direct and transitive dependencies in each supported build configuration. Record source, resolved revision or package
   version, build or distribution use, SPDX expression and the paths and hashes of supporting license and notice files. Use CPM's existing resolution
   data for source packages, including `DOWNLOAD_ONLY` packages. Add evidence for `find_package` imports, vendored code and viewer packages resolved
   outside CMake where they form part of a build or distribution. Keep declared references consistent with the repository's dependency policy.
2. Generate the registry, SPDX SBOM and per-release notices from that inventory. Check the generated Tree-sitter attributions against the
   [current notices](../../treesitter/NOTICES.md) and reuse the generator for the [further grammars](../clean/block-discovery/plan.md) once parity is proved.
   Preserve each upstream attribution if identical license text is emitted once.
3. Gate missing evidence, unknown or conflicting SPDX expressions, changes to approved evidence and omissions from distribution notices. Keep any reviewed
   exceptions in version control, tied to the package revision or evidence hash and the relevant distribution.

## Done means

- The inventory covers the default build and one optional viewer build, including a system package. With tests enabled, it records the C and C++ grammar
  fixtures as test dependencies until promoted. The release notices cover the statically linked Tree-sitter runtime and the Python and CMake grammars.
- Re-running a configuration produces equivalent inventory and notices without machine-specific paths. Tests demonstrate that missing or changed license
  text triggers review and that test-only dependencies stay out of release notices.
- CI can run the check independently of a regular developer build. The repository documents how to review and regenerate the outputs on dependency updates.

## Environment and constraints

Use the repository's out-of-tree CMake workflow. Get approval before fetching or installing new license tooling. Reuse the existing dependency declarations
and any package metadata available from the build.
