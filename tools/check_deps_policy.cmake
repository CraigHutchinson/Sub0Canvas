# The dependency-reference rule (AGENTS.md "Dependencies"): no raw 40-hex commit SHA is a GIT_TAG; a dependency uses a tag, or `main` while it has none.
# Run by the quick-tier ctest `check_deps_policy`, or by hand:
#   cmake -DREPO=<repo root> -P tools/check_deps_policy.cmake
cmake_minimum_required(VERSION 3.24)
if(NOT REPO)
  set(REPO "${CMAKE_CURRENT_LIST_DIR}/..")
endif()
get_filename_component(REPO "${REPO}" ABSOLUTE)

file(GLOB_RECURSE files "${REPO}/CMakeLists.txt" "${REPO}/cmake/*.cmake" "${REPO}/consumer/*CMakeLists.txt")
set(violations 0)
foreach(file IN LISTS files)
  # Only the repository's own files: not a build tree, nor a hidden folder (CI fetches dependencies into .cache/ inside the checkout). Matched below REPO, so
  # where the checkout itself sits cannot hide it.
  file(RELATIVE_PATH relative "${REPO}" "${file}")
  if(relative MATCHES "(^|/)(build|out|node_modules|\\.[^/]+)/")
    continue()
  endif()
  file(STRINGS "${file}" lines)
  set(number 0)
  foreach(line IN LISTS lines)
    math(EXPR number "${number} + 1")
    string(REGEX REPLACE "#.*$" "" code "${line}")   # a comment may name a SHA
    if(code MATCHES "(GIT_TAG|SUB0_REF_[A-Za-z0-9]+)[ \t]+\"?[0-9a-fA-F]+\"?")
      string(REGEX MATCH "(GIT_TAG|SUB0_REF_[A-Za-z0-9]+)[ \t]+\"?[0-9a-fA-F]+" hit "${code}")
      string(REGEX REPLACE "^[A-Za-z0-9_]+[ \t]+\"?" "" token "${hit}")
      string(LENGTH "${token}" length)
      if(length EQUAL 40)
        message(SEND_ERROR "${file}:${number}: a raw 40-hex GIT_TAG (${token}); use a tag, or main for a dependency with no release")
        math(EXPR violations "${violations} + 1")
      endif()
    endif()
  endforeach()
endforeach()
if(violations GREATER 0)
  message(FATAL_ERROR "check_deps_policy: ${violations} violation(s)")
endif()
message(STATUS "check_deps_policy: ok")
