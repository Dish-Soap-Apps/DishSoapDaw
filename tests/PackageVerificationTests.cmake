cmake_minimum_required(VERSION 3.24)
include("${CMAKE_CURRENT_LIST_DIR}/../cmake/PackageInventory.cmake")

# Fatal-error checks run in children so failure is asserted rather than ending
# this test. No application, signing identity, GUI or audio device is needed.
if(DEFINED CHECK_MODE)
    if(CHECK_MODE STREQUAL "inventory")
        dishsoap_verify_plugin_bundles("${CHECK_ROOT}" "Alpha.vst3;Beta.vst3")
    elseif(CHECK_MODE STREQUAL "fresh")
        dishsoap_require_fresh_extraction("${CHECK_ROOT}")
    elseif(CHECK_MODE STREQUAL "notices")
        dishsoap_verify_required_notices("${CHECK_ROOT}")
    else()
        message(FATAL_ERROR "Unknown fixture check: ${CHECK_MODE}")
    endif()
    return()
endif()

if(NOT DEFINED TEST_BINARY_DIR)
    message(FATAL_ERROR "Pass -DTEST_BINARY_DIR=<fixture output directory>")
endif()
string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef _id)
set(_scratch "${TEST_BINARY_DIR}/package-verification-${_id}")
dishsoap_require_fresh_extraction("${_scratch}")
file(MAKE_DIRECTORY "${_scratch}")

function(expect_check name succeeds expected_message)
    execute_process(COMMAND "${CMAKE_COMMAND}" ${ARGN}
        RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err TIMEOUT 15)
    if(succeeds)
        if(NOT "${_result}" STREQUAL "0")
            message(FATAL_ERROR "${name}: expected success, got ${_result}\n${_out}\n${_err}")
        endif()
    elseif("${_result}" STREQUAL "0" OR NOT "${_out}\n${_err}" MATCHES "${expected_message}")
        message(FATAL_ERROR "${name}: expected rejection '${expected_message}', got ${_result}\n${_out}\n${_err}")
    endif()
    message(STATUS "Passed: ${name}")
endfunction()

function(check_fixture name mode succeeds expected_message)
    expect_check("${name}" "${succeeds}" "${expected_message}"
        "-DCHECK_MODE=${mode}" "-DCHECK_ROOT=${_scratch}/${name}"
        -P "${CMAKE_CURRENT_FUNCTION_LIST_FILE}")
endfunction()

# The production declaration parser must find the full, unique, named suite.
dishsoap_expected_plugin_bundles(_declared)
list(LENGTH _declared _count)
if(_count LESS 2 OR NOT "Dish Soap Amp.vst3" IN_LIST _declared
                OR NOT "Dish Soap Guitar.vst3" IN_LIST _declared)
    message(FATAL_ERROR "Authoritative plugin inventory did not include the expected products")
endif()
foreach(_bundle IN LISTS _declared)
    file(MAKE_DIRECTORY "${_scratch}/declared/VST3/${_bundle}")
endforeach()
dishsoap_verify_plugin_bundles("${_scratch}/declared" "${_declared}")
message(STATUS "Passed: authoritative inventory (${_count} plugins)")

file(MAKE_DIRECTORY "${_scratch}/exact/VST3/Beta.vst3" "${_scratch}/exact/VST3/Alpha.vst3")
check_fixture(exact inventory TRUE "")

file(MAKE_DIRECTORY "${_scratch}/wrong-name/VST3/Alpha.vst3" "${_scratch}/wrong-name/VST3/Gamma.vst3")
check_fixture(wrong-name inventory FALSE "Missing: Beta.vst3; unexpected: Gamma.vst3")

file(MAKE_DIRECTORY "${_scratch}/missing/VST3/Alpha.vst3")
check_fixture(missing inventory FALSE "Missing: Beta.vst3")
check_fixture(empty inventory FALSE "VST3 inventory mismatch")

file(MAKE_DIRECTORY "${_scratch}/regular-file/VST3/Beta.vst3")
file(WRITE "${_scratch}/regular-file/VST3/Alpha.vst3" "not a plugin bundle")
check_fixture(regular-file inventory FALSE "Expected a real VST3 bundle directory")

file(MAKE_DIRECTORY "${_scratch}/existing-empty")
check_fixture(existing-empty fresh FALSE "Extraction target already exists")
file(MAKE_DIRECTORY "${_scratch}/existing-data")
file(WRITE "${_scratch}/existing-data/keep.txt" "must survive verification")
check_fixture(existing-data fresh FALSE "Extraction target already exists")
check_fixture(new-directory fresh TRUE "")
if(EXISTS "${_scratch}/new-directory")
    message(FATAL_ERROR "Fresh-path validation must not create the directory itself")
endif()

# The packaged notice list is a release contract, not an informal count. Verify
# both the complete set and the failure produced by one missing transitive
# component notice.
dishsoap_required_notice_files(_notices)
foreach(_notice IN LISTS _notices)
    file(WRITE "${_scratch}/notices/licenses/${_notice}" "notice fixture")
endforeach()
check_fixture(notices notices TRUE "")
file(MAKE_DIRECTORY "${_scratch}/missing-notice/licenses")
foreach(_notice IN LISTS _notices)
    if(NOT _notice STREQUAL "SHEENBIDI-LICENSE.txt")
        file(WRITE "${_scratch}/missing-notice/licenses/${_notice}" "notice fixture")
    endif()
endforeach()
check_fixture(missing-notice notices FALSE
    "Installed package is missing licenses/SHEENBIDI-LICENSE.txt")

file(MAKE_DIRECTORY "${_scratch}/linked-bundle/VST3/Beta.vst3" "${_scratch}/bundle-target")
file(CREATE_LINK "${_scratch}/bundle-target" "${_scratch}/linked-bundle/VST3/Alpha.vst3"
    SYMBOLIC RESULT _link_result)
if("${_link_result}" STREQUAL "0")
    check_fixture(linked-bundle inventory FALSE "Expected a real VST3 bundle directory")
    file(CREATE_LINK "${_scratch}/does-not-exist" "${_scratch}/dangling-extraction"
        SYMBOLIC RESULT _dangling_result)
    if(NOT "${_dangling_result}" STREQUAL "0")
        message(FATAL_ERROR "Could not construct dangling-link fixture: ${_dangling_result}")
    endif()
    check_fixture(dangling-extraction fresh FALSE "Extraction target already exists")
else()
    message(STATUS "Symbolic-link fixtures unavailable on this host: ${_link_result}")
endif()

# Exercise the actual archive entry point too: an existing destination must be
# rejected BEFORE extraction, including when it contains unrelated user data.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    set(_archive_name DishSoap-fixture-Linux.tar.gz)
    set(_archive_options cfz "${_archive_name}" --format=gnutar)
elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
    set(_archive_name DishSoap-fixture-Darwin.zip)
    set(_archive_options cf "${_archive_name}" --format=zip)
elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
    set(_archive_name DishSoap-fixture-Windows.zip)
    set(_archive_options cf "${_archive_name}" --format=zip)
else()
    message(FATAL_ERROR "Unsupported package fixture host: ${CMAKE_HOST_SYSTEM_NAME}")
endif()
file(MAKE_DIRECTORY "${_scratch}/archives")
file(WRITE "${_scratch}/archives/payload.txt" "archive fixture")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar ${_archive_options}
    payload.txt WORKING_DIRECTORY "${_scratch}/archives"
    RESULT_VARIABLE _archive_result)
if(NOT "${_archive_result}" STREQUAL "0")
    message(FATAL_ERROR "Could not create archive fixture: ${_archive_result}")
endif()
expect_check(archive-keeps-existing-folder FALSE "Extraction target already exists"
    "-DBUILD_DIR=${_scratch}/archives" "-DEXTRACT_ROOT=${_scratch}/existing-data"
    -P "${CMAKE_CURRENT_LIST_DIR}/../cmake/VerifyPackagedArchive.cmake")
file(READ "${_scratch}/existing-data/keep.txt" _surviving_data)
if(NOT _surviving_data STREQUAL "must survive verification"
        OR EXISTS "${_scratch}/existing-data/payload.txt")
    message(FATAL_ERROR "Archive verifier modified an existing extraction folder")
endif()

# This deliberately incomplete package reaches the installed-layout check and
# fails there. Two invocations must retain two separate extracted payloads.
foreach(_attempt RANGE 1 2)
    expect_check("default-extraction-${_attempt}" FALSE "Installed package is missing"
        "-DBUILD_DIR=${_scratch}/archives"
        -P "${CMAKE_CURRENT_LIST_DIR}/../cmake/VerifyPackagedArchive.cmake")
endforeach()
file(GLOB _extracted_payloads "${_scratch}/archives/package-archive-smoke-*/payload.txt")
list(LENGTH _extracted_payloads _extraction_count)
if(NOT _extraction_count EQUAL 2)
    message(FATAL_ERROR "Repeated archive verification did not retain two fresh extractions")
endif()
foreach(_payload IN LISTS _extracted_payloads)
    file(READ "${_payload}" _payload_contents)
    if(NOT _payload_contents STREQUAL "archive fixture")
        message(FATAL_ERROR "An extracted fixture was corrupted: ${_payload}")
    endif()
endforeach()
message(STATUS "Package verification regressions passed; fixtures: ${_scratch}")
