if (NOT DEFINED RENDERER OR NOT DEFINED VALIDATOR
    OR NOT DEFINED FIXTURE_DIR OR NOT DEFINED OUTPUT_DIR)
    message (FATAL_ERROR "Missing vocal render determinism test input.")
endif()

file (REMOVE_RECURSE "${OUTPUT_DIR}")

function (render_protocol_seven)
    execute_process (
        COMMAND "${RENDERER}" "${FIXTURE_DIR}" "${OUTPUT_DIR}"
        RESULT_VARIABLE render_result
        OUTPUT_QUIET
        ERROR_VARIABLE render_error)
    if (NOT render_result EQUAL 0)
        message (FATAL_ERROR
            "Protocol-7 listening render failed: ${render_error}")
    endif()
endfunction()

render_protocol_seven()
set (manifest "${OUTPUT_DIR}/session-manifest.json")
set (page "${OUTPUT_DIR}/index.html")
set (belt "${OUTPUT_DIR}/belt-strong-mono.wav")
foreach (artifact IN ITEMS "${manifest}" "${page}" "${belt}")
    if (NOT EXISTS "${artifact}")
        message (FATAL_ERROR "Missing rendered artifact: ${artifact}")
    endif()
endforeach()
file (SHA256 "${manifest}" first_manifest_hash)
file (SHA256 "${page}" first_page_hash)
file (SHA256 "${belt}" first_belt_hash)

render_protocol_seven()
file (SHA256 "${manifest}" second_manifest_hash)
file (SHA256 "${page}" second_page_hash)
file (SHA256 "${belt}" second_belt_hash)
if (NOT first_manifest_hash STREQUAL second_manifest_hash
    OR NOT first_page_hash STREQUAL second_page_hash
    OR NOT first_belt_hash STREQUAL second_belt_hash)
    message (FATAL_ERROR
        "Protocol-7 listening evidence is not repeat-render deterministic.")
endif()

execute_process (
    COMMAND "${VALIDATOR}" --verify-session "${manifest}"
    RESULT_VARIABLE validation_result
    OUTPUT_QUIET
    ERROR_VARIABLE validation_error)
if (NOT validation_result EQUAL 0)
    message (FATAL_ERROR
        "Repeated protocol-7 evidence failed validation: ${validation_error}")
endif()

message (STATUS "Protocol-7 listening evidence is deterministic and intact.")
