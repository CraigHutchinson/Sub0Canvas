# One current account (AGENTS.md "Code style"): what the cleanup removed stays removed, a shared helper has one home, committed fixtures are in the one
# `layered-doc-1` shape, and no CMake option is unused. Run by the quick-tier ctest `check_one_account`, or by hand:
#   cmake -DREPO=<repo root> -P tools/check_one_account.cmake
#
#   1. no removed symbol comes back in code (comments may name it), and each removed C++ or CMake symbol is listed in docs/INTEGRATION.md for consumers;
#   2. each shared helper is defined only in its home (a guard against the common shapes of a definition, not a proof);
#   3. every committed turn file under fixtures/ is in the one shape, and every revision file is named `<path>.r<N>` with `%2F` and `%25`;
#   4. every SUB0CANVAS_ option is used, and every SUB0CANVAS_ name the presets and CI files set is one the build reads;
#   5. a C++ file that names a fixed-width integer type includes <cstdint>.
# Every violation is reported, then the script fails.
cmake_minimum_required(VERSION 3.24)
if(NOT REPO)
  set(REPO "${CMAKE_CURRENT_LIST_DIR}/..")
endif()
get_filename_component(REPO "${REPO}" ABSOLUTE)
set(self "tools/check_one_account.cmake")
set(violations 0)

macro(report where rule)
  message(SEND_ERROR "${where}: ${rule}")
  math(EXPR violations "${violations} + 1")
endmacro()

## One file as a list of lines, indexes kept as line numbers. `;` and brackets are masked so the list stays whole. Whole-line and trailing comments are removed
## (`//` for C++ and JavaScript, a leading `#` for CMake).
function(codeLines file out)
  file(READ "${REPO}/${file}" text)
  string(REPLACE "\r" "" text "${text}")
  string(REPLACE ";" "<SEMI>" text "${text}")
  string(REPLACE "[" "<LB>" text "${text}")
  string(REPLACE "]" "<RB>" text "${text}")
  string(REPLACE "\n" "\n@" text "@${text}")
  string(REPLACE "\n" ";" lines "${text}")
  set(code "")
  foreach(line IN LISTS lines)
    if(file MATCHES "(CMakeLists\\.txt|\\.cmake|\\.yml)$")
      string(REGEX REPLACE "^@[ \t]*#.*$" "@" line "${line}")
    else()
      string(REGEX REPLACE "(^@|[ \t])//.*$" "\\1" line "${line}")
      string(REGEX REPLACE "^@[ \t]*(\\*|/\\*).*$" "@" line "${line}")
    endif()
    list(APPEND code "${line}")
  endforeach()
  set(${out} "${code}" PARENT_SCOPE)
endfunction()

set(codeFiles CMakeLists.txt CMakePresets.json)
foreach(dir lib app bench consumer protocol wasm src test tools cmake .github .ci)
  foreach(extension cpp hpp h js mjs cmake txt json yml)
    file(GLOB_RECURSE found RELATIVE "${REPO}" "${REPO}/${dir}/*.${extension}")
    list(APPEND codeFiles ${found})
  endforeach()
endforeach()
list(FILTER codeFiles EXCLUDE REGEX "(^|/)(build|out|_deps|node_modules)/")
list(REMOVE_ITEM codeFiles ${self})
list(REMOVE_DUPLICATES codeFiles)
list(SORT codeFiles)

# 1: removed symbols. `public` entries must also be named in the breaking list consumers read.
set(removedPublic foldedViewFor sectionViewFor regionView bracesProvider setFallback textsById setAnalysisCacheLimit analysisHits briefJson liveSessions LineRange outlinersOf indexedTextId eventLogNdjson jsonFrom
    isPythonPath matchingFoldRegions shellSafe requireSafe
    SUB0CANVAS_BUILD_APP SUB0CANVAS_PERF_GATE SUB0CANVAS_BUILD_CONSUMER_TESTS)
set(removedPrivate S0GitBrowser inlineSpecs stripCumulativeEvents numberRevisions perTurnEvents sub0canvas_treesitter_c_family test_golden_replay)
list(JOIN removedPublic "|" publicPattern)
list(JOIN removedPrivate "|" privatePattern)
set(removedPattern "(^|[^A-Za-z0-9_])(${publicPattern}|${privatePattern})([^A-Za-z0-9_]|$)")

# 2: one home per helper, as `name@definition regex@allowed files` (the files separated by `,`). A line ending in `;` is a declaration or a call, not a definition.
set(homes
  "eprintln@void eprintln[ ]*[(]@app/cli_util.hpp"
  "fail@noreturn<RB><RB> void fail[ ]*[(]@app/cli_util.hpp,app/cli_util.cpp"
  "parseCount@expected<std::size_t, CliError> parseCount[ ]*[(]@app/cli_util.hpp,app/cli_util.cpp"
  "carryName@(string|string_view|char[ ]*[*])[ ]+(projection::)?carryName[ ]*[(]@lib/src/block_index.cpp,lib/internal/block_json.hpp,lib/tests/test_support.hpp"
  "confidenceName@(string|string_view|char[ ]*[*])[ ]+(projection::)?confidenceName[ ]*[(]@lib/src/layer.cpp,lib/src/layer_json.hpp,lib/tests/test_support.hpp"
  "namedChild@TSNode namedChild[ ]*[(]@lib/src/treesitter_engine.hpp"
  "leadingTargets@void leadingTargets[ ]*[(]@lib/src/outline_targets.hpp"
  "splitViews@(vector<[A-Za-z:_]+>|Strings)[ ]+splitViews[ ]*[(]@lib/internal/scan.hpp"
  "splitLines@(vector<[A-Za-z:_]+>|Strings)[ ]+splitLines[ ]*[(]@lib/internal/scan.hpp,lib/tests/test_support.hpp"
  "joinLines@string[ ]+joinLines[ ]*[(]@lib/internal/scan.hpp,lib/tests/test_support.hpp"
  "readStrings@void readStrings[ ]*[(]@lib/internal/json_util.hpp"
  "excerpt@string[ ]+excerpt[ ]*[(]@lib/internal/scan.hpp"
  "rawText@string[ ]+raw(Text|Value)[ ]*[(]@lib/internal/json_util.hpp"
  "hiddenByTags@bool hiddenByTags[ ]*[(]@lib/include/sub0canvas/visibility.hpp"
  "Once@struct Once([^A-Za-z0-9_]|$)@bench/bench_support.hpp"
  "isCode@bool isCode[ ]*[(]@bench/bench_support.hpp"
  "makeCorpus@Corpus makeCorpus[ ]*[(]@bench/bench_support.hpp"
  "builtExecutable@^@(export )?function builtExecutable[ ]*[(]@tools/launch.mjs"
  "startServer@^@(export )?function startServer[ ]*[(]@tools/launch.mjs"
  "slurp@string slurp[ ]*[(]@lib/tests/test_support.hpp,consumer/mock_squad/tests/test_consumer_contract.cpp"
  "repositories@^@(export )?function repositories[ ]*[(]@tools/repos.mjs"
  "builtTool@^@function builtTool[ ]*[(]@test/support.js"
  "startCanvasServer@^@async function startCanvasServer[ ]*[(]@test/support.js"
  "evaluateViewJson@expected<.+>[ ]+evaluateViewJson[ ]*[(]@lib/src/view_definition.cpp"
  "foldToolJson@expected<.+>[ ]+foldToolJson[ ]*[(]@app/fold_tool.cpp"
  "gitObjectId@^@(export )?function gitObjectId[ ]*[(]@tools/format/layered_doc.js"
  "blobId@^@(export )?function blobId[ ]*[(]@tools/format/layered_doc.js"
  "fileRef@^@(export )?function fileRef[ ]*[(]@tools/format/layered_doc.js"
  "revisionFileName@^@(export )?function revisionFileName[ ]*[(]@tools/format/layered_doc.js"
  "asciiLower@string asciiLower[ ]*[(]@lib/internal/scan.hpp"
  "asciiLowerChar@char asciiLowerChar[ ]*[(]@lib/internal/scan.hpp"
  "stripBom@string_view stripBom[ ]*[(]@lib/internal/scan.hpp"
  "nextToken@string_view nextToken[ ]*[(]@lib/internal/scan.hpp"
  "toCrlf@string toCrlf[ ]*[(]@lib/internal/scan.hpp"
  "lineCount@size_t lineCount[ ]*[(]@lib/internal/scan.hpp"
  "isLowerHex@bool isLowerHex[ ]*[(]@lib/internal/scan.hpp"
  "validUtf8@bool validUtf8[ ]*[(]@lib/internal/json_util.hpp"
  "spansWholeLines@bool spansWholeLines[ ]*[(]@lib/src/treesitter_engine.hpp"
  "outlineNodeOrder@bool outlineNodeOrder[ ]*[(]@lib/src/outline_targets.hpp"
  "finalizeOutline@void finalizeOutline[ ]*[(]@lib/src/outline_targets.hpp"
  "singleLine@string singleLine[ ]*[(]@lib/internal/scan.hpp"
  "trimLeft@string_view trimLeft[ ]*[(]@lib/internal/scan.hpp"
  "trimRight@string_view trimRight[ ]*[(]@lib/internal/scan.hpp"
  "trim@string_view trim[ ]*[(]@lib/internal/scan.hpp"
  "parseConfidence@(Anchor::)?Confidence parseConfidence[ ]*[(]@lib/src/layer.cpp,lib/src/layer_json.hpp"
  "writeWriter@void writeWriter[ ]*[(]@lib/internal/event_json.hpp"
  "readWriter@(bool|void) readWriter[ ]*[(]@lib/internal/event_json.hpp"
  "writeNameSet@void writeNameSet[ ]*[(]@lib/src/store_json.hpp"
  "writeSubscriptionQuery@void writeSubscriptionQuery[ ]*[(]@lib/src/store_json.hpp"
  "readSubscriptionQuery@void readSubscriptionQuery[ ]*[(]@lib/src/store_json.hpp"
  "readPayload@bool readPayload[ ]*[(]@lib/src/store_json.hpp"
  "stampOf@Stamp stampOf[ ]*[(]@lib/src/store_json.hpp"
  "utf8Path@path utf8Path[ ]*[(]@app/cli_util.hpp"
  "portablePath@string portablePath[ ]*[(]@app/cli_util.hpp"
  "isContentId@bool isContentId[ ]*[(]@app/cli_util.hpp"
  "isGitOid@bool isGitOid[ ]*[(]@app/cli_util.hpp"
  "validActorName@bool validActorName[ ]*[(]@app/cli_util.hpp"
  "nowEpochSeconds@int64_t nowEpochSeconds[ ]*[(]@app/cli_util.hpp,app/cli_util.cpp"
  "randomHex@string randomHex[ ]*[(]@app/cli_util.hpp,app/cli_util.cpp"
  "fileHolds@bool fileHolds[ ]*[(]@app/worktree_write.hpp,app/worktree_write.cpp"
  "trimmedRight@string trimmedRight[ ]*[(]@none"
  "writeSet@void writeSet[ ]*[(]@none"
  "writeQuery@void writeQuery[ ]*[(]@none"
  "writeScope@void writeScope[ ]*[(]@none"
  "readScope@void readScope[ ]*[(]@none")

foreach(file IN LISTS codeFiles)
  codeLines("${file}" lines)
  set(n 0)
  foreach(line IN LISTS lines)
    math(EXPR n "${n} + 1")
    if(line MATCHES "${removedPattern}")
      report("${file}:${n}" "'${CMAKE_MATCH_2}' was removed and is back")
    endif()
    if(NOT line MATCHES "<SEMI>[ \t]*$")
      foreach(entry IN LISTS homes)
        string(REGEX MATCH "^([^@]+)@(.+)@([^@]+)$" parts "${entry}")
        set(name "${CMAKE_MATCH_1}")
        set(pattern "${CMAKE_MATCH_2}")
        set(allowed "${CMAKE_MATCH_3}")
        string(REPLACE "," ";" allowed "${allowed}")
        if(line MATCHES "${pattern}" AND NOT file IN_LIST allowed)
          report("${file}:${n}" "a second definition of '${name}' (its home: ${allowed})")
        endif()
      endforeach()
    endif()
  endforeach()
  # MinGW brings in the fixed-width types through no other header, and only the full tier builds with it.
  if(file MATCHES "\\.(cpp|hpp)$")
    file(READ "${REPO}/${file}" raw)
    if(raw MATCHES "std::u?int(_fast|_least)?[0-9]+_t|std::u?int(ptr|max)_t" AND NOT raw MATCHES "#include <(cstdint|stdint\\.h)>")
      report("${file}" "uses a fixed-width integer type without <cstdint>")
    endif()
  endif()
endforeach()

file(READ "${REPO}/docs/INTEGRATION.md" integration)
file(READ "${REPO}/CHANGELOG.md" changelog)
foreach(symbol IN LISTS removedPublic)
  if(NOT integration MATCHES "${symbol}" AND NOT changelog MATCHES "${symbol}")
    report("docs/INTEGRATION.md or CHANGELOG.md" "the removed symbol '${symbol}' is not listed for consumers")
  endif()
endforeach()

# 3: committed fixtures are in the one shape.
function(needType json where expected)
  string(JSON type ERROR_VARIABLE error TYPE "${json}" ${ARGN})
  if(error OR NOT type STREQUAL expected)
    list(JOIN ARGN "." member)
    message(SEND_ERROR "${where}: ${member} must be a ${expected}")
    math(EXPR count "${violations} + 1")
    set(violations ${count} PARENT_SCOPE)
  endif()
endfunction()

file(GLOB_RECURSE turnFiles RELATIVE "${REPO}" "${REPO}/fixtures/*turn-*.json")
list(FILTER turnFiles INCLUDE REGEX "/layers/turn-[0-9]+\\.json$")
list(LENGTH turnFiles turnCount)
if(turnCount LESS 20)
  report("fixtures" "only ${turnCount} turn files found: the shape check is not looking where they are")
endif()
foreach(file IN LISTS turnFiles)
  file(READ "${REPO}/${file}" turn)
  needType("${turn}" "${file}" NUMBER eventsFrom)
  string(JSON fileCount ERROR_VARIABLE error LENGTH "${turn}" files)
  if(NOT error AND fileCount GREATER 0)
    math(EXPR last "${fileCount} - 1")
    foreach(i RANGE ${last})
      string(JSON path MEMBER "${turn}" files ${i})
      needType("${turn}" "${file}" NUMBER files "${path}" revision)
      needType("${turn}" "${file}" STRING files "${path}" revisionId)
      needType("${turn}" "${file}" STRING files "${path}" textId)
      string(JSON inline ERROR_VARIABLE noInline TYPE "${turn}" files "${path}" text)
      if(NOT noInline)
        report("${file}" "files.${path} has an inline text")
      endif()
    endforeach()
  endif()
  string(JSON layerCount ERROR_VARIABLE error LENGTH "${turn}" layers)
  if(NOT error AND layerCount GREATER 0)
    math(EXPR lastLayer "${layerCount} - 1")
    foreach(l RANGE ${lastLayer})
      string(JSON layer MEMBER "${turn}" layers ${l})
      string(JSON itemCount LENGTH "${turn}" layers "${layer}")
      if(itemCount GREATER 0)
        math(EXPR lastItem "${itemCount} - 1")
        foreach(i RANGE ${lastItem})
          needType("${turn}" "${file}" STRING layers "${layer}" ${i} id)
        endforeach()
      endif()
    endforeach()
  endif()
endforeach()

file(GLOB_RECURSE revisionFiles RELATIVE "${REPO}" "${REPO}/fixtures/*.r[0-9]*")
list(FILTER revisionFiles INCLUDE REGEX "/canvas/[^/]+\\.r[0-9]+$")
foreach(file IN LISTS revisionFiles)
  string(REGEX MATCH "^(.*)/canvas/([^/]+)\\.r[0-9]+$" parts "${file}")
  set(attempt "${CMAKE_MATCH_1}")
  string(REPLACE "%2F" "/" path "${CMAKE_MATCH_2}")
  string(REPLACE "%25" "%" path "${path}")
  file(READ "${REPO}/${attempt}/canvas.json" canvas)
  string(JSON revision ERROR_VARIABLE error GET "${canvas}" files "${path}")
  if(error)
    report("${file}" "names '${path}', which its canvas.json does not (a path is written with %2F for '/' and %25 for '%')")
  endif()
endforeach()

# 4: no unused option, and no preset or CI setting the build does not read.
file(READ "${REPO}/CMakeLists.txt" lists)
file(GLOB_RECURSE modules "${REPO}/cmake/*.cmake")
foreach(module IN LISTS modules)
  file(READ "${module}" text)
  string(APPEND lists "\n${text}")
endforeach()
string(REGEX MATCHALL "option[(]SUB0CANVAS_[A-Z0-9_]+" options "${lists}")
foreach(declared IN LISTS options)
  string(REPLACE "option(" "" name "${declared}")
  string(REGEX MATCHALL "${name}([^A-Z0-9_]|$)" uses "${lists}")
  list(LENGTH uses count)
  if(count LESS 2)
    report("CMakeLists.txt" "the option ${name} is declared and never used")
  endif()
endforeach()
file(GLOB_RECURSE settings "${REPO}/.github/*.yml" "${REPO}/.ci/*.json")
foreach(setting IN LISTS settings ITEMS "${REPO}/CMakePresets.json")
  file(READ "${setting}" text)
  string(REGEX MATCHALL "SUB0CANVAS_[A-Z0-9_]+" names "${text}")
  list(REMOVE_DUPLICATES names)
  foreach(name IN LISTS names)
    if(NOT lists MATCHES "${name}([^A-Z0-9_]|$)")
      file(RELATIVE_PATH shown "${REPO}" "${setting}")
      report("${shown}" "sets ${name}, which the build does not read")
    endif()
  endforeach()
endforeach()

file(GLOB_RECURSE outlineSources "${REPO}/lib/src/*.cpp" "${REPO}/lib/internal/*.hpp" "${REPO}/lib/include/*.hpp")
foreach(source IN LISTS outlineSources)
  file(READ "${source}" contents)
  if(contents MATCHES "IndentProvider|indentProvider|indentTargets")
    message(SEND_ERROR "${source}: use the default language registry for Python outlines")
    math(EXPR violations "${violations} + 1")
  endif()
endforeach()

if(violations EQUAL 0)
  message(STATUS "check_one_account: no violations (${turnCount} fixture turns)")
else()
  message(FATAL_ERROR "check_one_account: ${violations} violation(s)")
endif()
