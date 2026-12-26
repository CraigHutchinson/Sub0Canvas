cmake_minimum_required(VERSION 3.24)
# Sub0Canvas: the layered document's C++ library (lib/) beside its static viewer (index.html, src/*.js). The viewer has no build step; this file builds
# only the library and its tests. Sub0Squad consumes the library through CPM (CPMAddPackage NAME Sub0Canvas), following `main` until production.
project(sub0canvas VERSION 0.6.4 LANGUAGES C CXX)

set(SUB0CANVAS_TOP_LEVEL OFF)
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  set(SUB0CANVAS_TOP_LEVEL ON)
endif()
option(SUB0CANVAS_BUILD_IO "Build the native Git source and file log" ${SUB0CANVAS_TOP_LEVEL})
option(SUB0CANVAS_BUILD_CLI "Build the sub0canvas CLI executable" ${SUB0CANVAS_TOP_LEVEL})
option(SUB0CANVAS_BUILD_DESKTOP "Build the optional Qt 6 desktop Git viewer" OFF)
option(SUB0CANVAS_BUILD_PYTHON "Build the optional native Python browse package" OFF)
if(SUB0CANVAS_BUILD_PYTHON)
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()
option(SUB0CANVAS_USE_LIBGIT2 "Build the optional read-only libgit2 Git adapter" OFF)
option(SUB0CANVAS_BUILD_TESTING "Build Sub0Canvas's tests" ${SUB0CANVAS_TOP_LEVEL})
option(SUB0CANVAS_BUILD_BENCHMARKS "Build the scale harness (bench/): the synthetic corpus generator and the benchmarks (Sub0Canvas_Bench)" ${SUB0CANVAS_TOP_LEVEL})

option(SUB0CANVAS_VERIFY_REFLECTION "Verify native protocol records with C++26 reflection" OFF)
if(SUB0CANVAS_VERIFY_REFLECTION)
  if(CMAKE_VERSION VERSION_LESS 3.25)
    message(FATAL_ERROR "SUB0CANVAS_VERIFY_REFLECTION requires CMake 3.25 or newer for C++26.")
  endif()
  set(reflectionDefault "")
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set(reflectionDefault "-freflection")
  endif()
  set(SUB0CANVAS_REFLECTION_FLAGS "${reflectionDefault}" CACHE STRING "Compiler flags for the C++26 reflection verifier")
  separate_arguments(reflectionFlags NATIVE_COMMAND "${SUB0CANVAS_REFLECTION_FLAGS}")
  include(cmake/protocol_reflection.cmake)
  sub0canvas_check_protocol_reflection()
endif()

if(SUB0CANVAS_TOP_LEVEL)
  set(CMAKE_CXX_STANDARD 23)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  set(CMAKE_CXX_EXTENSIONS OFF)
  set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
  include(${CMAKE_CURRENT_LIST_DIR}/cmake/print_link.cmake)   # std::println links on every toolchain
endif()

# simdjson (the JSON writer behind the interchange files; kept out of public headers). A consumer that already has it (Sub0Squad) is not given a second.
if(NOT TARGET simdjson::simdjson)
  include(${CMAKE_CURRENT_LIST_DIR}/cmake/get_cpm.cmake)
  CPMAddPackage(NAME simdjson
    GIT_REPOSITORY https://github.com/simdjson/simdjson.git
    GIT_TAG v5.5.0   # third party: a readable tag (the version Sub0Squad uses)
    OPTIONS "SIMDJSON_DEVELOPER_MODE OFF")
endif()

if(MSVC)
  set(SUB0CANVAS_STRICT /W3 /WX /utf-8 /external:anglebrackets /external:W0)
  set(SUB0CANVAS_TEST_DEBUG /Z7)
else()
  set(SUB0CANVAS_STRICT -Wall -Wextra -Werror)
  set(SUB0CANVAS_TEST_DEBUG -g)
endif()
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  # As in Sub0Squad: GCC 15's -Warray-bounds fires inside simdjson's json_escape.h after inlining, and -Wformat-truncation on small line-number buffers.
  list(APPEND SUB0CANVAS_STRICT -Wno-error=array-bounds -Wno-error=format-truncation)
endif()

# Transport-independent record and frame primitives, kept separate for possible extraction.
add_subdirectory(protocol)
add_subdirectory(treesitter)

# The library, as modules: cmake/modules.cmake lists them, their files and what each may use (docs/MODULES.md). Each is a target of its own;
# sub0canvas::sub0canvas, what a consumer links, is all of them.
include(${CMAKE_CURRENT_LIST_DIR}/cmake/module_targets.cmake)

if(SUB0CANVAS_VERIFY_REFLECTION)
  add_library(sub0canvas_protocol_reflection OBJECT lib/tests/test_protocol_reflection.cpp)
  set_target_properties(sub0canvas_protocol_reflection PROPERTIES CXX_STANDARD 26 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
  target_include_directories(sub0canvas_protocol_reflection PRIVATE lib/src lib/internal protocol)
  target_compile_options(sub0canvas_protocol_reflection PRIVATE ${SUB0CANVAS_STRICT} ${reflectionFlags})
  target_link_libraries(sub0canvas_protocol_reflection PRIVATE sub0canvas_protocol)
  add_dependencies(sub0canvas_table_reader sub0canvas_protocol_reflection)
endif()

# The command line (app/): the I/O the pure library may not do, such as reading a git repository for `sub0canvas snapshot`.
# The Git source and the file log (app/) are also available to a native host embedding the backend.
if(SUB0CANVAS_TOP_LEVEL OR SUB0CANVAS_BUILD_TESTING OR SUB0CANVAS_BUILD_IO OR SUB0CANVAS_BUILD_CLI OR SUB0CANVAS_BUILD_DESKTOP OR SUB0CANVAS_BUILD_PYTHON)
  # Sub0Platform: the tools in app/ take its file lock and process runner, and the tests its check helper (sub0platform/testing/check.hpp). The library itself links neither. The
  # ref is in cmake/sub0_deps.cmake; CPM_Sub0Platform_SOURCE (a local checkout) overrides it.
  if(NOT TARGET Sub0Platform::sub0platform)
    include(${CMAKE_CURRENT_LIST_DIR}/cmake/get_cpm.cmake)
    include(${CMAKE_CURRENT_LIST_DIR}/cmake/sub0_deps.cmake)
    CPMAddPackage(NAME Sub0Platform
      GIT_REPOSITORY https://github.com/CraigHutchinson/Sub0Platform.git
      GIT_TAG ${SUB0_REF_Sub0Platform}
      SOURCE_SUBDIR cpp
      NO_CACHE TRUE)
  endif()
  add_library(sub0canvas_io STATIC app/browse_query.cpp app/browse_session.cpp app/catalog_host.cpp app/cli_util.cpp app/document_config.cpp app/document_editor.cpp app/event_log_codec.cpp app/event_pin.cpp app/event_provider.cpp app/file_body_store.cpp app/file_log.cpp app/filesystem_source.cpp app/fold_tool.cpp app/git_ref_document.cpp
              app/git_reader.cpp app/git_ref_log.cpp app/git_source.cpp app/live_text.cpp app/review_host.cpp app/scope_archive.cpp app/scope_dir.cpp app/serve_host.cpp app/serve_loop.cpp app/source_publication.cpp app/source_placement.cpp app/workspace_browse.cpp app/worktree_tip.cpp app/worktree_write.cpp)
  add_library(sub0canvas::io ALIAS sub0canvas_io)
  target_compile_features(sub0canvas_io PUBLIC cxx_std_23)
  target_include_directories(sub0canvas_io PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/app PRIVATE lib/internal)
  target_compile_options(sub0canvas_io PRIVATE ${SUB0CANVAS_STRICT})
  target_link_libraries(sub0canvas_io PUBLIC sub0canvas Sub0Platform::sub0platform PRIVATE simdjson::simdjson)
  target_compile_definitions(sub0canvas_io PRIVATE SUB0CANVAS_VERSION="${PROJECT_VERSION}")
  if(SUB0CANVAS_USE_LIBGIT2)
    include(${CMAKE_CURRENT_LIST_DIR}/cmake/get_cpm.cmake)
    CPMAddPackage(NAME libgit2
      GITHUB_REPOSITORY libgit2/libgit2
      GIT_TAG v1.9.8
      OPTIONS "BUILD_SHARED_LIBS OFF" "BUILD_TESTS OFF" "BUILD_CLI OFF" "BUILD_EXAMPLES OFF"
              "USE_HTTPS OFF" "USE_SSH OFF" "USE_NSEC OFF")
    target_compile_definitions(sub0canvas_io PUBLIC SUB0CANVAS_HAS_LIBGIT2=1)
    target_include_directories(sub0canvas_io SYSTEM PRIVATE "${libgit2_SOURCE_DIR}/include" "${libgit2_BINARY_DIR}/gen_headers")
    target_link_libraries(sub0canvas_io PRIVATE libgit2package)
  endif()
endif()
if(SUB0CANVAS_BUILD_CLI)
  add_executable(sub0canvas_app app/sub0canvas.cpp app/history.cpp app/serve.cpp app/coverage.cpp app/names.cpp app/fold.cpp app/review_cli.cpp app/scope_cli.cpp app/edit_cli.cpp)
  set_target_properties(sub0canvas_app PROPERTIES OUTPUT_NAME sub0canvas)
  target_compile_options(sub0canvas_app PRIVATE ${SUB0CANVAS_STRICT})
  target_include_directories(sub0canvas_app PRIVATE lib/internal)
  target_link_libraries(sub0canvas_app PRIVATE sub0canvas sub0canvas_io simdjson::simdjson)
endif()

if(SUB0CANVAS_BUILD_DESKTOP)
  find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS app/desktop.qss)
  file(READ app/desktop.qss SUB0CANVAS_DESKTOP_STYLE)
  configure_file(app/desktop_style.hpp.in desktop_style.hpp @ONLY)
  add_library(sub0canvas_desktop_ui STATIC app/desktop_viewer.cpp)
  target_include_directories(sub0canvas_desktop_ui PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
  target_link_libraries(sub0canvas_desktop_ui PUBLIC sub0canvas::io Qt6::Widgets)
  target_compile_options(sub0canvas_desktop_ui PRIVATE ${SUB0CANVAS_STRICT})
  add_executable(sub0canvas_desktop app/desktop_main.cpp)
  target_link_libraries(sub0canvas_desktop PRIVATE sub0canvas_desktop_ui)
  target_compile_options(sub0canvas_desktop PRIVATE ${SUB0CANVAS_STRICT})
  set_target_properties(sub0canvas_desktop PROPERTIES OUTPUT_NAME sub0canvas-desktop)
endif()

if(SUB0CANVAS_BUILD_PYTHON)
  find_package(Python 3.10 REQUIRED COMPONENTS Interpreter Development.Module)
  find_package(pybind11 3.0.1 CONFIG REQUIRED)
  pybind11_add_module(sub0canvas_python MODULE python/browse_module.cpp)
  target_link_libraries(sub0canvas_python PRIVATE sub0canvas::io)
  target_compile_options(sub0canvas_python PRIVATE ${SUB0CANVAS_STRICT})
  set(pythonPackageDir "${CMAKE_CURRENT_BINARY_DIR}/python/sub0canvas")
  set_target_properties(sub0canvas_python PROPERTIES OUTPUT_NAME _browse
    LIBRARY_OUTPUT_DIRECTORY "${pythonPackageDir}$<0:>" RUNTIME_OUTPUT_DIRECTORY "${pythonPackageDir}$<0:>")
  foreach(source __init__.py __main__.py viewer.py walk.py selection_panel.py)
    configure_file("python/sub0canvas/${source}" "${pythonPackageDir}/${source}" COPYONLY)
    install(FILES "python/sub0canvas/${source}" DESTINATION sub0canvas COMPONENT python)
  endforeach()
  configure_file(app/desktop.qss "${pythonPackageDir}/desktop.qss" COPYONLY)
  install(FILES app/desktop.qss DESTINATION sub0canvas COMPONENT python)
  install(FILES treesitter/NOTICES.md DESTINATION sub0canvas COMPONENT python)   # the module links tree-sitter statically: its MIT notices go with it
  install(TARGETS sub0canvas_python LIBRARY DESTINATION sub0canvas COMPONENT python RUNTIME DESTINATION sub0canvas COMPONENT python)
endif()

# The scale harness (bench/, docs/TESTING.md "The synthetic corpus"): the corpus generator is pure and links nothing; the tests use it as the truth for block identity.
if(SUB0CANVAS_BUILD_TESTING OR SUB0CANVAS_BUILD_BENCHMARKS)
  add_library(sub0canvas_bench_corpus STATIC bench/corpus.cpp)
  target_compile_features(sub0canvas_bench_corpus PUBLIC cxx_std_23)
  target_include_directories(sub0canvas_bench_corpus PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})   # #include "bench/corpus.hpp"
  target_compile_options(sub0canvas_bench_corpus PRIVATE ${SUB0CANVAS_STRICT})
  # The shared deterministic generator (bench/rng.hpp): header-only, for the corpus and the tests, never the library (which draws nothing).
  add_library(sub0canvas_rng INTERFACE)
  target_compile_features(sub0canvas_rng INTERFACE cxx_std_23)
  target_include_directories(sub0canvas_rng INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})   # #include "bench/rng.hpp"
  target_link_libraries(sub0canvas_bench_corpus PUBLIC sub0canvas_rng)
endif()

# The benchmarks (bench/bench_canvas.cpp) run through Sub0Perf's tooling (docs/TESTING.md, "Performance"): Sub0Canvas_Bench, plus the _json, _runs, _check,
# _baseline, _compare and _metrics targets. Timing is measured locally only (never in CI); the deterministic metrics (perf/metrics.json) and the smoke run are
# ctest tests labelled smoke, so they run in every tier. Sub0Perf is the family's performance tooling, moved out of Sub0Math (ADR 0004); DOWNLOAD_ONLY.
if(SUB0CANVAS_BUILD_BENCHMARKS)
  if(SUB0CANVAS_BUILD_TESTING)
    enable_testing()   # before the first add_test below (the testing block calls it again, harmlessly)
  endif()
  include(${CMAKE_CURRENT_LIST_DIR}/cmake/get_cpm.cmake)
  include(${CMAKE_CURRENT_LIST_DIR}/cmake/sub0_deps.cmake)
  CPMAddPackage(NAME Sub0Perf
    GIT_REPOSITORY https://github.com/CraigHutchinson/Sub0Perf.git
    GIT_TAG ${SUB0_REF_Sub0Perf}
    DOWNLOAD_ONLY YES)
  # No benchmark run after every build (run the targets deliberately). The pre-push gate follows Sub0Perf's default (SUB0PERF_GIT_HOOKS=AUTO, set -DSUB0PERF_GIT_HOOKS=OFF to skip it): installed
  # only from the main checkout, where this platform has a committed baseline (perf/baselines/<id>.json; SUB0PERF_HOST names another), never on CI.
  set(SUB0PERF_ON_BUILD "OFF" CACHE STRING "")
  # Baselines are named by the platform's specification, never by the machine's name: this repository is public (tools/platform-id.mjs). Without Node the name
  # says only the system and architecture, so no baseline of another specification is picked up. An earlier -D, cache entry or environment variable wins.
  if(NOT DEFINED SUB0PERF_HOST AND NOT DEFINED ENV{SUB0PERF_HOST})
    find_program(SUB0CANVAS_NODE node)
    set(sub0canvasPlatformId "")
    if(SUB0CANVAS_NODE)
      execute_process(COMMAND ${SUB0CANVAS_NODE} ${CMAKE_CURRENT_LIST_DIR}/tools/platform-id.mjs OUTPUT_VARIABLE sub0canvasPlatformId)
    endif()
    if(NOT sub0canvasPlatformId)
      string(TOLOWER "${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}-unspecified" sub0canvasPlatformId)
    endif()
    set(SUB0PERF_HOST "${sub0canvasPlatformId}" CACHE STRING "Baseline name in perf/baselines/")
  endif()
  include("${Sub0Perf_SOURCE_DIR}/cmake/Sub0Perf.cmake")
  # The repository hook also invokes the gate in clones where AUTO did not install a timing config.
  file(WRITE "${CMAKE_BINARY_DIR}/sub0perf_platform_dir.txt" "${SUB0PERF_PLATFORM_PYTHON}")

  # Timing runs that are not Sub0Perf's own (K0, the Wasm benchmark) start through its `timed-exec`, which holds the machine lease around the command, so no two
  # timing runs on one machine overlap; it names the holder when it cannot. Without Sub0Perf's tooling they start directly.
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)
    set(SUB0CANVAS_TIMED ${CMAKE_COMMAND} -E env "SUB0PERF_PLATFORM_DIR=${SUB0PERF_PLATFORM_PYTHON}" ${Python3_EXECUTABLE}
        ${Sub0Perf_SOURCE_DIR}/tools/perf/bench_check.py timed-exec --)
  endif()

  sub0perf_add_benchmark(Sub0Canvas_Bench bench/bench_canvas.cpp bench/bench_history.cpp bench/bench_store.cpp bench/bench_claims.cpp bench/bench_inbox.cpp bench/bench_resolver.cpp bench/bench_query.cpp bench/bench_session.cpp METRICS perf/metrics.json SMOKE_TEST)
  target_sources(Sub0Canvas_Bench PRIVATE bench/bench_outliner.cpp)
  target_include_directories(Sub0Canvas_Bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} lib/src lib/internal lib/tests)
  target_compile_options(Sub0Canvas_Bench PRIVATE ${SUB0CANVAS_STRICT})
  target_link_libraries(Sub0Canvas_Bench PRIVATE sub0canvas sub0canvas_bench_corpus sub0canvas_treesitter_c)   # the candidate provider row names the engine
  # The git rows go through the app's classes; with libgit2 built (the `libgit2` preset) they run on both backends, beside direct calls of it as references.
  target_sources(Sub0Canvas_Bench PRIVATE bench/bench_git.cpp bench/bench_roofline.cpp)
  target_link_libraries(Sub0Canvas_Bench PRIVATE sub0canvas::io)
  if(SUB0CANVAS_USE_LIBGIT2)
    target_include_directories(Sub0Canvas_Bench SYSTEM PRIVATE "${libgit2_SOURCE_DIR}/include" "${libgit2_BINARY_DIR}/gen_headers")
    target_link_libraries(Sub0Canvas_Bench PRIVATE libgit2package)
  endif()
  if(MINGW)
    # The bench replaces operator new to count allocations and live bytes; MinGW's libstdc++ DLL would allocate strings with its own operator new and the
    # executable free them with ours (heap corruption, 0xC0000374). Linking the runtime statically keeps one allocator.
    target_link_options(Sub0Canvas_Bench PRIVATE -static-libstdc++ -static-libgcc)
  endif()
  # The timing run as a test, for `ctest --preset timing` (local only: label timing, which the quick and full presets exclude): interleaved rounds, then the
  # judgement against perf/baselines/<host>.json. `_smoke` and `_metrics` (label smoke) are registered by sub0perf_add_benchmark.
  if(SUB0CANVAS_BUILD_TESTING AND TARGET Sub0Canvas_Bench_check)
    add_test(NAME Sub0Canvas_Bench_timing COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target Sub0Canvas_Bench_check)
    set_tests_properties(Sub0Canvas_Bench_timing PROPERTIES LABELS timing TIMEOUT 3600 RUN_SERIAL TRUE)
  endif()
endif()

set(SUB0CANVAS_WASM_COMPILER "" CACHE FILEPATH "Optional path to Emscripten em++ for the viewer experiment")
if(SUB0CANVAS_WASM_COMPILER)
  find_program(SUB0CANVAS_WASM_BASH bash REQUIRED)
  add_custom_target(Sub0Canvas_Wasm ALL
    COMMAND ${CMAKE_COMMAND} -E env "EMXX=${SUB0CANVAS_WASM_COMPILER}" "${SUB0CANVAS_WASM_BASH}" "${CMAKE_CURRENT_SOURCE_DIR}/wasm/build.sh"
    VERBATIM)
  find_program(SUB0CANVAS_NODE node)
  if(SUB0CANVAS_NODE AND TARGET sub0canvas_app AND SUB0CANVAS_BUILD_TESTING)
    add_custom_target(Sub0Canvas_Wasm_bench
      COMMAND ${SUB0CANVAS_TIMED} ${CMAKE_COMMAND} -E env "SUB0CANVAS_EXE=$<TARGET_FILE:sub0canvas_app>" "SUB0CANVAS_NATIVE_READER=$<TARGET_FILE:native_block_reader>" "${SUB0CANVAS_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/wasm/bench.mjs"
      DEPENDS Sub0Canvas_Wasm sub0canvas_app USES_TERMINAL VERBATIM)
  endif()
endif()

if(SUB0CANVAS_BUILD_TESTING)
  enable_testing()

  if(TARGET sub0canvas_python)
    foreach(name browse viewer)
      add_test(NAME test_python_${name} COMMAND ${CMAKE_COMMAND} -E env
        "QT_QPA_PLATFORM=offscreen" "PYTHONDONTWRITEBYTECODE=1"
        "${Python_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/python/tests/test_${name}.py")
      set_tests_properties(test_python_${name} PROPERTIES LABELS smoke TIMEOUT 45 SKIP_RETURN_CODE 77
        ENVIRONMENT_MODIFICATION "PYTHONPATH=path_list_prepend:${CMAKE_CURRENT_BINARY_DIR}/python")
    endforeach()
  endif()
  if(TARGET sub0canvas_desktop_ui)
    find_package(Qt6 6.4 REQUIRED COMPONENTS Test)
    add_executable(test_desktop lib/tests/test_desktop.cpp)
    target_link_libraries(test_desktop PRIVATE sub0canvas_desktop_ui Qt6::Test)
    target_compile_options(test_desktop PRIVATE ${SUB0CANVAS_STRICT})
    add_executable(sub0canvas_desktop_walk EXCLUDE_FROM_ALL tools/k0/qt_walk.cpp)
    target_link_libraries(sub0canvas_desktop_walk PRIVATE sub0canvas_desktop_ui Qt6::Test)
    target_compile_options(sub0canvas_desktop_walk PRIVATE ${SUB0CANVAS_STRICT})
    add_test(NAME test_desktop COMMAND test_desktop)
    set_tests_properties(test_desktop PROPERTIES LABELS smoke TIMEOUT 45 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  endif()
  sub0canvas_add_closure_checks()
  # The Wasm reader builds only with Emscripten (SUB0CANVAS_WASM_COMPILER). Compiled natively against its one module, a header change that breaks it fails
  # every build. This proves the source and its includes, not the module, its loader or the 32-bit layout.
  add_library(sub0canvas_wasm_reader_check OBJECT wasm/reader.cpp)
  target_link_libraries(sub0canvas_wasm_reader_check PRIVATE sub0canvas::table_reader)
  # A library test links its module of cmake/modules.cmake (and the module's declared TEST_DEPENDS, which may name a module declared later) and nothing else
  # of the library, so the build proves that is enough for what it checks; a test of app/ links sub0canvas_io. Each carries the label area:<module> (area:app) beside its tier, for the area gates (tools/area_gate.cmake).
  function(sub0canvas_link_test_area name)
    get_property(area GLOBAL PROPERTY SUB0CANVAS_AREA_${name})
    if(area)
      get_property(uses GLOBAL PROPERTY SUB0CANVAS_TEST_DEPENDS_${area})
      list(TRANSFORM uses PREPEND sub0canvas_)
      target_link_libraries(${name} PRIVATE sub0canvas_${area} ${uses})
    else()
      set(area app)
      target_link_libraries(${name} PRIVATE sub0canvas_io)
    endif()
    set_property(GLOBAL APPEND PROPERTY SUB0CANVAS_AREA_TESTS "${name}=${area}")
  endfunction()
  # One C++ test executable; the arguments after the name are the ones ctest passes it.
  function(sub0canvas_add_cpp_test name)
    add_executable(${name} lib/tests/${name}.cpp)
    target_compile_options(${name} PRIVATE ${SUB0CANVAS_STRICT} ${SUB0CANVAS_TEST_DEBUG})
    target_include_directories(${name} PRIVATE lib/tests)
    target_link_libraries(${name} PRIVATE simdjson::simdjson Sub0Platform::sub0platform)
    sub0canvas_link_test_area(${name})
    add_test(NAME ${name} COMMAND ${name} ${ARGN})
  endfunction()
  # Requirement tests (docs/REQUIREMENTS.md): each names the requirements it checks; doc_driver.hpp keeps them independent of the library's internals.
  foreach(name test_blocks test_treesitter test_review_commands test_command_gate test_plan_edit test_envelope test_edits test_doc_layers test_views test_folding test_canvas_model test_attempt_replay test_replies test_turn_control test_revision_index test_store test_claims test_inbox test_query test_views_sessions test_hunks test_block_table test_native_block_table test_scope_removal test_view_catalog test_view_definition test_virtual_blocks)
    set(args "")
    if(name STREQUAL "test_folding")
      set(args ${CMAKE_CURRENT_SOURCE_DIR}/fixtures)           # the block reference vectors (fixtures/block-reference), shared with the viewer's tests
    elseif(name STREQUAL "test_attempt_replay")
      set(args ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/mock)      # the mock squad's generated attempts
    elseif(name STREQUAL "test_replies")
      set(args ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/replies)   # recorded reply shapes
    elseif(name STREQUAL "test_query")
      set(args ${CMAKE_CURRENT_SOURCE_DIR}/fixtures)           # the mock attempts (fixtures/mock): the bundle the query answers must reproduce
    elseif(name STREQUAL "test_revision_index")
      set(args ${CMAKE_CURRENT_SOURCE_DIR}/fixtures)           # captured git plumbing (fixtures/git) and its hand-checked truth (fixtures/scenarios/g1-tinycalc)
    endif()
    sub0canvas_add_cpp_test(${name} ${args})
  endforeach()
  target_include_directories(test_canvas_model PRIVATE lib/internal)   # scan.hpp: its line helpers are checked against the tests' independent ones
  target_include_directories(test_envelope PRIVATE lib/internal)
  foreach(name test_canvas_model test_inbox test_view_definition)
    target_link_libraries(${name} PRIVATE sub0canvas_rng)   # the shared deterministic generator (bench/rng.hpp), not <random>
  endforeach()
  target_include_directories(test_blocks PRIVATE lib/internal)
  target_include_directories(test_treesitter PRIVATE ${PROJECT_SOURCE_DIR}/lib/src lib/internal)
  target_link_libraries(test_treesitter PRIVATE sub0canvas_treesitter_c)   # it parses with the pinned grammars directly
  # Tests of app/. One that takes a directory creates and deletes it: never pass it a directory that holds anything.
  foreach(name test_file_log test_body_store test_scope_dir test_scope_archive test_cli_util)
    sub0canvas_add_cpp_test(${name})
  endforeach()
  sub0canvas_add_cpp_test(test_git_source ${CMAKE_CURRENT_BINARY_DIR}/test-git-source-repo)
  sub0canvas_add_cpp_test(test_browse_query ${CMAKE_CURRENT_BINARY_DIR}/test-browse-query-repo)
  sub0canvas_add_cpp_test(test_serve ${CMAKE_CURRENT_BINARY_DIR}/test-serve-repo)
  sub0canvas_add_cpp_test(test_edit_scenario ${CMAKE_CURRENT_BINARY_DIR}/test-edit-scenario-repo)
  sub0canvas_add_cpp_test(test_worktree_write ${CMAKE_CURRENT_BINARY_DIR}/test-worktree-write-root)
  sub0canvas_add_cpp_test(test_workspace_browse ${CMAKE_CURRENT_BINARY_DIR}/test-workspace-repos)
  sub0canvas_add_cpp_test(test_filesystem_source ${CMAKE_CURRENT_BINARY_DIR}/test-filesystem-source-root)
  if(TARGET sub0canvas_app)
    add_test(NAME test_fold_cli COMMAND ${CMAKE_COMMAND}
      -DFOLD_EXE=$<TARGET_FILE:sub0canvas_app> -DFOLD_TEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-fold-cli
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_fold_cli.cmake)
    set_property(GLOBAL APPEND PROPERTY SUB0CANVAS_AREA_TESTS "test_fold_cli=app")
    add_test(NAME test_scope_cli COMMAND ${CMAKE_COMMAND}
      -DSCOPE_EXE=$<TARGET_FILE:sub0canvas_app> -DSCOPE_TEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-scope-cli
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_scope_cli.cmake)
    set_property(GLOBAL APPEND PROPERTY SUB0CANVAS_AREA_TESTS "test_scope_cli=app")
  endif()
  if(SUB0CANVAS_VERIFY_REFLECTION)
    set_target_properties(test_native_block_table PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    # Compile the actual codec and frame implementation in C++26 for the second wire peer.
    add_executable(test_native_protocol_cxx26 lib/tests/test_native_block_table.cpp lib/src/native_block_table.cpp lib/src/read_native_block_table.cpp protocol/frame.cpp)
    set_target_properties(test_native_protocol_cxx26 PROPERTIES CXX_STANDARD 26 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    target_compile_options(test_native_protocol_cxx26 PRIVATE ${SUB0CANVAS_STRICT} ${reflectionFlags})
    target_link_libraries(test_native_protocol_cxx26 PRIVATE sub0canvas Sub0Platform::sub0platform)
    add_test(NAME test_native_protocol_cxx26 COMMAND test_native_protocol_cxx26)
    if(CMAKE_CXX_BYTE_ORDER STREQUAL "LITTLE_ENDIAN")
      add_test(NAME test_native_protocol_parity COMMAND ${CMAKE_COMMAND}
               -DPEER23=$<TARGET_FILE:test_native_block_table> -DPEER26=$<TARGET_FILE:test_native_protocol_cxx26>
               -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_native_protocol_parity.cmake)
    endif()
  endif()
  # Sub0Fabric's shared contracts (its docs/CONTRACTS.md): its contract suite, vectors and pure layer, for test_fabric_contract alone. DOWNLOAD_ONLY and compiled
  # here, so nothing of Sub0Canvas links Fabric and its other dependencies are not brought in. CPM_Sub0Fabric_SOURCE (a local checkout) overrides the ref.
  include(${CMAKE_CURRENT_LIST_DIR}/cmake/get_cpm.cmake)
  include(${CMAKE_CURRENT_LIST_DIR}/cmake/sub0_deps.cmake)
  CPMAddPackage(NAME Sub0Fabric
    GIT_REPOSITORY https://github.com/CraigHutchinson/Sub0Fabric.git
    GIT_TAG ${SUB0_REF_Sub0Fabric}
    NO_CACHE TRUE
    DOWNLOAD_ONLY YES)
  file(GLOB fabricPure CONFIGURE_DEPENDS ${Sub0Fabric_SOURCE_DIR}/src/pure/*.cpp)
  list(FILTER fabricPure EXCLUDE REGEX "/version[.]cpp$")   # needs Fabric's generated version header
  add_library(sub0canvas_fabric_contract STATIC ${fabricPure})
  target_compile_features(sub0canvas_fabric_contract PUBLIC cxx_std_23)
  target_include_directories(sub0canvas_fabric_contract SYSTEM PUBLIC ${Sub0Fabric_SOURCE_DIR}/include PRIVATE ${Sub0Fabric_SOURCE_DIR}/src/pure)
  target_compile_definitions(sub0canvas_fabric_contract PUBLIC SUB0FABRIC_CONFORMANCE_DIR="${Sub0Fabric_SOURCE_DIR}/conformance")
  target_link_libraries(sub0canvas_fabric_contract PRIVATE simdjson::simdjson)
  foreach(name test_fabric_contract test_git_ref_log)
    add_executable(${name} lib/tests/${name}.cpp)
    target_compile_options(${name} PRIVATE ${SUB0CANVAS_STRICT} ${SUB0CANVAS_TEST_DEBUG})
    target_include_directories(${name} PRIVATE lib/tests)
    target_link_libraries(${name} PRIVATE simdjson::simdjson Sub0Platform::sub0platform)
    sub0canvas_link_test_area(${name})
    add_test(NAME ${name} COMMAND ${name} ${CMAKE_CURRENT_BINARY_DIR}/${name}-repo)
  endforeach()
  target_link_libraries(test_fabric_contract PRIVATE sub0canvas_fabric_contract)
  if(TARGET sub0canvas_app)
    # `sub0canvas review` run as a process: it needs the built executable beside a temporary repository.
    add_executable(test_review_cli lib/tests/test_review_cli.cpp)
    target_compile_options(test_review_cli PRIVATE ${SUB0CANVAS_STRICT} ${SUB0CANVAS_TEST_DEBUG})
    target_include_directories(test_review_cli PRIVATE lib/tests)
    target_link_libraries(test_review_cli PRIVATE simdjson::simdjson Sub0Platform::sub0platform)
    sub0canvas_link_test_area(test_review_cli)
    add_test(NAME test_review_cli COMMAND test_review_cli ${CMAKE_CURRENT_BINARY_DIR}/test_review_cli-repo $<TARGET_FILE:sub0canvas_app>)
    set_tests_properties(test_review_cli PROPERTIES TIMEOUT 120)
  endif()
  # The corpus generator's test: determinism, counts, the blocks the library finds in what it generates (bench/corpus.hpp).
  add_executable(test_corpus lib/tests/test_corpus.cpp)
  target_compile_options(test_corpus PRIVATE ${SUB0CANVAS_STRICT} ${SUB0CANVAS_TEST_DEBUG})
  target_link_libraries(test_corpus PRIVATE sub0canvas_bench_corpus simdjson::simdjson Sub0Platform::sub0platform)
  sub0canvas_link_test_area(test_corpus)
  add_test(NAME test_corpus COMMAND test_corpus)
  # The shared generator (bench/rng.hpp): pinned outputs captured from the corpus's own generator before it moved.
  add_executable(test_rng lib/tests/test_rng.cpp)
  target_compile_options(test_rng PRIVATE ${SUB0CANVAS_STRICT} ${SUB0CANVAS_TEST_DEBUG})
  target_link_libraries(test_rng PRIVATE sub0canvas_rng Sub0Platform::sub0platform)
  add_test(NAME test_rng COMMAND test_rng)
  # The compact, lazy block index (S1): birth ids, the text-source seam, the revive probe, the per-blob analysis. It uses the corpus's edit stream as its history.
  add_executable(test_block_index lib/tests/test_block_index.cpp)
  target_compile_options(test_block_index PRIVATE ${SUB0CANVAS_STRICT} ${SUB0CANVAS_TEST_DEBUG})
  target_link_libraries(test_block_index PRIVATE sub0canvas_bench_corpus simdjson::simdjson Sub0Platform::sub0platform)
  sub0canvas_link_test_area(test_block_index)
  add_test(NAME test_block_index COMMAND test_block_index)
  # The source-anchor resolver (B4): truth from the mock attempts (fixtures/mock) and the corpus's edit stream, so it links the corpus generator too.
  add_executable(test_resolver lib/tests/test_resolver.cpp)
  target_compile_options(test_resolver PRIVATE ${SUB0CANVAS_STRICT} ${SUB0CANVAS_TEST_DEBUG})
  target_include_directories(test_resolver PRIVATE lib/tests)
  target_link_libraries(test_resolver PRIVATE sub0canvas_bench_corpus simdjson::simdjson Sub0Platform::sub0platform)
  sub0canvas_link_test_area(test_resolver)
  add_test(NAME test_resolver COMMAND test_resolver ${CMAKE_CURRENT_SOURCE_DIR}/fixtures)
  # The determinism rules on the C++ text (tools/check_cxx_rules.cmake; AGENTS.md Code style): no <random> outside app/, no std::hash in lib/src, no new snprintf, one
  # generator draw per statement. A script run by cmake itself: no dependency, quick tier.
  add_test(NAME check_cxx_rules COMMAND ${CMAKE_COMMAND} -DREPO=${CMAKE_CURRENT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_cxx_rules.cmake)
  # The dependency-reference rule (tools/check_deps_policy.cmake; AGENTS.md "Dependencies"): no raw 40-hex GIT_TAG. Quick tier.
  add_test(NAME check_deps_policy COMMAND ${CMAKE_COMMAND} -DREPO=${CMAKE_CURRENT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_deps_policy.cmake)
  # One current account (tools/check_one_account.cmake; AGENTS.md Code style): removed symbols stay removed, a shared helper has one home, committed fixtures are in
  # the one layered-doc-1 shape, no option is unused. Quick tier.
  add_test(NAME check_one_account COMMAND ${CMAKE_COMMAND} -DREPO=${CMAKE_CURRENT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_one_account.cmake)
  # What may be tracked (tools/check_tracked_files.cmake): no stray binary or large file. Quick tier, so the pre-push hook and CI both refuse one.
  add_test(NAME check_tracked_files COMMAND ${CMAKE_COMMAND} -DREPO=${CMAKE_CURRENT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_tracked_files.cmake)
  # Module boundaries (cmake/modules.cmake, docs/MODULES.md): every file under lib/ is in one module, a module includes only what it declares, the dependencies
  # have no cycle. The link half is the sub0canvas_closure_<module> programs the build makes.
  add_test(NAME check_modules COMMAND ${CMAKE_COMMAND} -DREPO=${CMAKE_CURRENT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_modules.cmake)
  if(TARGET Sub0Canvas_Bench)
    # Every benchmark row belongs to exactly one module, so an area's timing gate cannot silently miss a row.
    add_test(NAME check_bench_areas COMMAND ${CMAKE_COMMAND} -DREPO=${CMAKE_CURRENT_SOURCE_DIR} -DBENCH_EXE=$<TARGET_FILE:Sub0Canvas_Bench>
             -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_modules.cmake)
  endif()
  # The viewer's tests (test/*.test.js: the model and the demo fixtures) run under node when it is installed, so CI covers both halves.
  find_program(SUB0CANVAS_NODE node)
  if(SUB0CANVAS_NODE)
    file(GLOB viewerTests CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/test/*.test.js)
    add_test(NAME test_viewer COMMAND ${SUB0CANVAS_NODE} --test ${viewerTests} WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
    if(TARGET sub0canvas_app)
      # The agent smoke without a model (tools/agent-smoke/smoke.mjs): its checker fails an undone round and passes the scripted worker's.
      add_test(NAME test_agent_smoke COMMAND ${SUB0CANVAS_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/agent-smoke/smoke.mjs selftest --exe $<TARGET_FILE:sub0canvas_app>)
      set_property(GLOBAL APPEND PROPERTY SUB0CANVAS_AREA_TESTS "test_agent_smoke=app")
    endif()
    if(SUB0CANVAS_TOP_LEVEL)
      add_executable(native_block_reader lib/tests/native_block_reader.cpp)
      target_compile_options(native_block_reader PRIVATE ${SUB0CANVAS_STRICT})
      target_include_directories(native_block_reader PRIVATE lib/internal)
      target_link_libraries(native_block_reader PRIVATE sub0canvas simdjson::simdjson)
      if(TARGET Sub0Canvas_Wasm_bench)
        add_dependencies(Sub0Canvas_Wasm_bench native_block_reader)
      endif()
      set_tests_properties(test_viewer PROPERTIES ENVIRONMENT "SUB0CANVAS_EXE=$<TARGET_FILE:sub0canvas_app>;SUB0CANVAS_NATIVE_READER=$<TARGET_FILE:native_block_reader>")
    endif()
    if(TARGET sub0canvas_python)
      set_property(TEST test_viewer APPEND PROPERTY ENVIRONMENT
        "SUB0CANVAS_SDK_PYTHON=${Python_EXECUTABLE}" "SUB0CANVAS_SDK_PATH=${CMAKE_CURRENT_BINARY_DIR}/python")
    endif()
    add_test(NAME test_vscode_mcp_provider COMMAND ${SUB0CANVAS_NODE} --test ${CMAKE_CURRENT_SOURCE_DIR}/vscode-extension/test_extension.js)
    set_property(GLOBAL APPEND PROPERTY SUB0CANVAS_AREA_TESTS "test_vscode_mcp_provider=app")
    # K0, the viewer's interactivity timing (docs/K0.md): headless Edge or Chrome over DevTools, local only, label timing (set below, so quick and full exclude
    # it). It prints a line beginning "SKIP timing" and exits 0 on battery, on a busy machine or without a browser; ctest then reports it skipped.
    add_test(NAME Sub0Canvas_K0_timing COMMAND ${SUB0CANVAS_TIMED} ${SUB0CANVAS_NODE} tools/k0/run.mjs WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(Sub0Canvas_K0_timing PROPERTIES TIMEOUT 3600 RUN_SERIAL TRUE SKIP_REGULAR_EXPRESSION "^SKIP timing")
  else()
    message(STATUS "Sub0Canvas: node not found; the viewer's tests (test_viewer) are not registered")
  endif()
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)
    add_test(NAME test_openvsx_manifest COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/vscode-extension/test_manifest.py)
    if(TARGET sub0canvas_app)
      add_test(NAME test_sub0canvas_mcp COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/antigravity/test_sub0canvas_mcp.py)
      add_test(NAME test_mcp_section_spans COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/antigravity/test_section_spans.py)
      add_test(NAME test_mcp_isolated_fold COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/antigravity/test_isolated_fold.py)
      add_test(NAME test_mcp_canvas_script COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/antigravity/test_canvas_script.py)
      add_test(NAME test_mcp_packages COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_stage_mcp_plugin.py)
      set_tests_properties(test_sub0canvas_mcp test_mcp_section_spans test_mcp_isolated_fold test_mcp_canvas_script test_mcp_packages PROPERTIES ENVIRONMENT "SUB0CANVAS_EXE=$<TARGET_FILE:sub0canvas_app>" TIMEOUT 60)
      set_property(GLOBAL APPEND PROPERTY SUB0CANVAS_AREA_TESTS "test_sub0canvas_mcp=app" "test_mcp_section_spans=app" "test_mcp_isolated_fold=app" "test_mcp_canvas_script=app" "test_mcp_packages=app")
    endif()
  endif()
  # Every test runs with no inherited git repository (the reset is at the end of this block). A git hook (the pre-push gate) exports GIT_DIR and friends;
  # test_git_source, the viewer's tests and the consumer rung run git in temporary repositories, and from a linked worktree an inherited GIT_DIR sends
  # their writes into this repository. check_git_env_isolated proves the reset: it sets GIT_DIR and fails if its process still sees it.
  # The floor refuses an older GCC by name.
  add_test(NAME check_toolchain_floor COMMAND ${CMAKE_COMMAND} -DCOMPILER_ID=GNU -DCOMPILER_VERSION=13.3 -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/toolchain_floor.cmake)
  set_tests_properties(check_toolchain_floor PROPERTIES PASS_REGULAR_EXPRESSION "needs GCC 14 or newer" LABELS "smoke")
  add_test(NAME check_git_env_isolated COMMAND ${CMAKE_COMMAND} -E environment)
  set_tests_properties(check_git_env_isolated PROPERTIES ENVIRONMENT "GIT_DIR=${CMAKE_CURRENT_BINARY_DIR}/no-such-git-dir" FAIL_REGULAR_EXPRESSION "GIT_DIR=")
  # Test tiers (CraigHutchinson/.github docs/ci-strategy.md): every test is fast, so all are smoke; `ctest --preset quick` excludes the labels
  # full and timing (the timing test is local only). A long suite added later is labelled full.
  get_property(sub0canvasTests DIRECTORY PROPERTY TESTS)
  list(REMOVE_ITEM sub0canvasTests Sub0Canvas_Bench_timing Sub0Canvas_K0_timing)   # their own label, timing, set below and above
  set_tests_properties(${sub0canvasTests} PROPERTIES LABELS smoke)
  if(TEST Sub0Canvas_K0_timing)
    set_tests_properties(Sub0Canvas_K0_timing PROPERTIES LABELS timing)
  endif()

  get_property(sub0canvasAreaTests GLOBAL PROPERTY SUB0CANVAS_AREA_TESTS)
  foreach(entry IN LISTS sub0canvasAreaTests)
    string(REPLACE "=" ";" entry "${entry}")
    list(GET entry 0 test)
    list(GET entry 1 area)
    set_property(TEST ${test} APPEND PROPERTY LABELS area:${area})
  endforeach()
  # The area gates (docs/TESTING.md, "Area gates"): `gate_<module>` builds, then runs the tests of the module and of every module that uses it;
  # `gate_<module>_bench` times the module's own benchmark rows against this platform's baseline (local only, mains power, under the machine lease).
  set(areaGate ${CMAKE_COMMAND} -DREPO=${CMAKE_CURRENT_SOURCE_DIR} -DBUILD=${CMAKE_BINARY_DIR} -DCTEST=${CMAKE_CTEST_COMMAND})
  foreach(module IN LISTS SUB0CANVAS_MODULES)
    add_custom_target(gate_${module} COMMAND ${areaGate} -DAREAS=${module} -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/area_gate.cmake USES_TERMINAL VERBATIM)
    add_custom_target(gate_${module}_bench COMMAND ${areaGate} -DAREAS=${module} -DBENCH=ON -DTESTS=OFF -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/area_gate.cmake
                      USES_TERMINAL VERBATIM)
    if(TARGET Sub0Canvas_Bench)
      add_dependencies(gate_${module}_bench Sub0Canvas_Bench)
    endif()
  endforeach()

  # The consumer rung (docs/MOCK_SQUAD.md, docs/TESTING.md): consumer/mock_squad is a separate CMake project that fetches this checkout through CPM, exactly as
  # Sub0Squad does, and links only the public target. `ctest --build-and-test` configures, builds and runs it; CPM_Sub0Canvas_SOURCE points it at this source tree,
  # so what it proves is this checkout as a consumer sees it. Labelled full: it builds the library a second time (see the measured cost in docs/MOCK_SQUAD.md).
  set(consumerOptions -DCPM_Sub0Canvas_SOURCE=${CMAKE_CURRENT_SOURCE_DIR} -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER} -DCMAKE_BUILD_TYPE=Release)
  # CPM's own entry is the repository root; `Sub0Platform_SOURCE_DIR` is its cpp folder once its project() has run, which the override does not take.
  if(DEFINED CPM_PACKAGE_Sub0Platform_SOURCE_DIR)
    list(APPEND consumerOptions -DCPM_Sub0Platform_SOURCE=${CPM_PACKAGE_Sub0Platform_SOURCE_DIR})   # the ref this build already resolved
  endif()
  if(DEFINED CPM_SOURCE_CACHE AND NOT "${CPM_SOURCE_CACHE}" STREQUAL "")
    list(APPEND consumerOptions -DCPM_SOURCE_CACHE=${CPM_SOURCE_CACHE})                # the global cache, never one under out/ or build/
  endif()
  add_test(NAME test_consumer_mock_squad
    COMMAND ${CMAKE_CTEST_COMMAND} --build-and-test ${CMAKE_CURRENT_SOURCE_DIR}/consumer/mock_squad "${CMAKE_CURRENT_BINARY_DIR}/consumer_mock_squad_${CMAKE_GENERATOR}"
            --build-generator ${CMAKE_GENERATOR} --build-makeprogram ${CMAKE_MAKE_PROGRAM} --build-noclean --build-config $<CONFIG>
            --build-options ${consumerOptions}
            --test-command ${CMAKE_CTEST_COMMAND} -C $<CONFIG> --output-on-failure)
  set_tests_properties(test_consumer_mock_squad PROPERTIES LABELS full TIMEOUT 900)
  # Applied last so that it reaches every test registered above.
  get_property(sub0canvasAllTests DIRECTORY PROPERTY TESTS)
  set_property(TEST ${sub0canvasAllTests} APPEND PROPERTY ENVIRONMENT_MODIFICATION
    "GIT_DIR=unset:;GIT_WORK_TREE=unset:;GIT_INDEX_FILE=unset:;GIT_PREFIX=unset:;GIT_COMMON_DIR=unset:;GIT_OBJECT_DIRECTORY=unset:;GIT_ALTERNATE_OBJECT_DIRECTORIES=unset:")
endif()

# Gates every target in the tree, so it runs after the last add_subdirectory(): a compiler that cannot start its back end fails the build with the fix named.
include(${CMAKE_CURRENT_LIST_DIR}/cmake/toolchain_floor.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/cmake/toolchain_gate.cmake)
sub0canvas_toolchain_gate()
