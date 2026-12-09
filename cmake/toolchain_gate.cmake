# A build-time gate on the C and C++ compilers. Every library and executable target depends on `sub0canvas_toolchain_check`, which runs
# cmake/toolchain_probe.cmake: a failing compiler stops the build with the directory to put on PATH, instead of a bare "FAILED" per object.
# Why: MSYS2 gcc starts cc1 and cc1plus, whose DLLs load only from the toolchain's bin directory on PATH. Without it the loader fails before the
# back end runs and gcc exits 1 with no message (reproduced 2026-12-08). Gating at build time matters because the build may run from a shell
# other than the one that configured it. MSVC and other drivers take other command lines, so the gate is not added for them.

function(sub0canvas_toolchain_gate)
  if(MSVC OR NOT CMAKE_C_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$" OR NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
    return()
  endif()
  add_custom_target(sub0canvas_toolchain_check
    COMMAND ${CMAKE_COMMAND}
            -DC_COMPILER=${CMAKE_C_COMPILER}
            -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
            -DPROBE_DIR=${CMAKE_BINARY_DIR}/toolchain_probe
            -P ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/toolchain_probe.cmake
    VERBATIM)
  sub0canvas_gate_directory(${CMAKE_CURRENT_SOURCE_DIR})
endfunction()

# Targets created after this call are not gated, so call it after the last add_subdirectory().
function(sub0canvas_gate_directory dir)
  get_property(targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
  foreach(target IN LISTS targets)
    if(target STREQUAL sub0canvas_toolchain_check)
      continue()
    endif()
    get_target_property(type ${target} TYPE)
    if(type MATCHES "_LIBRARY$|^EXECUTABLE$" AND NOT type STREQUAL "INTERFACE_LIBRARY")
      add_dependencies(${target} sub0canvas_toolchain_check)
    endif()
  endforeach()
  get_property(subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
  foreach(subdir IN LISTS subdirs)
    sub0canvas_gate_directory(${subdir})
  endforeach()
endfunction()
