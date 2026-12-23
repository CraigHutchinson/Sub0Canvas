# The oldest compiler the sources build with (docs/TESTING.md, "The toolchain floor"): said at configure time, not by a missing header half way through a build.
# Run as a script (-DCOMPILER_ID=GNU -DCOMPILER_VERSION=13.2 -P) it checks those values.
if(CMAKE_SCRIPT_MODE_FILE)
  set(CMAKE_CXX_COMPILER_ID "${COMPILER_ID}")
  set(CMAKE_CXX_COMPILER_VERSION "${COMPILER_VERSION}")
endif()
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 14)
  message(FATAL_ERROR "Sub0Canvas needs GCC 14 or newer (std::print, std::format); this is GCC ${CMAKE_CXX_COMPILER_VERSION}")
endif()
