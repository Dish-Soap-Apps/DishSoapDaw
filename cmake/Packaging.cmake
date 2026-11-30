# ── Release packaging ────────────────────────────────────────────────────────
# Installs a self-contained Dish Soap distribution and drives CPack to build a
# per-OS archive. Included from the top-level CMakeLists AFTER every target
# exists (it reads the plugin list recorded by add_dishsoap_plugin).
#
# Layout of the staged package (same on every OS):
#   <root>/
#     Dish Soap(.app|.exe)          the DAW
#     Dish Soap Plugin Scanner      crash-isolated discovery helper (Win/Linux sibling)
#     Dish Soap Plugin Worker       runtime-isolation helper (Win/Linux sibling)
#     dishsoap-mcp                  opt-in agent-access helper (Win/Linux sibling)
#     Dish Soap Audio(.app|.exe)    the standalone audio editor
#     VST3/<Product>.vst3           every bundled instrument + effect
#     LICENSE, README.md, guides and bug-report template
#
# Local test builds have no Developer ID signature; identity signing and
# notarisation are left to a downstream release step. macOS bundles receive a
# final timestamp-free ad-hoc signature after staging so CPack cannot leave a
# stale intermediate JUCE signature behind. This local seal does not establish
# publisher identity or Gatekeeper acceptance on a tester's machine.

# ── The two applications ─────────────────────────────────────────────────────
# BUNDLE covers the macOS .app; RUNTIME covers the Windows .exe and the bare
# Linux executable. A GUI app target from juce_add_gui_app is a MACOSX_BUNDLE,
# so CMake copies the whole .app.
# Everything we ship goes in one component so CPack can exclude the install
# rules that the FetchContent subprojects (Signalsmith) drop into the default
# component (their bin/ include/ lib/ — not for end users).
install(TARGETS DishSoapApp DishSoapAudio
        BUNDLE  DESTINATION . COMPONENT dishsoap
        RUNTIME DESTINATION . COMPONENT dishsoap)

# On macOS the helper copies live inside Dish Soap.app/Contents/MacOS and are
# carried by the bundle install above. Windows and Linux install a bare DAW
# executable, so its scanner, runtime worker and agent-access helper
# (dishsoap-mcp, see docs/AGENT_ACCESS.md) must be explicit siblings;
# helperBesideCurrentExecutable() intentionally depends on this layout.
if(NOT APPLE)
    install(TARGETS DishSoapPluginScanner DishSoapPluginWorker DishSoapMcpBridge
            RUNTIME DESTINATION . COMPONENT dishsoap)
endif()

# ── Bundled VST3 plugins ─────────────────────────────────────────────────────
# JUCE lays each format target's artefact out identically on all platforms:
#   <artefacts>/<Config>/VST3/<Product>.vst3/Contents/<arch>/<module>
# so the .vst3 bundle root is two directories above the built module. Installing
# the CONTENTS (trailing slash) into an explicitly named "<Product>.vst3"
# destination avoids any basename ambiguity from the ".." in the source path.
get_property(_dsp_targets  GLOBAL PROPERTY DISHSOAP_PLUGIN_TARGETS)
get_property(_dsp_products GLOBAL PROPERTY DISHSOAP_PLUGIN_PRODUCTS)

# Build precisely the payload before invoking CPack. The ordinary all-target
# build also includes every plugin's Standalone wrapper and developer tools;
# those remain available but are not prerequisites for a distribution archive.
add_custom_target(DishSoapDistribution)
add_dependencies(DishSoapDistribution
    DishSoapApp DishSoapAudio DishSoapPluginScanner DishSoapPluginWorker DishSoapMcpBridge)

# CPack invokes the Makefiles generator's preinstall target. Its default all
# dependency would rebuild every standalone/test/developer target even after
# DishSoapDistribution succeeded. Installation/packages consume built artifacts;
# explicitly build the distribution and test gates first (see RELEASE.md).
set(CMAKE_SKIP_INSTALL_ALL_DEPENDENCY TRUE)

if(_dsp_targets)
    list(LENGTH _dsp_targets _dsp_count)
    math(EXPR _dsp_last "${_dsp_count} - 1")
    foreach(_i RANGE ${_dsp_last})
        list(GET _dsp_targets  ${_i} _t)
        list(GET _dsp_products ${_i} _p)
        add_dependencies(DishSoapDistribution ${_t}_VST3)
        install(DIRECTORY "$<TARGET_FILE_DIR:${_t}_VST3>/../../"
                DESTINATION "VST3/${_p}.vst3"
                COMPONENT dishsoap
                USE_SOURCE_PERMISSIONS)
    endforeach()
endif()

# ── Docs alongside the binaries ──────────────────────────────────────────────
install(FILES "${CMAKE_SOURCE_DIR}/LICENSE"
              "${CMAKE_SOURCE_DIR}/README.md"
              "${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
              "${CMAKE_SOURCE_DIR}/docs/DUCK_GUIDE.md"
              "${CMAKE_SOURCE_DIR}/docs/BUG_REPORT_TEMPLATE.md"
        DESTINATION . COMPONENT dishsoap)

function(dishsoap_require_content_sha256 source expected)
    if(NOT EXISTS "${source}")
        message(FATAL_ERROR "Required embedded content is missing: ${source}")
    endif()
    file(SHA256 "${source}" actual)
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR
            "Embedded content changed without an inventory update: ${source}. "
            "Expected ${expected}; found ${actual}")
    endif()
endfunction()

# These hashes are also recorded in THIRD_PARTY_NOTICES.md. Replacing a font or
# brand asset is intentional work: update its attribution/identity and this
# guard in the same change instead of silently altering a release payload.
dishsoap_require_content_sha256(
    "${CMAKE_SOURCE_DIR}/src/app/ui/theme/fonts/InterRegular.ttf"
    "40d692fce188e4471e2b3cba937be967878f631ad3ebbbdcd587687c7ebe0c82")
dishsoap_require_content_sha256(
    "${CMAKE_SOURCE_DIR}/src/app/ui/theme/fonts/InterSemiBold.ttf"
    "78a843fade9d4612a5567302fb595b56976eb5fcebf4fea5a5912d638bafcde3")
dishsoap_require_content_sha256(
    "${CMAKE_SOURCE_DIR}/src/app/ui/theme/fonts/SpaceMonoRegular.ttf"
    "95837e182baeeada83368f7748db28357f0a1b75c6b84ff7065b5edf933c8e18")
dishsoap_require_content_sha256(
    "${CMAKE_SOURCE_DIR}/design/brand/DishSoapMark.png"
    "29358b482108ccebaa7fbea1273115eea7349661c1e12661f0f1df978664d5de")
dishsoap_require_content_sha256(
    "${CMAKE_SOURCE_DIR}/design/brand/DishSoapMarkSmall.svg"
    "fa237162c5462055b03cdcc7353d51658ae71c62110d85ac0aa7ecc665f72a1b")
dishsoap_require_content_sha256(
    "${CMAKE_SOURCE_DIR}/design/brand/DishSoapWordmark.png"
    "e8efcd4aabda5198a91d7108a5d116c20014d47b05606925d1400d9b64db2edd")

function(dishsoap_install_license source output_name)
    if(NOT EXISTS "${source}")
        message(FATAL_ERROR "Required third-party license is missing: ${source}")
    endif()
    install(FILES "${source}"
            DESTINATION licenses
            RENAME "${output_name}"
            COMPONENT dishsoap)
    set_property(GLOBAL APPEND PROPERTY DISHSOAP_INSTALLED_NOTICE_NAMES
                 "${output_name}")
endfunction()

dishsoap_install_license("${juce_SOURCE_DIR}/LICENSE.md"
                         "JUCE-LICENSE.md")
dishsoap_install_license("${clap_SOURCE_DIR}/LICENSE"
                         "CLAP-LICENSE.txt")
dishsoap_install_license("${signalsmith-stretch_SOURCE_DIR}/LICENSE.txt"
                         "SIGNALSMITH-STRETCH-LICENSE.txt")
FetchContent_GetProperties(signalsmith-linear
                           SOURCE_DIR _signalsmith_linear_source_dir)
dishsoap_install_license("${_signalsmith_linear_source_dir}/LICENSE.txt"
                         "SIGNALSMITH-LINEAR-LICENSE.txt")
dishsoap_install_license("${ableton_link_SOURCE_DIR}/LICENSE.md"
                         "ABLETON-LINK-LICENSE.md")
dishsoap_install_license("${ableton_link_SOURCE_DIR}/modules/asio-standalone/asio/LICENSE_1_0.txt"
                         "ASIO-STANDALONE-LICENSE.txt")
dishsoap_install_license("${CMAKE_SOURCE_DIR}/src/app/ui/theme/fonts/OFL-Inter.txt"
                         "INTER-OFL.txt")
dishsoap_install_license("${CMAKE_SOURCE_DIR}/src/app/ui/theme/fonts/OFL-SpaceMono.txt"
                         "SPACE-MONO-OFL.txt")

# JUCE compiles these third-party sources into the modules used by the apps,
# helpers, and VST3 products. Install the exact notices from the pinned JUCE
# source rather than maintaining altered local copies.
set(_juce_modules "${juce_SOURCE_DIR}/modules")
dishsoap_install_license("${_juce_modules}/juce_audio_processors_headless/format_types/VST3_SDK/LICENSE.txt"
                         "VST3-SDK-LICENSE.txt")
dishsoap_install_license("${_juce_modules}/juce_audio_formats/codecs/flac/Flac Licence.txt"
                         "FLAC-LICENSE.txt")
dishsoap_install_license("${_juce_modules}/juce_audio_formats/codecs/oggvorbis/Ogg Vorbis Licence.txt"
                         "OGG-VORBIS-LICENSE.txt")
dishsoap_install_license("${_juce_modules}/juce_graphics/image_formats/jpglib/README"
                         "IJG-JPEG-README.txt")
dishsoap_install_license("${_juce_modules}/juce_graphics/image_formats/pnglib/LICENSE"
                         "LIBPNG-LICENSE.txt")
dishsoap_install_license("${_juce_modules}/juce_core/zip/zlib/README"
                         "ZLIB-README.txt")
dishsoap_install_license("${_juce_modules}/juce_graphics/fonts/harfbuzz/COPYING"
                         "HARFBUZZ-LICENSE.txt")
dishsoap_install_license("${_juce_modules}/juce_graphics/unicode/sheenbidi/LICENSE"
                         "SHEENBIDI-LICENSE.txt")

# Keep the installer and the standalone package verifier on one authoritative
# filename inventory. A dependency change must update both its source mapping
# above and the shared declaration, or configuration fails immediately.
include("${CMAKE_SOURCE_DIR}/cmake/PackageInventory.cmake")
dishsoap_required_notice_files(_declared_notice_names)
get_property(_installed_notice_names GLOBAL
             PROPERTY DISHSOAP_INSTALLED_NOTICE_NAMES)
list(SORT _declared_notice_names)
list(SORT _installed_notice_names)
if(NOT "${_installed_notice_names}" STREQUAL "${_declared_notice_names}")
    message(FATAL_ERROR
        "Packaged third-party notice mapping does not match the declared inventory. "
        "Installer: ${_installed_notice_names}; declared: ${_declared_notice_names}")
endif()

# JUCE ad-hoc-signs linked macOS binaries before their final bundle resources
# and generated VST3 moduleinfo are necessarily in place. Copying those bundles
# verbatim can therefore package a stale resource seal. Re-sign the completed
# staged bundles (and nested helpers) after every install rule has run. This is
# deliberately ad-hoc and timestamp-free; downstream Developer ID signing and
# notarisation still happen after packaging.
if(APPLE)
    install(CODE [[
        file(GLOB _dishsoap_macos_bundles LIST_DIRECTORIES TRUE
             "${CMAKE_INSTALL_PREFIX}/*.app"
             "${CMAKE_INSTALL_PREFIX}/VST3/*.vst3")
        foreach(_bundle IN LISTS _dishsoap_macos_bundles)
            execute_process(
                COMMAND /usr/bin/codesign --force --deep --sign - --timestamp=none "${_bundle}"
                RESULT_VARIABLE _codesign_result
                OUTPUT_VARIABLE _codesign_output
                ERROR_VARIABLE _codesign_error)
            if(NOT _codesign_result EQUAL 0)
                message(FATAL_ERROR
                    "Failed to ad-hoc sign staged bundle ${_bundle}: ${_codesign_error}")
            endif()
        endforeach()
        message(STATUS "Ad-hoc signed completed macOS app and VST3 bundles")
    ]] COMPONENT dishsoap)
endif()

# ── CPack ────────────────────────────────────────────────────────────────────
set(CPACK_PACKAGE_NAME              "Dish Soap")
set(CPACK_PACKAGE_VENDOR            "Dish Soap")
set(CPACK_PACKAGE_CONTACT           "https://github.com/EpicureofCrayons")
set(CPACK_PACKAGE_HOMEPAGE_URL       "https://github.com/Dish-Soap-Apps/DishSoapDaw")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
set(CPACK_PACKAGE_VERSION           "${PROJECT_VERSION}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "Dish Soap")
set(CPACK_RESOURCE_FILE_LICENSE     "${CMAKE_SOURCE_DIR}/LICENSE")
set(CPACK_VERBATIM_VARIABLES        ON)
# Emit a checksum beside each archive for tester handoffs; it is an integrity
# check, not an identity signature or substitute for release signing.
set(CPACK_PACKAGE_CHECKSUM          SHA256)
# One combined-component archive named "DishSoap-<ver>-<os>", with the name
# people know the system by (CMake calls macOS "Darwin").
if(APPLE)
    set(_dishsoap_package_os "macOS")
else()
    set(_dishsoap_package_os "${CMAKE_SYSTEM_NAME}")
endif()
set(CPACK_PACKAGE_FILE_NAME
    "DishSoap-${PROJECT_VERSION}-${_dishsoap_package_os}")

# Package ONLY the "dishsoap" component (one archive, structure preserved) so
# the FetchContent subprojects' bin/ include/ lib/ install rules stay out.
set(CPACK_ARCHIVE_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL       dishsoap)
set(CPACK_COMPONENTS_GROUPING  ALL_COMPONENTS_IN_ONE)

# macOS has no disk image on purpose. Dragging only the app out of one would
# leave the VST3 folder behind, and the app finds its own plug-ins there.
if(APPLE OR WIN32)
    set(CPACK_GENERATOR "ZIP")
else()
    set(CPACK_GENERATOR "TGZ")
endif()

include(CPack)
