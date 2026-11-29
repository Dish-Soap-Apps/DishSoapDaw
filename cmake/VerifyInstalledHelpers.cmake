if(NOT DEFINED ROOT)
    message(FATAL_ERROR "Pass -DROOT=<staged install root>")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/PackageInventory.cmake")

# Keep package completeness tied to the authoritative target list instead of a
# duplicated integer in every CI/package entry point. Callers may still pass an
# explicit count when validating an externally assembled package.
if(NOT DEFINED EXPECTED_VST3_COUNT)
    dishsoap_expected_plugin_bundles(_expected_vst3_bundles)
    list(LENGTH _expected_vst3_bundles EXPECTED_VST3_COUNT)
endif()

if(APPLE)
    set(_bin "${ROOT}/Dish Soap.app/Contents/MacOS")
    set(_suffix "")
    set(_app "${_bin}/Dish Soap")
    set(_audio "${ROOT}/Dish Soap Audio.app/Contents/MacOS/Dish Soap Audio")
elseif(WIN32)
    set(_bin "${ROOT}")
    set(_suffix ".exe")
    set(_app "${ROOT}/Dish Soap.exe")
    set(_audio "${ROOT}/Dish Soap Audio.exe")
else()
    set(_bin "${ROOT}")
    set(_suffix "")
    set(_app "${ROOT}/Dish Soap")
    set(_audio "${ROOT}/Dish Soap Audio")
endif()

dishsoap_required_notice_files(_required_notices)

foreach(_required "${_app}" "${_audio}" "${ROOT}/LICENSE" "${ROOT}/README.md"
                  "${ROOT}/THIRD_PARTY_NOTICES.md" "${ROOT}/BUG_REPORT_TEMPLATE.md")
    if(NOT EXISTS "${_required}")
        message(FATAL_ERROR "Installed package is missing ${_required}")
    endif()
endforeach()

dishsoap_verify_required_notices("${ROOT}")

foreach(_helper "Dish Soap Plugin Scanner" "Dish Soap Plugin Worker" "dishsoap-mcp")
    if(NOT EXISTS "${_bin}/${_helper}${_suffix}")
        message(FATAL_ERROR
            "Installed package is missing ${_bin}/${_helper}${_suffix}")
    endif()
endforeach()

file(GLOB _vst3_bundles LIST_DIRECTORIES TRUE "${ROOT}/VST3/*.vst3")
list(LENGTH _vst3_bundles _vst3_count)
if(_vst3_count EQUAL 0)
    message(FATAL_ERROR "Installed package contains no VST3 bundles")
endif()
if(DEFINED EXPECTED_VST3_COUNT AND NOT _vst3_count EQUAL EXPECTED_VST3_COUNT)
    message(FATAL_ERROR
        "Installed package contains ${_vst3_count} VST3 bundles; expected ${EXPECTED_VST3_COUNT}")
endif()
if(DEFINED _expected_vst3_bundles)
    dishsoap_verify_plugin_bundles("${ROOT}" "${_expected_vst3_bundles}")
endif()

if(APPLE)
    set(_signed_bundles "${ROOT}/Dish Soap.app" "${ROOT}/Dish Soap Audio.app")
    list(APPEND _signed_bundles ${_vst3_bundles})
    foreach(_bundle IN LISTS _signed_bundles)
        execute_process(
            COMMAND /usr/bin/codesign --verify --deep --strict "${_bundle}"
            RESULT_VARIABLE _codesign_result
            OUTPUT_VARIABLE _codesign_output
            ERROR_VARIABLE _codesign_error)
        if(NOT _codesign_result EQUAL 0)
            message(FATAL_ERROR
                "Installed package has an invalid macOS bundle seal at ${_bundle}: ${_codesign_error}")
        endif()
    endforeach()
    message(STATUS "Verified strict ad-hoc seals for both apps and ${_vst3_count} VST3 bundles")
endif()

list(LENGTH _required_notices _notice_count)
message(STATUS
    "Installed apps, docs, ${_notice_count} third-party notices, scanner, runtime worker and ${_vst3_count} VST3 bundles have the required layout")

if(SMOKE_STARTUP)
    foreach(_startup_app "${_app}" "${_audio}")
        execute_process(
            COMMAND "${_startup_app}" --startup-smoke
            WORKING_DIRECTORY "${ROOT}"
            TIMEOUT 60
            RESULT_VARIABLE _startup_result
            OUTPUT_VARIABLE _startup_output
            ERROR_VARIABLE _startup_error)
        if(NOT "${_startup_result}" STREQUAL "0")
            message(FATAL_ERROR
                "Packaged startup smoke failed for ${_startup_app} "
                "(${_startup_result})\nstdout:\n${_startup_output}\nstderr:\n${_startup_error}")
        endif()
    endforeach()
    message(STATUS "Packaged startup smoke passed for both applications")
endif()
