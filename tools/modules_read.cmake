# Reads cmake/modules.cmake in script mode, for tools/check_modules.cmake and tools/area_gate.cmake. Needs REPO. Sets MODULES (in declaration order) and,
# per module m: M_<m>_SOURCES, M_<m>_HEADERS, M_<m>_DEPENDS, M_<m>_TESTS, M_<m>_TEST_DEPENDS, M_<m>_BENCH, and M_<m>_CLOSURE (itself and all it depends on, "protocol" included).
# Absolute: a file(GLOB) over a relative path finds nothing in script mode, and a check over nothing passes.
get_filename_component(REPO "${REPO}" ABSOLUTE)
set(MODULES "")
macro(sub0canvas_module name)
  cmake_parse_arguments(P "" "" "SOURCES;HEADERS;DEPENDS;TESTS;TEST_DEPENDS;BENCH;EXTERNAL" ${ARGN})
  list(APPEND MODULES ${name})
  foreach(field SOURCES HEADERS DEPENDS TESTS TEST_DEPENDS BENCH)
    set(M_${name}_${field} "${P_${field}}")
  endforeach()
  set(M_${name}_CLOSURE ${name})
  foreach(dep IN LISTS P_DEPENDS)
    if(dep STREQUAL "protocol")
      list(APPEND M_${name}_CLOSURE protocol)
    elseif(DEFINED M_${dep}_CLOSURE)
      list(APPEND M_${name}_CLOSURE ${M_${dep}_CLOSURE})
    else()
      # A module is declared after what it depends on, which is also why there can be no cycle.
      message(FATAL_ERROR "modules.cmake: '${name}' depends on '${dep}', which is not declared above it")
    endif()
  endforeach()
  list(REMOVE_DUPLICATES M_${name}_CLOSURE)
endmacro()
# The tests that belong to no library module: those of app/ (area "app"), and those of the bench's helper and the optional reflection check.
set(APP_TESTS test_file_log test_body_store test_scope_dir test_scope_archive test_git_source test_browse_query test_serve test_edit_scenario test_worktree_write test_workspace_browse test_cli_util test_filesystem_source test_desktop test_git_ref_log test_fabric_contract test_review_cli)
set(OTHER_TESTS test_rng test_protocol_reflection)
include(${REPO}/cmake/modules.cmake)
