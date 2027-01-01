execute_process(COMMAND "${analyzer}" --mode=strict "--manifest=${manifest}" --environment=Game
    "${CMAKE_CURRENT_LIST_DIR}/invalid_api.luau"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
string(APPEND output "${errors}")
string(REGEX MATCHALL "TypeError:" diagnostics "${output}")
list(LENGTH diagnostics count)
if(status EQUAL 0 OR NOT count EQUAL 4)
    message(FATAL_ERROR "Expected four authoring errors. ${output}")
endif()
foreach(pattern IN ITEMS "Expected this to be 'number'" "Property transform.*read-only" "Property phase.*read-only" "Key 'OnStart' not found")
    if(NOT output MATCHES "${pattern}")
        message(FATAL_ERROR "Missing ${pattern}. ${output}")
    endif()
endforeach()

execute_process(COMMAND "${analyzer}" --mode=strict "--manifest=${manifest}" --environment=Pipeline
    "${CMAKE_CURRENT_LIST_DIR}/invalid_pipeline.luau"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
string(APPEND output "${errors}")
string(REGEX MATCHALL "TypeError:" diagnostics "${output}")
list(LENGTH diagnostics count)
if(status EQUAL 0 OR NOT count EQUAL 3 OR NOT output MATCHES "image: number" OR NOT output MATCHES "buffer: number")
    message(FATAL_ERROR "Expected errors for the template path and both resource tables. ${output}")
endif()
