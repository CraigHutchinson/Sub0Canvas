# The one table of the family's dependency refs (AGENTS.md "Dependencies"). Included by CMakeLists.txt and consumer/mock_squad/CMakeLists.txt.
# A tag where the repository has one; a raw 40-hex commit SHA only here (tools/check_deps_policy.cmake), with a comment naming the commit and its date.
# Third-party dependencies (simdjson) use a readable tag inline instead. To build against a local checkout instead of a pin, set CPM_<Name>_SOURCE (the override beats the pin).
set(SUB0_PIN_Sub0Platform "v0.2.0")                                    # tag v0.2.0 (b6579c8, 2026-11-24)
set(SUB0_PIN_Sub0Perf "af5953411488674d8f9b85e9ce8687510203c0ac")      # v0.4.0 (af59534, 2026-11-25)
set(SUB0_PIN_Sub0Fabric "73038562dec8e8c80e90670b8fee706d6100156a")    # 2026-11-30, untagged until its v0.1.0: the shared contracts; a TEST-ONLY dependency
set(SUB0_PIN_Sub0Canvas "v0.5.0")                                      # tag v0.5.0: the release the consumer rung fetches when it is not given a source
