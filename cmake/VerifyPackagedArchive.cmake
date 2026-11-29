if(NOT DEFINED BUILD_DIR)
    message(FATAL_ERROR "Pass -DBUILD_DIR=<CPack output directory>")
endif()

cmake_path(ABSOLUTE_PATH BUILD_DIR NORMALIZE OUTPUT_VARIABLE _build_dir)

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    set(_archive_pattern "${_build_dir}/DishSoap-*-Linux.tar.gz")
elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
    # The ZIP has the same payload as the DMG and can be extracted portably by
    # CMake without mounting a disk image.
    set(_archive_pattern "${_build_dir}/DishSoap-*-Darwin.zip")
elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
    set(_archive_pattern "${_build_dir}/DishSoap-*-Windows.zip")
else()
    message(FATAL_ERROR "Unsupported package host: ${CMAKE_HOST_SYSTEM_NAME}")
endif()

file(GLOB _archives LIST_DIRECTORIES FALSE "${_archive_pattern}")
list(LENGTH _archives _archive_count)
if(NOT _archive_count EQUAL 1)
    message(FATAL_ERROR
        "Expected exactly one package matching ${_archive_pattern}, found ${_archive_count}: ${_archives}")
endif()
list(GET _archives 0 _archive)

if(DEFINED EXTRACT_ROOT)
    cmake_path(ABSOLUTE_PATH EXTRACT_ROOT NORMALIZE OUTPUT_VARIABLE _extract_root)
else()
    string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef _extraction_id)
    set(_extract_root "${_build_dir}/package-archive-smoke-${_extraction_id}")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/PackageInventory.cmake")
dishsoap_require_fresh_extraction("${_extract_root}")
file(MAKE_DIRECTORY "${_extract_root}")
file(ARCHIVE_EXTRACT INPUT "${_archive}" DESTINATION "${_extract_root}")

set(ROOT "${_extract_root}")
include("${CMAKE_CURRENT_LIST_DIR}/VerifyInstalledHelpers.cmake")
message(STATUS "Verified freshly extracted package archive: ${_archive}")
