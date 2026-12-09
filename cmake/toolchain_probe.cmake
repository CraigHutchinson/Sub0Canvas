# Script mode (cmake -P) run by the sub0canvas_toolchain_check target: compiles one C and one C++ probe with the build's compilers and fails
# the build, naming the compiler's bin directory, when either cannot run. Inputs: -DC_COMPILER -DCXX_COMPILER -DPROBE_DIR.

file(MAKE_DIRECTORY "${PROBE_DIR}")
file(WRITE "${PROBE_DIR}/probe.c" "int sub0canvas_probe(void) { return 0; }\n")
file(WRITE "${PROBE_DIR}/probe.cpp" "int sub0canvas_probe() { return 0; }\n")

set(failures "")
set(binDirs "")
foreach(lang IN ITEMS C CXX)
  if(lang STREQUAL "C")
    set(compiler "${C_COMPILER}")
    set(source "probe.c")
  else()
    set(compiler "${CXX_COMPILER}")
    set(source "probe.cpp")
  endif()
  execute_process(COMMAND "${compiler}" -c ${source} -o probe_${lang}.o
    WORKING_DIRECTORY "${PROBE_DIR}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
    OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT result EQUAL 0)
    get_filename_component(binDir "${compiler}" DIRECTORY)
    list(APPEND binDirs "${binDir}")
    string(STRIP "${err}" err)
    if(err STREQUAL "")
      set(err "(no output from the compiler)")
    endif()
    string(APPEND failures "  ${lang}: ${compiler} exited ${result}: ${err}\n")
  endif()
endforeach()

if(failures)
  list(REMOVE_DUPLICATES binDirs)
  message(FATAL_ERROR
    "sub0canvas toolchain check failed: the compiler cannot run its back end.\n${failures}"
    "Put the compiler's bin directory first on PATH and build again: ${binDirs}")
endif()
