cmake_minimum_required(VERSION 3.24)

# ───────────────────────────────────────────────────────────────────────────
#  Dish Soap DAW — top-level build.
#  Monorepo: the host app + (later) one target per bundled plugin + shared DSP.
#  See ROADMAP.md for priorities and docs/ARCHITECTURE.md for architecture.
# ───────────────────────────────────────────────────────────────────────────
project(DishSoap
    VERSION 0.1.0
    DESCRIPTION "Dish Soap DAW — an open-source cross-platform digital audio workstation"
    LANGUAGES C CXX)

# C++17 across every target (JUCE 8 needs at least this).
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Our sources are UTF-8 (comments use box-drawing/em-dash). MSVC otherwise reads
# them in the system codepage and mis-decodes multibyte bytes (warning C4819 /
# wrong literals). Clang and GCC already assume UTF-8. Harmless on all three.
if(MSVC)
    add_compile_options(/utf-8)
    # <cmath> only defines M_PI when asked. The other compilers always do.
    add_compile_definitions(_USE_MATH_DEFINES)
    # Link the C++ runtime in, so a download runs on a PC that has never had
    # the Visual C++ redistributable installed. Set before any target exists.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# A single Debug default so `cmake -B build` "just works" for a newcomer.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

# Keep ordinary and release builds self-contained. Developers who explicitly
# want each freshly built VST3 copied into their per-user plugin directory can
# opt in; packaging and CI must never mutate the host's installed plugins.
option(DISHSOAP_COPY_PLUGINS_AFTER_BUILD
       "Copy built VST3 plugins into the current user's plugin directory"
       OFF)

# Oldest macOS we support (JUCE 8 baseline). Set before any target is created.
if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
endif()

# ── JUCE ────────────────────────────────────────────────────────────────────
# Pulled at configure time so a fresh clone needs no manual submodule step.
# Pinned to a specific stable tag for reproducible builds; bump deliberately.
include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.13
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(JUCE)
include(cmake/JuceGuiFixes.cmake)
include(cmake/JuceAudioFixes.cmake)
include(cmake/JuceThreadFixes.cmake)

# ── CLAP plugin ABI ─────────────────────────────────────────────────────────
# Official MIT-licensed C headers. JUCE does not provide a CLAP host, so Dish
# Soap's adapter lives in src/app/hosting and presents CLAP through JUCE's
# AudioPluginFormat/AudioPluginInstance boundary. Pin releases deliberately.
FetchContent_Declare(clap
    GIT_REPOSITORY https://github.com/free-audio/clap.git
    GIT_TAG        1.2.10
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  _dishsoap_fetch_only)
FetchContent_MakeAvailable(clap)
add_library(dishsoap_clap_sdk INTERFACE)
target_include_directories(dishsoap_clap_sdk INTERFACE "${clap_SOURCE_DIR}/include")

# ── Signalsmith Stretch ─────────────────────────────────────────────────────
# MIT-licensed, header-only real-time time-stretch / pitch-shift. Its own
# CMakeLists chains in signalsmith-linear (FFTs) automatically, so we just link
# the `signalsmith-stretch` INTERFACE target. Pinned to a commit for repro.
FetchContent_Declare(signalsmith-stretch
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/signalsmith-stretch.git
    GIT_TAG        57b93f4e9206a089a45387eaa39bdc9f310d3308
    GIT_SHALLOW    FALSE)
FetchContent_MakeAvailable(signalsmith-stretch)

# ── Ableton Link ────────────────────────────────────────────────────────
# GPLv2+ header-only local-network tempo/beat/phase synchronisation. Link uses
# standalone Asio from its submodule, so the recursive fetch is intentional.
# Keep this pinned: Link is transport infrastructure, not a floating feature.
FetchContent_Declare(ableton_link
    GIT_REPOSITORY https://github.com/Ableton/link.git
    GIT_TAG        Link-4.0
    GIT_SHALLOW    TRUE
    GIT_SUBMODULES_RECURSE TRUE
    # Populate the SDK without adding its examples/tests as project targets.
    SOURCE_SUBDIR  _dishsoap_fetch_only)
FetchContent_MakeAvailable(ableton_link)
include("${ableton_link_SOURCE_DIR}/AbletonLinkConfig.cmake")

enable_testing()

add_subdirectory(src/shared)    # reusable DSP/core (header-only); must precede consumers
add_subdirectory(src/app)
add_subdirectory(src/audio)     # Dish Soap Audio - the bundled standalone audio editor
add_subdirectory(src/plugins)   # bundled instruments & effects (Phase 8)
add_subdirectory(tests)

# Explicitly invoked by CI after the ordinary suites. Both GUI applications
# must finish constructing, enter the message loop and service their
# self-exit timer. External CI step timeouts catch constructor/startup stalls.
add_custom_target(DishSoapStartupSmoke
    COMMAND $<TARGET_FILE:DishSoapApp> --startup-smoke
    COMMAND $<TARGET_FILE:DishSoapAudio> --startup-smoke
    DEPENDS DishSoapApp DishSoapAudio
    USES_TERMINAL
    VERBATIM)

# Release packaging (install rules + CPack). Last, so it sees every target and
# the plugin list recorded in src/plugins.
include(cmake/Packaging.cmake)
