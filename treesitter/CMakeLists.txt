# sub0canvas::treesitter: the optional outline provider over tree-sitter (SUB0CANVAS_USE_TREE_SITTER: on in this repository's own build, off for a consumer). It sits outside lib/ and is not one of
# cmake/modules.cmake's modules, so sub0canvas::sub0canvas never carries it. tree-sitter and tree-sitter-python are MIT (their LICENSE files travel in the
# fetched sources; a program that ships this target ships those notices). Their sources are built unmodified.
include(${PROJECT_SOURCE_DIR}/cmake/get_cpm.cmake)
CPMAddPackage(NAME tree_sitter
  GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter.git
  GIT_TAG v0.27.2
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_python
  GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter-python.git
  GIT_TAG v0.25.0
  DOWNLOAD_ONLY YES)

add_library(sub0canvas_treesitter_c STATIC ${tree_sitter_SOURCE_DIR}/lib/src/lib.c ${tree_sitter_python_SOURCE_DIR}/src/parser.c
            ${tree_sitter_python_SOURCE_DIR}/src/scanner.c)
set_target_properties(sub0canvas_treesitter_c PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)   # gnu11: the runtime uses POSIX declarations on Linux
target_include_directories(sub0canvas_treesitter_c SYSTEM PUBLIC ${tree_sitter_SOURCE_DIR}/lib/include
                           PRIVATE ${tree_sitter_SOURCE_DIR}/lib/src ${tree_sitter_python_SOURCE_DIR}/src)
target_compile_options(sub0canvas_treesitter_c PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/W0,-w>)   # third-party C: not held to this project's warnings

add_library(sub0canvas_treesitter STATIC python_provider.cpp)
add_library(sub0canvas::treesitter ALIAS sub0canvas_treesitter)
target_compile_features(sub0canvas_treesitter PUBLIC cxx_std_23)
target_include_directories(sub0canvas_treesitter PUBLIC include PRIVATE ${PROJECT_SOURCE_DIR}/lib/src)   # lib/src: outline_targets.hpp
target_compile_options(sub0canvas_treesitter PRIVATE ${SUB0CANVAS_STRICT})
target_link_libraries(sub0canvas_treesitter PUBLIC sub0canvas::blocks PRIVATE sub0canvas_treesitter_c)

if(SUB0CANVAS_BUILD_TESTING)
  add_executable(test_treesitter test_treesitter.cpp)
  target_compile_options(test_treesitter PRIVATE ${SUB0CANVAS_STRICT} ${SUB0CANVAS_TEST_DEBUG})
  target_link_libraries(test_treesitter PRIVATE sub0canvas::treesitter Sub0Platform::sub0platform)
  add_test(NAME test_treesitter COMMAND test_treesitter)
  set_tests_properties(test_treesitter PROPERTIES LABELS smoke)
endif()
