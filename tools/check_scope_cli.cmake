function(scope_call status output)
  execute_process(COMMAND "${SCOPE_EXE}" scope ${ARGN}
    RESULT_VARIABLE actual OUTPUT_VARIABLE result ERROR_VARIABLE diagnostics)
  if(NOT actual STREQUAL status OR NOT "${result}${diagnostics}" MATCHES "${output}")
    message(FATAL_ERROR "scope ${ARGN} returned ${actual}; expected ${status} and '${output}'\n${result}${diagnostics}")
  endif()
  set(scope_output "${result}" PARENT_SCOPE)
endfunction()

file(REMOVE_RECURSE "${SCOPE_TEST_DIR}")
set(root "${SCOPE_TEST_DIR}/live root")
set(archive "${SCOPE_TEST_DIR}/run archive")
set(scope "project/run")
file(MAKE_DIRECTORY "${root}/${scope}/attempt")
set(parent_event [=[{"kind":"note@1","writer":{"namespace":"project","writer":"parent"},"lamport":2,"subject":"run/work","payload":{}}]=])
set(run_event [=[{"kind":"note@1","writer":{"namespace":"project","writer":"run"},"lamport":1,"subject":"run/work","payload":{}}]=])
set(attempt_event [=[{"kind":"note@1","writer":{"namespace":"project","writer":"attempt"},"lamport":3,"subject":"run/work","payload":{}}]=])
file(WRITE "${root}/project/parent.ndjson" "{\"schema\":\"canvas-events-1\",\"document\":\"project\",\"scope\":\"project\"}\n${parent_event}\n")
file(WRITE "${root}/${scope}/run.ndjson" "{\"schema\":\"canvas-events-1\",\"document\":\"${scope}\",\"scope\":\"${scope}\"}\n${run_event}\n")
file(WRITE "${root}/${scope}/attempt/attempt.ndjson"
  "{\"schema\":\"canvas-events-1\",\"document\":\"${scope}\",\"scope\":\"${scope}/attempt\"}\n${attempt_event}\n")
# Canvas content IDs are Git blob IDs. This is the ID of the exact body below.
set(body_id "dd8512e13ff16d0c1fd321a6a4f3a14295cb8256")
string(SUBSTRING "${body_id}" 0 2 shard)
string(SUBSTRING "${body_id}" 2 -1 leaf)
file(MAKE_DIRECTORY "${root}/.bodies/${shard}")
file(WRITE "${root}/.bodies/${shard}/${leaf}" "captured reply")

scope_call(0 "scope archive.*--body" --help)
scope_call(2 "archive needs" archive "${root}" "${scope}")
scope_call(1 "must be sealed" archive "${root}" "${scope}" "${archive}")
scope_call(2 "unexpected argument" seal "${root}" "${scope}" extra)
scope_call(0 "sealed 2" seal "${root}" "${scope}")
scope_call(0 "sealed 0" seal "${root}" "${scope}")
scope_call(1 "outside" archive "${root}" "${scope}" "${root}/inside")
scope_call(1 "not held" archive "${root}" "${scope}" "${archive}" --body 0000000000000000000000000000000000000000)
scope_call(2 "--body needs a value" archive "${root}" "${scope}" "${archive}" --body)
scope_call(0 "archived" archive "${root}" "${scope}" "${archive}" --body "${body_id}")
if(NOT EXISTS "${root}/${scope}/run.ndjson" OR NOT EXISTS "${archive}/.bodies/${shard}/${leaf}")
  message(FATAL_ERROR "archiving must keep its live input and copy requested bodies")
endif()
scope_call(1 "exists already" archive "${root}" "${scope}" "${archive}")
scope_call(0 "verified 3 events" verify "${archive}")
scope_call(0 "\"writer\":\"run\".*\"writer\":\"parent\".*\"writer\":\"attempt\"" events "${archive}")
if(NOT scope_output MATCHES "^\\{.*\n$")
  message(FATAL_ERROR "archive event export must be NDJSON without a status banner\n${scope_output}")
endif()
file(APPEND "${archive}/${scope}/run.ndjson" "damage")
scope_call(1 "not what the manifest names" events "${archive}")
if(NOT scope_output STREQUAL "")
  message(FATAL_ERROR "an invalid archive produced event output")
endif()

# A receiving scope runs through the native store policy and consumes the final per-writer frontier.
set(source "${SCOPE_TEST_DIR}/provider root")
set(receiving "${SCOPE_TEST_DIR}/provider archive")
file(MAKE_DIRECTORY "${source}/p/a")
file(WRITE "${source}/p/a/w.ndjson" [=[{"schema":"canvas-events-1","document":"fixture","scope":"p/a"}
{"kind":"item.put@1","writer":{"namespace":"p","writer":"w"},"lamport":9007199254740993,"subject":"issues/visible","payload":{"layer":"issues","title":"visible"}}
{"kind":"item.put@1","writer":{"namespace":"p","writer":"w"},"lamport":9007199254740994,"subject":"issues/hidden","payload":{"layer":"issues","title":"stays private"}}
{"kind":"item.tag@1","writer":{"namespace":"p","writer":"w"},"lamport":9007199254740995,"subject":"issues/hidden","payload":{"tag":"private/me"}}
]=])
scope_call(0 "sealed 1" seal "${source}" p/a)
scope_call(0 "archived" archive "${source}" p/a "${receiving}")
set(input "${SCOPE_TEST_DIR}/provider-request.ndjson")
file(WRITE "${input}" [=[{"schema":"canvas-archive-provider-1","op":"manifest","id":"manifest"}
{"schema":"canvas-archive-provider-1","op":"changes","id":"first","cursor":null,"frontier":"{\"format\":\"frontier-1\",\"writers\":[]}"}
{"schema":"canvas-archive-provider-1","op":"changes","id":"resume","cursor":null,"frontier":"{\"format\":\"frontier-1\",\"writers\":[{\"namespace\":\"p\",\"writer\":\"w\",\"lamport\":9007199254740995}]}"}
{"schema":"canvas-archive-provider-1","op":"changes","id":"policy","hiddenTagPrefixes":[]}
{"schema":"canvas-archive-provider-1","op":"layer","id":"layer"}
]=])
execute_process(COMMAND "${SCOPE_EXE}" scope provider "${receiving}" INPUT_FILE "${input}"
  RESULT_VARIABLE status OUTPUT_VARIABLE replies ERROR_VARIABLE errors)
if(NOT status EQUAL 0 OR NOT replies MATCHES "\"id\":\"manifest\".*\"documents\":\\[\\]"
   OR NOT replies MATCHES "\"id\":\"first\"[^\n]*issues/visible[^\n]*9007199254740995"
   OR NOT replies MATCHES "\"id\":\"resume\"[^\n]*\"entries\":\\[\\]"
   OR NOT replies MATCHES "\"id\":\"policy\"[^\n]*unknown-field"
   OR NOT replies MATCHES "\"id\":\"layer\"[^\n]*unknown-op"
   OR replies MATCHES "issues/hidden|stays private|private/me")
  message(FATAL_ERROR "unexpected native archive provider replies (status ${status})\n${replies}\n${errors}")
endif()
