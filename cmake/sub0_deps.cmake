# The one table of the family's dependency refs (AGENTS.md "Dependencies"). Included by CMakeLists.txt and consumer/mock_squad/CMakeLists.txt.
# During development (owner, 2026-12-02): a tag where the dependency has a release to use, `main` where it has none, so a fresh build checks the latest; never a
# commit SHA (tools/check_deps_policy.cmake). A production release pins tags. A `main` entry is added with NO_CACHE, so each new build directory fetches the latest.
# To build against a local checkout, set CPM_<Name>_SOURCE (it beats the ref). Third-party dependencies (simdjson) use a readable tag inline instead.
set(SUB0_REF_Sub0Platform "main")    # its process runner with piped input has no release yet
set(SUB0_REF_Sub0Perf "v0.4.0")
set(SUB0_REF_Sub0Fabric "main")      # untagged until its v0.1.0: the shared contracts; a TEST-ONLY dependency
set(SUB0_REF_Sub0Canvas "v0.6.2")    # the release the consumer rung fetches when it is not given a source
