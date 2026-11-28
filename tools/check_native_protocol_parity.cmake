# Build one frame from each language mode and read it with the other mode's codec.
set(frame23 "${CMAKE_CURRENT_BINARY_DIR}/native-protocol-cxx23.bin")
set(frame26 "${CMAKE_CURRENT_BINARY_DIR}/native-protocol-cxx26.bin")
execute_process(COMMAND "${PEER23}" --write "${frame23}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${PEER26}" --write "${frame26}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${frame23}" "${frame26}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${PEER23}" --read "${frame26}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${PEER26}" --read "${frame23}" COMMAND_ERROR_IS_FATAL ANY)
