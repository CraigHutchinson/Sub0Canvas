# Private Tree-sitter runtime and grammars. The MIT notices are in NOTICES.md.
include(${PROJECT_SOURCE_DIR}/cmake/get_cpm.cmake)
CPMAddPackage(NAME tree_sitter
  GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter.git
  GIT_TAG v0.27.2
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_python
  GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter-python.git
  GIT_TAG v0.25.0
  DOWNLOAD_ONLY YES)

CPMAddPackage(NAME tree_sitter_c
  GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter-c.git
  GIT_TAG v0.24.2
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_cpp
  GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter-cpp.git
  GIT_TAG v0.23.4
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_cmake
  GIT_REPOSITORY https://github.com/uyha/tree-sitter-cmake.git
  GIT_TAG v0.7.6
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_javascript
  GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter-javascript.git
  GIT_TAG v0.25.0
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_html
  GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter-html.git
  GIT_TAG v0.23.2
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_css
  GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter-css.git
  GIT_TAG v0.25.0
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_json
  GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter-json.git
  GIT_TAG v0.24.8
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_markdown
  GIT_REPOSITORY https://github.com/tree-sitter-grammars/tree-sitter-markdown.git
  GIT_TAG v0.5.4
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_typescript
  GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter-typescript.git
  GIT_TAG v0.23.2
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_c_sharp
  GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter-c-sharp.git
  GIT_TAG v0.23.5
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_java
  GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter-java.git
  GIT_TAG v0.23.5
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_go
  GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter-go.git
  GIT_TAG v0.25.0
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_rust
  GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter-rust.git
  GIT_TAG v0.24.2
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_objc
  GIT_REPOSITORY https://github.com/tree-sitter-grammars/tree-sitter-objc.git
  GIT_TAG v3.0.2
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_kotlin
  GIT_REPOSITORY https://github.com/tree-sitter-grammars/tree-sitter-kotlin.git
  GIT_TAG v1.1.0
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_swift
  GIT_REPOSITORY https://github.com/alex-pinkus/tree-sitter-swift.git
  GIT_TAG 0.7.3-with-generated-files
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_yaml
  GIT_REPOSITORY https://github.com/tree-sitter-grammars/tree-sitter-yaml.git
  GIT_TAG v0.7.2
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_bash
  GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter-bash.git
  GIT_TAG v0.25.1
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_powershell
  GIT_REPOSITORY https://github.com/airbus-cert/tree-sitter-powershell.git
  GIT_TAG v0.26.6
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_toml
  GIT_REPOSITORY https://github.com/tree-sitter-grammars/tree-sitter-toml.git
  GIT_TAG v0.7.0
  DOWNLOAD_ONLY YES)
CPMAddPackage(NAME tree_sitter_xml
  GIT_REPOSITORY https://github.com/tree-sitter-grammars/tree-sitter-xml.git
  GIT_TAG v0.7.0
  DOWNLOAD_ONLY YES)

# tree-sitter-yaml 0.7.2 checks for room before writing two bytes of its saved state and then writes four, which overruns the runtime's buffer at about
# 250 levels of nesting and crashes the parse. Build a copy with the check corrected; a new version of the grammar must be read again.
file(READ ${tree_sitter_yaml_SOURCE_DIR}/src/scanner.c yaml_scanner)
set(yaml_unchecked "typ_itr != typ_end && size < TREE_SITTER_SERIALIZATION_BUFFER_SIZE")
set(yaml_checked "typ_itr != typ_end && size + 2 * sizeof(int16_t) <= TREE_SITTER_SERIALIZATION_BUFFER_SIZE")
string(FIND "${yaml_scanner}" "${yaml_unchecked}" yaml_found)
if(yaml_found EQUAL -1)
  message(FATAL_ERROR "tree-sitter-yaml's scanner changed: check whether it still overruns its serialisation buffer")
endif()
string(REPLACE "${yaml_unchecked}" "${yaml_checked}" yaml_scanner "${yaml_scanner}")
set(yaml_scanner_copy ${CMAKE_CURRENT_BINARY_DIR}/yaml_scanner.c)
file(WRITE ${yaml_scanner_copy}.new "${yaml_scanner}")
file(COPY_FILE ${yaml_scanner_copy}.new ${yaml_scanner_copy} ONLY_IF_DIFFERENT)
set_source_files_properties(${yaml_scanner_copy} PROPERTIES INCLUDE_DIRECTORIES ${tree_sitter_yaml_SOURCE_DIR}/src)

add_library(sub0canvas_treesitter_c STATIC ${tree_sitter_SOURCE_DIR}/lib/src/lib.c ${tree_sitter_python_SOURCE_DIR}/src/parser.c
            ${tree_sitter_python_SOURCE_DIR}/src/scanner.c
            ${tree_sitter_c_SOURCE_DIR}/src/parser.c
            ${tree_sitter_cpp_SOURCE_DIR}/src/parser.c ${tree_sitter_cpp_SOURCE_DIR}/src/scanner.c
            ${tree_sitter_cmake_SOURCE_DIR}/src/parser.c ${tree_sitter_cmake_SOURCE_DIR}/src/scanner.c
            ${tree_sitter_javascript_SOURCE_DIR}/src/parser.c ${tree_sitter_javascript_SOURCE_DIR}/src/scanner.c
            ${tree_sitter_html_SOURCE_DIR}/src/parser.c ${tree_sitter_html_SOURCE_DIR}/src/scanner.c
            ${tree_sitter_css_SOURCE_DIR}/src/parser.c ${tree_sitter_css_SOURCE_DIR}/src/scanner.c
            ${tree_sitter_json_SOURCE_DIR}/src/parser.c
            ${tree_sitter_markdown_SOURCE_DIR}/tree-sitter-markdown/src/parser.c ${tree_sitter_markdown_SOURCE_DIR}/tree-sitter-markdown/src/scanner.c
            ${tree_sitter_typescript_SOURCE_DIR}/typescript/src/parser.c ${tree_sitter_typescript_SOURCE_DIR}/typescript/src/scanner.c
            ${tree_sitter_typescript_SOURCE_DIR}/tsx/src/parser.c ${tree_sitter_typescript_SOURCE_DIR}/tsx/src/scanner.c
            ${tree_sitter_c_sharp_SOURCE_DIR}/src/parser.c ${tree_sitter_c_sharp_SOURCE_DIR}/src/scanner.c
            ${tree_sitter_java_SOURCE_DIR}/src/parser.c
            ${tree_sitter_go_SOURCE_DIR}/src/parser.c
            ${tree_sitter_rust_SOURCE_DIR}/src/parser.c ${tree_sitter_rust_SOURCE_DIR}/src/scanner.c
            ${tree_sitter_objc_SOURCE_DIR}/src/parser.c
            ${tree_sitter_kotlin_SOURCE_DIR}/src/parser.c ${tree_sitter_kotlin_SOURCE_DIR}/src/scanner.c
            ${tree_sitter_swift_SOURCE_DIR}/src/parser.c ${tree_sitter_swift_SOURCE_DIR}/src/scanner.c
            ${tree_sitter_yaml_SOURCE_DIR}/src/parser.c ${yaml_scanner_copy}
            ${tree_sitter_bash_SOURCE_DIR}/src/parser.c ${tree_sitter_bash_SOURCE_DIR}/src/scanner.c
            ${tree_sitter_powershell_SOURCE_DIR}/src/parser.c ${tree_sitter_powershell_SOURCE_DIR}/src/scanner.c
            ${tree_sitter_toml_SOURCE_DIR}/src/parser.c ${tree_sitter_toml_SOURCE_DIR}/src/scanner.c
            ${tree_sitter_xml_SOURCE_DIR}/xml/src/parser.c ${tree_sitter_xml_SOURCE_DIR}/xml/src/scanner.c)
set_target_properties(sub0canvas_treesitter_c PROPERTIES C_STANDARD 11 C_EXTENSIONS ON POSITION_INDEPENDENT_CODE ON)   # gnu11: the runtime uses POSIX declarations on Linux
target_include_directories(sub0canvas_treesitter_c SYSTEM PUBLIC ${tree_sitter_SOURCE_DIR}/lib/include
                           PRIVATE ${tree_sitter_SOURCE_DIR}/lib/src ${tree_sitter_python_SOURCE_DIR}/src)
target_compile_options(sub0canvas_treesitter_c PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/W0,-w>)   # third-party C: not held to this project's warnings
