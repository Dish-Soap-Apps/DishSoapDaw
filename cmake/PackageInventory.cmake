# Shared by package verification and its fixture-only regression test.
function(dishsoap_required_notice_files output)
    set(_notices
        "JUCE-LICENSE.md"
        "CLAP-LICENSE.txt"
        "SIGNALSMITH-STRETCH-LICENSE.txt"
        "SIGNALSMITH-LINEAR-LICENSE.txt"
        "ABLETON-LINK-LICENSE.md"
        "ASIO-STANDALONE-LICENSE.txt"
        "INTER-OFL.txt"
        "SPACE-MONO-OFL.txt"
        "VST3-SDK-LICENSE.txt"
        "FLAC-LICENSE.txt"
        "OGG-VORBIS-LICENSE.txt"
        "IJG-JPEG-README.txt"
        "LIBPNG-LICENSE.txt"
        "ZLIB-README.txt"
        "HARFBUZZ-LICENSE.txt"
        "SHEENBIDI-LICENSE.txt")
    set(${output} "${_notices}" PARENT_SCOPE)
endfunction()

function(dishsoap_verify_required_notices root)
    dishsoap_required_notice_files(_notices)
    foreach(_notice IN LISTS _notices)
        if(NOT EXISTS "${root}/licenses/${_notice}")
            message(FATAL_ERROR "Installed package is missing licenses/${_notice}")
        endif()
    endforeach()
endfunction()

function(dishsoap_expected_plugin_bundles output)
    set(_declarations "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/plugins/CMakeLists.txt")
    file(STRINGS "${_declarations}" _lines REGEX "^[ \t]*add_dishsoap_plugin\\(")
    set(_names)
    foreach(_line IN LISTS _lines)
        if(NOT _line MATCHES "^[ \t]*add_dishsoap_plugin\\([^\"]*\"([^\"]+)\"")
            message(FATAL_ERROR "Cannot read the product name from plugin declaration: ${_line}")
        endif()
        list(APPEND _names "${CMAKE_MATCH_1}.vst3")
    endforeach()
    list(LENGTH _names _count)
    list(REMOVE_DUPLICATES _names)
    list(LENGTH _names _unique_count)
    if(_count EQUAL 0 OR NOT _count EQUAL _unique_count)
        message(FATAL_ERROR "Plugin package inventory is empty or has duplicate product names")
    endif()
    set(${output} "${_names}" PARENT_SCOPE)
endfunction()

function(dishsoap_verify_plugin_bundles root expected_names)
    file(GLOB _paths LIST_DIRECTORIES TRUE "${root}/VST3/*.vst3")
    set(_actual)
    foreach(_path IN LISTS _paths)
        if(NOT IS_DIRECTORY "${_path}" OR IS_SYMLINK "${_path}")
            message(FATAL_ERROR "Expected a real VST3 bundle directory: ${_path}")
        endif()
        cmake_path(GET _path FILENAME _name)
        list(APPEND _actual "${_name}")
    endforeach()
    set(_expected ${expected_names})
    list(SORT _expected)
    list(SORT _actual)
    if(NOT "${_actual}" STREQUAL "${_expected}")
        set(_missing ${_expected})
        set(_unexpected ${_actual})
        if(_actual)
            list(REMOVE_ITEM _missing ${_actual})
        endif()
        if(_expected)
            list(REMOVE_ITEM _unexpected ${_expected})
        endif()
        message(FATAL_ERROR "VST3 inventory mismatch. Missing: ${_missing}; unexpected: ${_unexpected}")
    endif()
endfunction()

function(dishsoap_require_fresh_extraction root)
    # Never delete an arbitrary caller-supplied directory. Refuse even an
    # existing empty directory or dangling symlink; the caller chooses a fresh leaf.
    if(EXISTS "${root}" OR IS_SYMLINK "${root}")
        message(FATAL_ERROR "Extraction target already exists; choose a fresh path: ${root}")
    endif()
endfunction()
