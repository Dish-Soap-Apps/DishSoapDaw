# ── Offline model tests ──────────────────────────────────────────────────────
# Headless: model timing checks link the offline DSP planner but no GUI or audio
# device, so they still run in CI containers without desktop/audio services.
include(FetchContent)

# Fixture-only packaging safety checks; runnable even before native targets build.
add_test(NAME PackageVerificationTests
    COMMAND "${CMAKE_COMMAND}" "-DTEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/PackageVerificationTests.cmake")

# Interface text with characters beyond ASCII must be decoded as UTF-8, or JUCE
# shows it garbled ("Exported mix →" became "Exported mix â†’").
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME SourceTextEncoding
        COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_SOURCE_DIR}/scripts/check_text_literals.py"
                "${CMAKE_SOURCE_DIR}/src")

    # Translucent theme colours (lineSoft, the shadows, ...) keep their own
    # alpha: withAlpha would replace it, which made Graphite's soft hairlines
    # 40% white and faded High Contrast's to near black.
    add_test(NAME ThemeTokenAlpha
        COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_SOURCE_DIR}/scripts/check_theme_token_alpha.py"
                "${CMAKE_SOURCE_DIR}/src")

    # A release cannot be made without its changelog section and a roadmap
    # review. The first checks that rule; the second, that this version has
    # its section and the roadmap its line.
    add_test(NAME ReleaseNotesTests
        COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/ReleaseNotesTests.py")
    add_test(NAME ReleaseNotesInPlace
        COMMAND "${Python3_EXECUTABLE}" -I -X utf8 "${CMAKE_SOURCE_DIR}/scripts/release_notes.py" --check)

    # Each committed visual baseline set stays whole: every PNG its manifest
    # lists is there with the recorded digest and size, and nothing else is.
    foreach(platform macos linux)
        set(baseline "${CMAKE_SOURCE_DIR}/tests/visual-baseline/${platform}")
        if(EXISTS "${baseline}/manifest.json")
            add_test(NAME VisualBaseline_${platform}
                COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_SOURCE_DIR}/scripts/verify_visual_baseline.py"
                        "${baseline}")
        endif()
    endforeach()
endif()

FetchContent_Declare(Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG        v3.7.1
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(Catch2)

juce_add_console_app(ModelTests PRODUCT_NAME "ModelTests")

target_sources(ModelTests PRIVATE
    ModelTests.cpp
    ProjectMediaSafetyTests.cpp
    ProjectHistoryTests.cpp
    PluginRolesTests.cpp
    # Model sources are compiled directly into each consumer (app and tests)
    # rather than via a shared static lib — a JUCE module linked from two
    # static libraries would land in the final link twice.
    ${CMAKE_SOURCE_DIR}/src/app/model/ProjectModel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/io/MusicXml.cpp
    ${CMAKE_SOURCE_DIR}/src/app/io/ScorePdf.cpp
    ${CMAKE_SOURCE_DIR}/src/app/io/VocalAnalysisCoordinator.cpp)

target_include_directories(ModelTests PRIVATE ${CMAKE_SOURCE_DIR}/src/app)

target_compile_definitions(ModelTests PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(ModelTests PRIVATE
    dishsoap_stretch           # vocal timing edits preflight the production render plan
    juce::juce_data_structures
    juce::juce_audio_basics      # MidiFile, for the MIDI-export round-trip test (headless)
    juce::juce_graphics          # gated vocal editor off-screen painter contract
    Ableton::Link                # phase-alignment helper contract
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME ModelTests COMMAND ModelTests)

# ── Agent access (MCP) tests ─────────────────────────────────────────────────
# Tool handlers against a bare ProjectModel, the offline mix analysis, the
# helper's MCP session and the local-socket transport. Headless.
juce_add_console_app(AgentAccessTests PRODUCT_NAME "AgentAccessTests")

target_sources(AgentAccessTests PRIVATE
    AgentAccessTests.cpp
    ${CMAKE_SOURCE_DIR}/src/app/model/ProjectModel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/agent/AgentAnalysis.cpp
    ${CMAKE_SOURCE_DIR}/src/app/agent/AgentClient.cpp
    ${CMAKE_SOURCE_DIR}/src/app/agent/AgentEditTools.cpp
    ${CMAKE_SOURCE_DIR}/src/app/agent/AgentAutomationTools.cpp
    ${CMAKE_SOURCE_DIR}/src/app/agent/AgentGuide.cpp
    ${CMAKE_SOURCE_DIR}/src/app/agent/AgentProjectTools.cpp
    ${CMAKE_SOURCE_DIR}/src/app/agent/AgentServer.cpp
    ${CMAKE_SOURCE_DIR}/src/app/agent/AgentSocket.cpp
    ${CMAKE_SOURCE_DIR}/src/app/agent/AgentToolCatalog.cpp
    ${CMAKE_SOURCE_DIR}/src/app/agent/AgentTools.cpp
    ${CMAKE_SOURCE_DIR}/src/app/agent/McpSession.cpp)

target_include_directories(AgentAccessTests PRIVATE ${CMAKE_SOURCE_DIR}/src/app)

target_compile_definitions(AgentAccessTests PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_MODAL_LOOPS_PERMITTED=1) # pump the message loop while a server request is handled

target_link_libraries(AgentAccessTests PRIVATE
    DishSoapAgentGuide           # docs/AGENT_GUIDE.md for get_guide
    dishsoap_shared              # windowed-sinc true-peak estimator
    juce::juce_data_structures
    juce::juce_events
    juce::juce_audio_basics
    juce::juce_dsp               # FFT for the spectrum summary
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME AgentAccessTests COMMAND AgentAccessTests)

# ── Offline engine (DSP) tests ───────────────────────────────────────────────
# Drive PlaybackEngine::process() directly with known input samples and assert
# on the OUTPUT buffer — clip placement, pan law, fade envelopes, the built-in
# synth, master gain and PDC, all without an audio device. This is how we catch
# audio-correctness regressions (timing drift, click-inducing discontinuities,
# wrong levels) that a build+launch smoke test can't see.
juce_add_console_app(EngineTests PRODUCT_NAME "EngineTests")

target_sources(EngineTests PRIVATE
    EngineTests.cpp
    MusicalTypingTests.cpp
    TimelineAutomationTests.cpp
    MixerViewTests.cpp
    BrandArtTests.cpp
    GenericEditorTests.cpp
    AudioEditorSafetyTests.cpp
    ClipAudioEditTests.cpp
    SliceEditorTests.cpp
    CleanerWorkflowTests.cpp
    VocalEditorControlsTests.cpp
    VocalBackgroundTests.cpp
    VocalPlaybackCacheTests.cpp
    ReleaseCandidateRegressionTests.cpp
    TransportBarTests.cpp
    TimelineToolbarTests.cpp
    ClipCommandTests.cpp
    SelectionActionBarTests.cpp
    BrowserPanelTests.cpp
    ChainSpineTests.cpp
    EditorPanelTests.cpp
    ShellSurfaceTests.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/PianoRollEditor.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/TimelineView.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/TransportBar.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/BrowserPanel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/EditorPanel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/LauncherPanel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/AudioSettingsPanel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/ScoreEditor.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/DrumGridEditor.cpp
    ${CMAKE_SOURCE_DIR}/src/app/io/MusicXml.cpp
    ${CMAKE_SOURCE_DIR}/src/app/io/ScorePdf.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/SliceEditor.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/theme/DishSoapLookAndFeel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/VocalPitchEditorComponent.cpp
    ${CMAKE_SOURCE_DIR}/src/app/io/VocalAnalysisCoordinator.cpp
    ${CMAKE_SOURCE_DIR}/src/audio/AudioEditorComponent.cpp
    ${CMAKE_SOURCE_DIR}/src/app/model/ProjectModel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/MixerView.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/theme/Fonts.cpp
    ${CMAKE_SOURCE_DIR}/src/app/engine/PlaybackEngine.cpp
    ${CMAKE_SOURCE_DIR}/src/app/io/SampleCache.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/eq/Eq.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/duck/Duck.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/compressor/Compressor.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/limiter/Limiter.cpp)

target_include_directories(EngineTests PRIVATE
    ${CMAKE_SOURCE_DIR}/src/app
    ${CMAKE_SOURCE_DIR}/src/plugins)

# PlaybackEngine.h pulls in juce_audio_processors for the AudioPluginInstance
# type, but the tests never HOST a plugin (slots are always empty). Leaving the
# format hosts off keeps the AU/VST3 framework dependencies (CoreAudioKit etc.)
# out of this headless target.
target_compile_definitions(EngineTests PRIVATE
    JUCE_MODAL_LOOPS_PERMITTED=1 # compile the real cleaner adapter; tests never open its processing dialogs
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=0
    JUCE_PLUGINHOST_AU=0
    DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT=1)

target_link_libraries(EngineTests PRIVATE
    dishsoap_stretch             # the real cleaner's offline editing adapter
    DishSoapData                 # production mixer typefaces
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_audio_formats
    juce::juce_audio_basics
    juce::juce_dsp
    dishsoap_shared              # PlaybackEngine.h now pulls in dsp/Biquad.h
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME EngineTests COMMAND EngineTests)

if(APPLE)
    target_sources(EngineTests PRIVATE MacAccessibilityTests.mm)
    # Deliberately opt-in: real native peers require a logged-in desktop.
    add_custom_target(DishSoapAccessibilitySmoke
        COMMAND $<TARGET_FILE:EngineTests> "[mac-accessibility]"
        DEPENDS EngineTests
        USES_TERMINAL
        VERBATIM)
endif()

# Real hosted audio integration is opt-in and uses current build-tree VST3s.
# The sustained single-instrument check runs on every platform; macOS also
# exercises Apple's installed AUDelay. No audio device or editor is opened.
juce_add_console_app(HostedSessionTests PRODUCT_NAME "HostedSessionTests")
target_sources(HostedSessionTests PRIVATE
    HostedSessionTests.cpp
    ${CMAKE_SOURCE_DIR}/src/app/model/ProjectModel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/engine/PlaybackEngine.cpp
    ${CMAKE_SOURCE_DIR}/src/app/io/SampleCache.cpp
    ${CMAKE_SOURCE_DIR}/src/app/hosting/PluginHost.cpp
    ${CMAKE_SOURCE_DIR}/src/app/hosting/ClapPluginFormat.cpp
    ${CMAKE_SOURCE_DIR}/src/app/hosting/PluginScanIsolation.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/eq/Eq.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/compressor/Compressor.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/limiter/Limiter.cpp)
target_include_directories(HostedSessionTests PRIVATE
    ${CMAKE_SOURCE_DIR}/src/app ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(HostedSessionTests PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JUCE_MODAL_LOOPS_PERMITTED=1 # production scan dialog and deferred AU notification regression
    JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_AU=1
    DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT=1)

# The optional staged-suite test must reject a partial bundle folder. Derive
# its expected inventory from the same targets/products used by packaging,
# including JUCE's declared instrument classification, rather than trusting
# whichever bundles happen to be present in the supplied directory.
get_property(_hosted_plugin_targets GLOBAL PROPERTY DISHSOAP_PLUGIN_TARGETS)
get_property(_hosted_plugin_products GLOBAL PROPERTY DISHSOAP_PLUGIN_PRODUCTS)
list(LENGTH _hosted_plugin_targets _hosted_plugin_count)
math(EXPR _hosted_plugin_last "${_hosted_plugin_count} - 1")
set(_hosted_inventory "<DishSoapBundledSuiteInventory>\n")
foreach(_index RANGE 0 ${_hosted_plugin_last})
    list(GET _hosted_plugin_targets ${_index} _target)
    list(GET _hosted_plugin_products ${_index} _product)
    get_target_property(_is_instrument ${_target} JUCE_IS_SYNTH)
    if(_is_instrument)
        set(_instrument_attribute 1)
    else()
        set(_instrument_attribute 0)
    endif()
    string(REPLACE "&" "&amp;" _product_xml "${_product}")
    string(REPLACE "\"" "&quot;" _product_xml "${_product_xml}")
    string(REPLACE "<" "&lt;" _product_xml "${_product_xml}")
    string(REPLACE ">" "&gt;" _product_xml "${_product_xml}")
    string(APPEND _hosted_inventory
        "  <Bundle product=\"${_product_xml}\" instrument=\"${_instrument_attribute}\"/>\n")
endforeach()
string(APPEND _hosted_inventory "</DishSoapBundledSuiteInventory>\n")
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/hosted-bundle-inventory.xml"
    CONTENT "${_hosted_inventory}")
set_property(SOURCE HostedSessionTests.cpp APPEND PROPERTY COMPILE_DEFINITIONS
    DISHSOAP_SESSION_INVENTORY_PATH="${CMAKE_CURRENT_BINARY_DIR}/hosted-bundle-inventory.xml")
if(APPLE)
    target_compile_definitions(HostedSessionTests PRIVATE
        DISHSOAP_SESSION_EQ_PATH="$<TARGET_BUNDLE_DIR:DishSoapEQ_VST3>"
        DISHSOAP_SESSION_SYNTH_PATH="$<TARGET_BUNDLE_DIR:DishSoapSubSynth_VST3>")
    set(DISHSOAP_HOSTED_TEST_FILTER "[hosted-sustain],[hosted-session],[hosted-dirty-state]")
    set(DISHSOAP_HOSTED_PROFILE_ENV "CFFIXED_USER_HOME=${CMAKE_BINARY_DIR}/hosted-session-smoke-profile")
else()
    # A VST3 library lives at <bundle>/Contents/<architecture>/<module>.
    target_compile_definitions(HostedSessionTests PRIVATE
        DISHSOAP_SESSION_EQ_PATH="$<TARGET_FILE_DIR:DishSoapEQ_VST3>/../../"
        DISHSOAP_SESSION_SYNTH_PATH="$<TARGET_FILE_DIR:DishSoapSubSynth_VST3>/../../")
    set(DISHSOAP_HOSTED_TEST_FILTER "[hosted-sustain]")
    set(DISHSOAP_HOSTED_PROFILE_ENV)
endif()
target_link_libraries(HostedSessionTests PRIVATE
    dishsoap_shared dishsoap_clap_sdk juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_dependencies(HostedSessionTests DishSoapEQ_VST3 DishSoapSubSynth_VST3)
add_custom_target(DishSoapHostedSessionSmoke
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/hosted-session-smoke-profile"
    COMMAND ${CMAKE_COMMAND} -E env
        ${DISHSOAP_HOSTED_PROFILE_ENV}
        "DISHSOAP_SESSION_SETTINGS_DIR=${CMAKE_BINARY_DIR}/hosted-session-smoke-profile"
        "DISHSOAP_SESSION_OUTPUT_DIR=${CMAKE_BINARY_DIR}/hosted-session-smoke-results"
        $<TARGET_FILE:HostedSessionTests> "${DISHSOAP_HOSTED_TEST_FILTER}"
    DEPENDS HostedSessionTests DishSoapEQ_VST3 DishSoapSubSynth_VST3
    USES_TERMINAL VERBATIM)

# ── Devices panel ────────────────────────────────────────────────────────────
# The track inspector, device chain and plug-in browser need a real PluginHost,
# which the headless EngineTests target deliberately leaves out. Nothing here
# loads a plug-in: the test only lays the panel out and measures its controls.
juce_add_console_app(DevicesPanelTests PRODUCT_NAME "DevicesPanelTests")
target_sources(DevicesPanelTests PRIVATE
    DevicesPanelTests.cpp
    ${CMAKE_SOURCE_DIR}/src/app/model/ProjectModel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/engine/PlaybackEngine.cpp
    ${CMAKE_SOURCE_DIR}/src/app/io/SampleCache.cpp
    ${CMAKE_SOURCE_DIR}/src/app/hosting/PluginHost.cpp
    ${CMAKE_SOURCE_DIR}/src/app/hosting/ClapPluginFormat.cpp
    ${CMAKE_SOURCE_DIR}/src/app/hosting/PluginScanIsolation.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/PluginChainPanel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/theme/DishSoapLookAndFeel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/theme/Fonts.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/eq/Eq.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/compressor/Compressor.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/limiter/Limiter.cpp)
target_include_directories(DevicesPanelTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/src/app ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(DevicesPanelTests PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_AU=1
    DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT=1)
target_link_libraries(DevicesPanelTests PRIVATE
    DishSoapData dishsoap_shared dishsoap_clap_sdk juce::juce_audio_utils juce::juce_dsp
    Catch2::Catch2WithMain
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME DevicesPanelTests COMMAND DevicesPanelTests)

# ── Shared DSP tests ─────────────────────────────────────────────────────────
juce_add_console_app(PluginReliabilityTests PRODUCT_NAME "PluginReliabilityTests")
target_sources(PluginReliabilityTests PRIVATE PluginReliabilityTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/distortion/Distortion.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/compressor/Compressor.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/limiter/Limiter.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/gate/Gate.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/tapemachine/TapeMachine.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/spectralmelt/SpectralMelt.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/flanger/Flanger.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/rotary/Rotary.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/harmonizer/Harmonizer.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/drumsynth/DrumSynth.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/bitcrush/BitCrush.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/chorus/Chorus.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/ringmod/RingMod.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/phaser/Phaser.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/imager/Imager.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/deesser/DeEsser.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/reverb/Reverb.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/multiband/Multiband.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/granulator/Granulator.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/radio/Radio.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/vocoder/Vocoder.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/delay/Delay.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/pingpong/PingPong.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/tapedelay/TapeDelay.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/transient/Transient.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/tremolo/Tremolo.cpp)
target_include_directories(PluginReliabilityTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(PluginReliabilityTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1
    DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(PluginReliabilityTests PRIVATE dishsoap_shared
    dishsoap_stretch juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME PluginReliabilityTests COMMAND PluginReliabilityTests)

juce_add_console_app(DuckProcessorTests PRODUCT_NAME "DuckProcessorTests")
target_sources(DuckProcessorTests PRIVATE DuckProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/duck/Duck.cpp)
target_include_directories(DuckProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(DuckProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1)
if(APPLE)
    target_compile_definitions(DuckProcessorTests PRIVATE
        DISHSOAP_DUCK_VST3_PATH="$<TARGET_BUNDLE_DIR:DishSoapDuck_VST3>")
else()
    target_compile_definitions(DuckProcessorTests PRIVATE
        DISHSOAP_DUCK_VST3_PATH="$<TARGET_FILE_DIR:DishSoapDuck_VST3>/../../")
endif()
target_link_libraries(DuckProcessorTests PRIVATE dishsoap_shared
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_dependencies(DuckProcessorTests DishSoapDuck_VST3)
add_test(NAME DuckProcessorTests COMMAND DuckProcessorTests)

# The Glitch plug-in around its engine: the starter pattern, programs, the
# translation of sessions saved by the first Glitch, the pad and the editor.
juce_add_console_app(GlitchProcessorTests PRODUCT_NAME "GlitchProcessorTests")
target_sources(GlitchProcessorTests PRIVATE GlitchProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/glitch/Glitch.cpp)
target_include_directories(GlitchProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(GlitchProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(GlitchProcessorTests PRIVATE dishsoap_shared
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME GlitchProcessorTests COMMAND GlitchProcessorTests)

# Assert the reusable DSP blocks (waveshaper, bit crusher, delay line) behave —
# the building blocks every bundled plugin is made of.
juce_add_console_app(DspTests PRODUCT_NAME "DspTests")

target_sources(DspTests PRIVATE DspTests.cpp AudioSafetyTests.cpp)

target_include_directories(DspTests PRIVATE ${CMAKE_SOURCE_DIR}/src/audio)

target_compile_definitions(DspTests PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(DspTests PRIVATE
    dishsoap_shared
    dishsoap_stretch
    juce::juce_audio_basics
    juce::juce_audio_formats
    juce::juce_dsp          # KeyDetect's FFT + window
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME DspTests COMMAND DspTests)

# The bundled MIDI processors are timing devices, so exercise their actual
# processors across callback boundaries rather than testing only helper math.
juce_add_console_app(MidiFxProcessorTests PRODUCT_NAME "MidiFxProcessorTests")

target_sources(MidiFxProcessorTests PRIVATE
    MidiFxProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/midi-effects/chord/Chord.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/midi-effects/notefilter/NoteFilter.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/midi-effects/humanize/Humanize.cpp)

target_include_directories(MidiFxProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(MidiFxProcessorTests PRIVATE
    DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(MidiFxProcessorTests PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME MidiFxProcessorTests COMMAND MidiFxProcessorTests)

# The arpeggiator's steps sit on the song's grid while the transport plays
# (across later starts, loop jumps and stops) and run free when it is stopped.
juce_add_console_app(ArpeggiatorProcessorTests PRODUCT_NAME "ArpeggiatorProcessorTests")

target_sources(ArpeggiatorProcessorTests PRIVATE
    ArpeggiatorProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/midi-effects/arpeggiator/Arpeggiator.cpp)

target_include_directories(ArpeggiatorProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(ArpeggiatorProcessorTests PRIVATE
    DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(ArpeggiatorProcessorTests PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME ArpeggiatorProcessorTests COMMAND ArpeggiatorProcessorTests)

# Out-of-process scanner contract: verifies response validation plus successful,
# failed and timed-out helper processes without loading third-party code.
# Real CLAP format gate: a tiny MIT-ABI test module is discovered and loaded
# through the same AudioPluginFormat adapter used by the app and helper workers.
add_library(DishSoapTestClap MODULE ClapTestPlugin.c)
set_target_properties(DishSoapTestClap PROPERTIES
    PREFIX ""
    OUTPUT_NAME "DishSoapTestGain"
    SUFFIX ".clap")
target_link_libraries(DishSoapTestClap PRIVATE dishsoap_clap_sdk)

juce_add_console_app(PluginScanIsolationTests PRODUCT_NAME "PluginScanIsolationTests")

target_sources(PluginScanIsolationTests PRIVATE
    PluginScanIsolationTests.cpp
    ${CMAKE_SOURCE_DIR}/src/app/hosting/PluginScanIsolation.cpp)

target_include_directories(PluginScanIsolationTests PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_compile_definitions(PluginScanIsolationTests PRIVATE
    DISHSOAP_SCANNER_TEST_PATH="$<TARGET_FILE:DishSoapPluginScanner>"
    DISHSOAP_TEST_CLAP_PATH="$<TARGET_FILE:DishSoapTestClap>"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=1)

target_link_libraries(PluginScanIsolationTests PRIVATE
    juce::juce_audio_utils
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_dependencies(PluginScanIsolationTests DishSoapPluginScanner DishSoapTestClap)
add_test(NAME PluginScanIsolationTests COMMAND PluginScanIsolationTests)

juce_add_console_app(ClapFormatTests PRODUCT_NAME "ClapFormatTests")
target_sources(ClapFormatTests PRIVATE
    ClapFormatTests.cpp
    ${CMAKE_SOURCE_DIR}/src/app/hosting/ClapPluginFormat.cpp)
target_include_directories(ClapFormatTests PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_compile_definitions(ClapFormatTests PRIVATE
    DISHSOAP_TEST_CLAP_PATH="$<TARGET_FILE:DishSoapTestClap>"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(ClapFormatTests PRIVATE
    dishsoap_clap_sdk
    juce::juce_audio_utils
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
add_dependencies(ClapFormatTests DishSoapTestClap)
add_test(NAME ClapFormatTests COMMAND ClapFormatTests)

juce_add_console_app(PluginSandboxTransportTests PRODUCT_NAME "PluginSandboxTransportTests")
target_sources(PluginSandboxTransportTests PRIVATE
    PluginSandboxTransportTests.cpp
    ${CMAKE_SOURCE_DIR}/src/app/hosting/PluginSandboxProcess.cpp
    ${CMAKE_SOURCE_DIR}/src/app/hosting/PluginSandboxConfig.h)
target_include_directories(PluginSandboxTransportTests PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_compile_definitions(PluginSandboxTransportTests PRIVATE
    DISHSOAP_PLUGIN_WORKER_TEST_PATH="$<TARGET_FILE:DishSoapPluginWorker>"
    DISHSOAP_TEST_CLAP_PATH="$<TARGET_FILE:DishSoapTestClap>"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=1)
target_link_libraries(PluginSandboxTransportTests PRIVATE
    dishsoap_shared
    juce::juce_audio_utils
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
add_dependencies(PluginSandboxTransportTests DishSoapPluginWorker DishSoapTestClap)
# The three hosting gates load real bundled plug-ins. They used to look only
# in the user's installed plug-in folder and skip when nothing was there, so
# a fresh checkout or CI never ran them. They get this build's own plug-ins.
if(APPLE)
    target_compile_definitions(PluginSandboxTransportTests PRIVATE
        DISHSOAP_DISTORTION_VST3_PATH="$<TARGET_BUNDLE_DIR:DishSoapDistortion_VST3>"
        DISHSOAP_SUBSYNTH_VST3_PATH="$<TARGET_BUNDLE_DIR:DishSoapSubSynth_VST3>"
        DISHSOAP_CHORD_VST3_PATH="$<TARGET_BUNDLE_DIR:DishSoapChord_VST3>")
else()
    # A VST3 library lives at <bundle>/Contents/<architecture>/<module>.
    target_compile_definitions(PluginSandboxTransportTests PRIVATE
        DISHSOAP_DISTORTION_VST3_PATH="$<TARGET_FILE_DIR:DishSoapDistortion_VST3>/../../"
        DISHSOAP_SUBSYNTH_VST3_PATH="$<TARGET_FILE_DIR:DishSoapSubSynth_VST3>/../../"
        DISHSOAP_CHORD_VST3_PATH="$<TARGET_FILE_DIR:DishSoapChord_VST3>/../../")
endif()
add_dependencies(PluginSandboxTransportTests
    DishSoapDistortion_VST3 DishSoapSubSynth_VST3 DishSoapChord_VST3)
add_test(NAME PluginSandboxTransportTests COMMAND PluginSandboxTransportTests)

if(APPLE)
    target_sources(PluginSandboxTransportTests PRIVATE
        MacPluginEditorTests.mm
        MacChainWorkflowTests.mm
        ${CMAKE_SOURCE_DIR}/src/app/model/ProjectModel.cpp
        ${CMAKE_SOURCE_DIR}/src/app/ui/PluginChainPanel.cpp
        ${CMAKE_SOURCE_DIR}/src/app/hosting/PluginHost.cpp
        ${CMAKE_SOURCE_DIR}/src/app/hosting/ClapPluginFormat.cpp
        ${CMAKE_SOURCE_DIR}/src/app/hosting/PluginScanIsolation.cpp
        ${CMAKE_SOURCE_DIR}/src/app/ui/theme/Fonts.cpp)
    target_link_libraries(PluginSandboxTransportTests PRIVATE DishSoapData dishsoap_clap_sdk)
    target_compile_definitions(PluginSandboxTransportTests PRIVATE
        JUCE_MODAL_LOOPS_PERMITTED=1 # compile the production host's explicit scan dialog
        DISHSOAP_NATIVE_DUCK_VST3_PATH="$<TARGET_BUNDLE_DIR:DishSoapDuck_VST3>"
        DISHSOAP_NATIVE_EQ_VST3_PATH="$<TARGET_BUNDLE_DIR:DishSoapEQ_VST3>"
        DISHSOAP_NATIVE_COMPRESSOR_VST3_PATH="$<TARGET_BUNDLE_DIR:DishSoapCompressor_VST3>"
        DISHSOAP_NATIVE_SYNTH_VST3_PATH="$<TARGET_BUNDLE_DIR:DishSoapSubSynth_VST3>")
    add_dependencies(PluginSandboxTransportTests DishSoapDuck_VST3)
    add_custom_target(DishSoapNativeEditorSmoke
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/native-editor-smoke-profile"
        COMMAND ${CMAKE_COMMAND} -E env "CFFIXED_USER_HOME=${CMAKE_BINARY_DIR}/native-editor-smoke-profile"
            $<TARGET_FILE:PluginSandboxTransportTests> "[mac-plugin-editor]"
        DEPENDS PluginSandboxTransportTests DishSoapEQ_VST3 DishSoapCompressor_VST3 DishSoapSubSynth_VST3
        USES_TERMINAL
        VERBATIM)
    add_custom_target(DishSoapChainWorkflowSmoke
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/chain-workflow-smoke-profile"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/chain-workflow-smoke-results/Long Chain Drag"
        COMMAND ${CMAKE_COMMAND} -E env "CFFIXED_USER_HOME=${CMAKE_BINARY_DIR}/chain-workflow-smoke-profile"
            "DISHSOAP_CHAIN_APP_FIXTURE=${CMAKE_BINARY_DIR}/chain-workflow-smoke-results/Long Chain Drag/Long Chain Drag.dishsoap"
            $<TARGET_FILE:PluginSandboxTransportTests> "[mac-chain-workflow]"
        DEPENDS PluginSandboxTransportTests DishSoapEQ_VST3
        USES_TERMINAL VERBATIM)
endif()

# ── Plug-in windows on the desktop ───────────────────────────────────────────
# Plug-in windows as tool windows of the main window, samples dragged from
# the browser into plug-in editors (cmake/JuceDragDropFixes.cmake), and the
# computer keyboard while a plug-in's editor has the keyboard. The pure checks
# run everywhere. On Linux, [native-x11] drives real X11 windows, real input
# (XTest mouse and keys) and the real Beats, DrumMachine and Sampler VST3s, in
# process and in the isolated worker, on a private Xvfb server: never a
# desktop.
juce_add_console_app(DesktopWindowTests PRODUCT_NAME "DesktopWindowTests")
target_sources(DesktopWindowTests PRIVATE
    DesktopWindowTests.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/ComputerKeyboardPlayer.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ui/DesktopWindowOwnership.cpp)
target_include_directories(DesktopWindowTests PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_compile_definitions(DesktopWindowTests PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_MODAL_LOOPS_PERMITTED=1   # runDispatchLoopUntil
    JUCE_PLUGINHOST_VST3=1)
target_link_libraries(DesktopWindowTests PRIVATE
    juce::juce_audio_utils
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
add_test(NAME DesktopWindowTests COMMAND DesktopWindowTests)

if(UNIX AND NOT APPLE)
    find_package(X11 QUIET)
    find_program(DISHSOAP_XVFB_RUN xvfb-run)
    if(X11_FOUND)
        target_sources(DesktopWindowTests PRIVATE
            X11TestClient.cpp
            ${CMAKE_SOURCE_DIR}/src/app/hosting/PluginSandboxProcess.cpp
            ${CMAKE_SOURCE_DIR}/src/app/ui/theme/Fonts.cpp)
        target_link_libraries(DesktopWindowTests PRIVATE
            X11::X11 ${CMAKE_DL_LIBS} dishsoap_shared DishSoapData)
        # A VST3 library lives at <bundle>/Contents/<architecture>/<module>.
        target_compile_definitions(DesktopWindowTests PRIVATE
            DISHSOAP_NATIVE_X11_TESTS=1
            DISHSOAP_PLUGIN_WORKER_TEST_PATH="$<TARGET_FILE:DishSoapPluginWorker>"
            DISHSOAP_BEATS_VST3_PATH="$<TARGET_FILE_DIR:DishSoapBeats_VST3>/../../"
            DISHSOAP_DRUMS_VST3_PATH="$<TARGET_FILE_DIR:DishSoapDrums_VST3>/../../"
            DISHSOAP_SAMPLER_VST3_PATH="$<TARGET_FILE_DIR:DishSoapSampler_VST3>/../../")
        add_dependencies(DesktopWindowTests DishSoapPluginWorker
            DishSoapBeats_VST3 DishSoapDrums_VST3 DishSoapSampler_VST3)
        if(DISHSOAP_XVFB_RUN)
            # Its own X server, even under a CI run that already has one, and
            # a scratch home so hosted plug-ins never touch real settings.
            set(_desktop_window_test_home "${CMAKE_CURRENT_BINARY_DIR}/desktop-window-tests-home")
            file(MAKE_DIRECTORY "${_desktop_window_test_home}")
            add_test(NAME DesktopWindowNativeX11Tests
                COMMAND ${CMAKE_COMMAND} -E env --unset=WAYLAND_DISPLAY
                    DISHSOAP_X11_TEST_SERVER=1 "HOME=${_desktop_window_test_home}"
                    "${DISHSOAP_XVFB_RUN}" -a -s "-screen 0 1600x1200x24"
                    $<TARGET_FILE:DesktopWindowTests> "[native-x11]")
            set_tests_properties(DesktopWindowNativeX11Tests PROPERTIES TIMEOUT 300)
            unset(_desktop_window_test_home)
        endif()
    endif()
endif()

# Repeatable third-party CLAP certification harness. CTest runs it against the
# deterministic module; developers can pass one or more --plugin paths and
# --editor-ms to exercise installed modules and the isolated native window.
juce_add_console_app(ClapCompatibilitySmoke PRODUCT_NAME "ClapCompatibilitySmoke")
target_sources(ClapCompatibilitySmoke PRIVATE
    ClapCompatibilitySmoke.cpp
    ${CMAKE_SOURCE_DIR}/src/app/hosting/ClapPluginFormat.cpp
    ${CMAKE_SOURCE_DIR}/src/app/hosting/PluginSandboxProcess.cpp
    ${CMAKE_SOURCE_DIR}/src/app/hosting/PluginScanIsolation.cpp)
target_include_directories(ClapCompatibilitySmoke PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_compile_definitions(ClapCompatibilitySmoke PRIVATE
    DISHSOAP_PLUGIN_WORKER_TEST_PATH="$<TARGET_FILE:DishSoapPluginWorker>"
    DISHSOAP_SCANNER_TEST_PATH="$<TARGET_FILE:DishSoapPluginScanner>"
    DISHSOAP_TEST_CLAP_PATH="$<TARGET_FILE:DishSoapTestClap>"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=1)
target_link_libraries(ClapCompatibilitySmoke PRIVATE
    dishsoap_shared
    dishsoap_clap_sdk
    juce::juce_audio_utils
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
add_dependencies(ClapCompatibilitySmoke
    DishSoapPluginScanner DishSoapPluginWorker DishSoapTestClap)
add_test(NAME ClapCompatibilitySmoke COMMAND ClapCompatibilitySmoke)

# Production Sampler parameter/state coverage. Grain DSP itself is pinned in
# DspTests through the shared allocation-free SampleVoice implementation.
juce_add_console_app(SamplerProcessorTests PRODUCT_NAME "SamplerProcessorTests")

target_sources(SamplerProcessorTests PRIVATE
    SamplerProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/sampler/Sampler.cpp)

target_include_directories(SamplerProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(SamplerProcessorTests PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(SamplerProcessorTests PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME SamplerProcessorTests COMMAND SamplerProcessorTests)

# Simple Drum Machine production coverage: bounded layer selection, real processor
# velocity/RR rendering, v1-compatible embedded state and sample-preserving programs.
juce_add_console_app(DrumMachineProcessorTests PRODUCT_NAME "DrumMachineProcessorTests")

target_sources(DrumMachineProcessorTests PRIVATE
    DrumMachineProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/drummachine/DrumMachine.cpp)

target_include_directories(DrumMachineProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(DrumMachineProcessorTests PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(DrumMachineProcessorTests PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME DrumMachineProcessorTests COMMAND DrumMachineProcessorTests)

# Chop to samples: slice points (transients, grids, bars, hand edits), saving
# slices as WAV files, and filling the real built DrumMachine (and Sampler)
# VST3s through the host's state envelope, the way the app hosts them.
juce_add_console_app(SliceToSamplesTests PRODUCT_NAME "SliceToSamplesTests")
target_sources(SliceToSamplesTests PRIVATE SliceToSamplesTests.cpp)
target_include_directories(SliceToSamplesTests PRIVATE
    ${CMAKE_SOURCE_DIR}/src/app
    ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(SliceToSamplesTests PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=1)
if(APPLE)
    target_compile_definitions(SliceToSamplesTests PRIVATE
        DISHSOAP_DRUMS_VST3_PATH="$<TARGET_BUNDLE_DIR:DishSoapDrums_VST3>"
        DISHSOAP_SAMPLER_VST3_PATH="$<TARGET_BUNDLE_DIR:DishSoapSampler_VST3>")
else()
    # A VST3 library lives at <bundle>/Contents/<architecture>/<module>.
    target_compile_definitions(SliceToSamplesTests PRIVATE
        DISHSOAP_DRUMS_VST3_PATH="$<TARGET_FILE_DIR:DishSoapDrums_VST3>/../../"
        DISHSOAP_SAMPLER_VST3_PATH="$<TARGET_FILE_DIR:DishSoapSampler_VST3>/../../")
endif()
target_link_libraries(SliceToSamplesTests PRIVATE
    dishsoap_shared
    juce::juce_audio_utils
    juce::juce_dsp
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
add_dependencies(SliceToSamplesTests DishSoapDrums_VST3 DishSoapSampler_VST3)
add_test(NAME SliceToSamplesTests COMMAND SliceToSamplesTests)

# Beats production coverage for per-pattern master lengths, pad polymeter,
# quantized live recording, playhead phase and v4 state/factory migration.
juce_add_console_app(BeatsProcessorTests PRODUCT_NAME "BeatsProcessorTests")

target_sources(BeatsProcessorTests PRIVATE
    BeatsProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/beats/Beats.cpp)

target_include_directories(BeatsProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(BeatsProcessorTests PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(BeatsProcessorTests PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME BeatsProcessorTests COMMAND BeatsProcessorTests)

# Audible evidence for the modeled-guitar feasibility pass. This is deliberately
# not a ctest: it renders a WAV for human listening while DspTests pins the raw
# tuning, articulation, determinism and scheduling contracts.
juce_add_console_app(GuitarPrototypeRender PRODUCT_NAME "GuitarPrototypeRender")

target_sources(GuitarPrototypeRender PRIVATE GuitarPrototypeRender.cpp)

target_compile_definitions(GuitarPrototypeRender PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(GuitarPrototypeRender PRIVATE
    dishsoap_shared
    juce::juce_audio_basics
    juce::juce_audio_formats
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# Audible feasibility evidence for the non-destructive monophonic vocal editor.
# Left is the analysed source; right is note-centered correction with unpitched
# consonant spans protected from the formant-preserving variable pitch render.
juce_add_console_app(VocalPitchPrototypeRender PRODUCT_NAME "VocalPitchPrototypeRender")

target_sources(VocalPitchPrototypeRender PRIVATE VocalPitchPrototypeRender.cpp)

target_compile_definitions(VocalPitchPrototypeRender PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(VocalPitchPrototypeRender PRIVATE
    dishsoap_shared
    dishsoap_stretch
    juce::juce_audio_basics
    juce::juce_audio_formats
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# Reproducible thresholds over the attributed real-recording fixture subset.
juce_add_console_app(VocalPitchCorpusValidate PRODUCT_NAME "VocalPitchCorpusValidate")

target_sources(VocalPitchCorpusValidate PRIVATE VocalPitchCorpusValidate.cpp)

target_compile_definitions(VocalPitchCorpusValidate PRIVATE
    DISHSOAP_VOCAL_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/vocal-pitch"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(VocalPitchCorpusValidate PRIVATE
    dishsoap_shared
    juce::juce_audio_formats
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME VocalPitchCorpusValidate COMMAND VocalPitchCorpusValidate)

# Technique-stress listening material from the attributed VocalSet demo subset.
# Generates matched-gain mono sources/corrections, stereo comparisons, and an
# accessible local review page with exportable decisions.
juce_add_console_app(VocalPitchTechniqueRender PRODUCT_NAME "VocalPitchTechniqueRender")

target_sources(VocalPitchTechniqueRender PRIVATE VocalPitchTechniqueRender.cpp)

target_compile_definitions(VocalPitchTechniqueRender PRIVATE
    DISHSOAP_VOCAL_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/vocal-pitch"
    DISHSOAP_VOCAL_AUDITION_DIR="${CMAKE_BINARY_DIR}/auditions/vocal-pitch-techniques-protocol-7"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(VocalPitchTechniqueRender PRIVATE
    dishsoap_shared
    dishsoap_stretch
    juce::juce_audio_formats
    juce::juce_cryptography
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

juce_add_console_app(VocalPitchListeningValidate PRODUCT_NAME "VocalPitchListeningValidate")

target_sources(VocalPitchListeningValidate PRIVATE VocalPitchListeningValidate.cpp)

target_compile_definitions(VocalPitchListeningValidate PRIVATE
    DISHSOAP_VOCAL_AUDITION_DIR="${CMAKE_BINARY_DIR}/auditions/vocal-pitch-techniques-protocol-7"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(VocalPitchListeningValidate PRIVATE
    juce::juce_core
    juce::juce_cryptography
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test (NAME VocalPitchListeningValidateSelfTest
          COMMAND VocalPitchListeningValidate --self-test)

add_test (NAME VocalPitchTechniqueRenderDeterminism
    COMMAND ${CMAKE_COMMAND}
        -DRENDERER=$<TARGET_FILE:VocalPitchTechniqueRender>
        -DVALIDATOR=$<TARGET_FILE:VocalPitchListeningValidate>
        -DFIXTURE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/vocal-pitch
        -DOUTPUT_DIR=${CMAKE_BINARY_DIR}/auditions/vocal-pitch-techniques-protocol-7-determinism
        -P ${CMAKE_CURRENT_SOURCE_DIR}/VerifyVocalPitchTechniqueRender.cmake)
set_tests_properties (VocalPitchTechniqueRenderDeterminism PROPERTIES TIMEOUT 120)

# Non-canonical matched-policy comparison used to select the next offline vocal
# pitch analysis window after protocol-6 listening feedback.
juce_add_console_app(VocalPitchWindowCompare PRODUCT_NAME "VocalPitchWindowCompare")

target_sources(VocalPitchWindowCompare PRIVATE VocalPitchWindowCompare.cpp)

target_compile_definitions(VocalPitchWindowCompare PRIVATE
    DISHSOAP_VOCAL_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/vocal-pitch"
    DISHSOAP_VOCAL_COMPARE_DIR="${CMAKE_BINARY_DIR}/auditions/vocal-pitch-window-comparison"
    DISHSOAP_VOCAL_POLICY_COMPARISON=0
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(VocalPitchWindowCompare PRIVATE
    dishsoap_shared
    dishsoap_stretch
    juce::juce_audio_formats
    juce::juce_cryptography
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# Non-canonical fixed-backend comparison used after the window study ruled out
# analysis-window size as the vibrato/spoken artifact fix.
juce_add_console_app(VocalPitchPolicyCompare PRODUCT_NAME "VocalPitchPolicyCompare")

target_sources(VocalPitchPolicyCompare PRIVATE VocalPitchWindowCompare.cpp)

target_compile_definitions(VocalPitchPolicyCompare PRIVATE
    DISHSOAP_VOCAL_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/vocal-pitch"
    DISHSOAP_VOCAL_COMPARE_DIR="${CMAKE_BINARY_DIR}/auditions/vocal-pitch-policy-comparison"
    DISHSOAP_VOCAL_POLICY_COMPARISON=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(VocalPitchPolicyCompare PRIVATE
    dishsoap_shared
    dishsoap_stretch
    juce::juce_audio_formats
    juce::juce_cryptography
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# Audible decision material for the keyboard-instrument feasibility pass.
# DSP behavior stays pinned in DspTests; this target supplies the human gate.
juce_add_console_app(KeysPrototypeRender PRODUCT_NAME "KeysPrototypeRender")

target_sources(KeysPrototypeRender PRIVATE KeysPrototypeRender.cpp)

target_compile_definitions(KeysPrototypeRender PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(KeysPrototypeRender PRIVATE
    dishsoap_shared
    juce::juce_audio_basics
    juce::juce_audio_formats
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# Processor-level coverage for the modeled guitar's MIDI grouping, cross-block
# strum queue, expression events, factory programs and block-size invariance.
juce_add_console_app(GuitarProcessorTests PRODUCT_NAME "GuitarProcessorTests")

target_sources(GuitarProcessorTests PRIVATE
    GuitarProcessorTests.cpp
    GuitarTuningTests.cpp
    GuitarCharacterTests.cpp
    GuitarResponseTests.cpp
    GuitarResonanceTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/guitar/Guitar.cpp)

target_include_directories(GuitarProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(GuitarProcessorTests PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(GuitarProcessorTests PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME GuitarProcessorTests COMMAND GuitarProcessorTests)

# End-to-end production gate: render the actual Guitar processor into the actual Amp processor.
# The same executable writes listening WAVs without --verify and runs metric checks in ctest.
juce_add_console_app(GuitarAmpAuditionRender PRODUCT_NAME "GuitarAmpAuditionRender")

target_sources(GuitarAmpAuditionRender PRIVATE
    GuitarAmpAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/guitar/Guitar.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/ampsim/AmpSim.cpp)

target_include_directories(GuitarAmpAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(GuitarAmpAuditionRender PRIVATE
    DISHSOAP_NO_PLUGIN_ENTRY=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(GuitarAmpAuditionRender PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_audio_formats
    juce::juce_dsp
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME GuitarAmpChainTests COMMAND GuitarAmpAuditionRender --verify)

# Processor-level Amp audit: layouts, latency, gate behavior, stereo isolation and factory-bank
# safety. Broader spectral/listening evidence is produced by GuitarAmpAuditionRender.
juce_add_console_app(AmpProcessorTests PRODUCT_NAME "AmpProcessorTests")

target_sources(AmpProcessorTests PRIVATE
    AmpProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/ampsim/AmpSim.cpp)

target_include_directories(AmpProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(AmpProcessorTests PRIVATE
    DISHSOAP_NO_PLUGIN_ENTRY=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(AmpProcessorTests PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_dsp
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME AmpProcessorTests COMMAND AmpProcessorTests)

juce_add_console_app(ConvolutionProcessorTests PRODUCT_NAME "ConvolutionProcessorTests")
target_sources(ConvolutionProcessorTests PRIVATE ConvolutionProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/convolution/Convolution.cpp)
target_include_directories(ConvolutionProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(ConvolutionProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(ConvolutionProcessorTests PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME ConvolutionProcessorTests COMMAND ConvolutionProcessorTests)

# Shared expressive-controller contract for the two general-purpose synths:
# channel-persistent expression, pitch bend, sustain and matrix-routed
# mod-wheel/pressure/MPE-timbre behavior.
juce_add_console_app(SynthExpressionTests PRODUCT_NAME "SynthExpressionTests")

target_sources(SynthExpressionTests PRIVATE
    SynthExpressionTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/subsynth/SubSynth.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/wavetable/WaveTable.cpp)

target_include_directories(SynthExpressionTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(SynthExpressionTests PRIVATE
    DISHSOAP_NO_PLUGIN_ENTRY=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(SynthExpressionTests PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_audio_formats
    juce::juce_dsp
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME SynthExpressionTests COMMAND SynthExpressionTests)

# Production Dish Soap Keys: complete bank safety, expression, sustain and
# dual-rotor behavior using the real processor.
juce_add_console_app(KeysProcessorTests PRODUCT_NAME "KeysProcessorTests")

target_sources(KeysProcessorTests PRIVATE
    KeysProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/keys/Keys.cpp)

target_include_directories(KeysProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(KeysProcessorTests PRIVATE
    DISHSOAP_NO_PLUGIN_ENTRY=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(KeysProcessorTests PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_dsp
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME KeysProcessorTests COMMAND KeysProcessorTests)

# Circuit-bendable synth: factory bank safety, bounded fault paths, complete
# route/preset state, and reversible patch mutation using the real processor.
juce_add_console_app(CircuitProcessorTests PRODUCT_NAME "CircuitProcessorTests")

target_sources(CircuitProcessorTests PRIVATE
    CircuitProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/circuit/Circuit.cpp)

target_include_directories(CircuitProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(CircuitProcessorTests PRIVATE
    DISHSOAP_NO_PLUGIN_ENTRY=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(CircuitProcessorTests PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_dsp
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME CircuitProcessorTests COMMAND CircuitProcessorTests)

# Continuous overlapping-grain effect: factory safety, exact dry path,
# freeze memory, deterministic scheduling and complete saved state.
juce_add_console_app(GranulatorProcessorTests PRODUCT_NAME "GranulatorProcessorTests")

target_sources(GranulatorProcessorTests PRIVATE
    GranulatorProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/granulator/Granulator.cpp)

target_include_directories(GranulatorProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(GranulatorProcessorTests PRIVATE
    DISHSOAP_NO_PLUGIN_ENTRY=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(GranulatorProcessorTests PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_dsp
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME GranulatorProcessorTests COMMAND GranulatorProcessorTests)

juce_add_console_app(GranulatorAuditionRender PRODUCT_NAME "GranulatorAuditionRender")

target_sources(GranulatorAuditionRender PRIVATE
    GranulatorAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/granulator/Granulator.cpp)

target_include_directories(GranulatorAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(GranulatorAuditionRender PRIVATE
    DISHSOAP_NO_PLUGIN_ENTRY=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(GranulatorAuditionRender PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_audio_formats
    juce::juce_dsp
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# Recording-medium effect: latency-aligned dry path, magnetic colour,
# speed-dependent bandwidth, deterministic wear and complete saved state.
juce_add_console_app(TapeMachineProcessorTests PRODUCT_NAME "TapeMachineProcessorTests")

target_sources(TapeMachineProcessorTests PRIVATE
    TapeMachineProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/tapemachine/TapeMachine.cpp)

target_include_directories(TapeMachineProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(TapeMachineProcessorTests PRIVATE
    DISHSOAP_NO_PLUGIN_ENTRY=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(TapeMachineProcessorTests PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_dsp
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME TapeMachineProcessorTests COMMAND TapeMachineProcessorTests)

juce_add_console_app(TapeMachineAuditionRender PRODUCT_NAME "TapeMachineAuditionRender")

target_sources(TapeMachineAuditionRender PRIVATE
    TapeMachineAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/tapemachine/TapeMachine.cpp)

target_include_directories(TapeMachineAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(TapeMachineAuditionRender PRIVATE
    DISHSOAP_NO_PLUGIN_ENTRY=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(TapeMachineAuditionRender PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_audio_formats
    juce::juce_dsp
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# Morphing state-variable/comb filter: exact dry path, deterministic modulation,
# resonant safety, sidechain-aware layout and complete eight-step state.
juce_add_console_app(FilterLabProcessorTests PRODUCT_NAME "FilterLabProcessorTests")

target_sources(FilterLabProcessorTests PRIVATE
    FilterLabProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/filterlab/FilterLab.cpp)

target_include_directories(FilterLabProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(FilterLabProcessorTests PRIVATE
    DISHSOAP_NO_PLUGIN_ENTRY=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(FilterLabProcessorTests PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_dsp
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME FilterLabProcessorTests COMMAND FilterLabProcessorTests)

# Tremolo with Sync on takes its LFO phase from the song position while the
# transport plays, so its dips fall in the same place in every bar.
juce_add_console_app(TremoloProcessorTests PRODUCT_NAME "TremoloProcessorTests")

target_sources(TremoloProcessorTests PRIVATE
    TremoloProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/tremolo/Tremolo.cpp)

target_include_directories(TremoloProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(TremoloProcessorTests PRIVATE
    DISHSOAP_NO_PLUGIN_ENTRY=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(TremoloProcessorTests PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME TremoloProcessorTests COMMAND TremoloProcessorTests)

juce_add_console_app(FilterLabAuditionRender PRODUCT_NAME "FilterLabAuditionRender")

target_sources(FilterLabAuditionRender PRIVATE
    FilterLabAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/filterlab/FilterLab.cpp)

target_include_directories(FilterLabAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(FilterLabAuditionRender PRIVATE
    DISHSOAP_NO_PLUGIN_ENTRY=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(FilterLabAuditionRender PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_audio_formats
    juce::juce_dsp
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# Polyphonic audio/MIDI modal resonator: playable harmony, sustain semantics,
# callback-invariant tuning, protected long decay and complete saved state.
juce_add_console_app(ResonatorProcessorTests PRODUCT_NAME "ResonatorProcessorTests")

target_sources(ResonatorProcessorTests PRIVATE
    ResonatorProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/resonator/Resonator.cpp)

target_include_directories(ResonatorProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(ResonatorProcessorTests PRIVATE
    DISHSOAP_NO_PLUGIN_ENTRY=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(ResonatorProcessorTests PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_dsp
    Catch2::Catch2WithMain
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_test(NAME ResonatorProcessorTests COMMAND ResonatorProcessorTests)

juce_add_console_app(SpectralMeltProcessorTests PRODUCT_NAME "SpectralMeltProcessorTests")
target_sources(SpectralMeltProcessorTests PRIVATE SpectralMeltProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/spectralmelt/SpectralMelt.cpp)
target_include_directories(SpectralMeltProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(SpectralMeltProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(SpectralMeltProcessorTests PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME SpectralMeltProcessorTests COMMAND SpectralMeltProcessorTests)

juce_add_console_app(FlangerProcessorTests PRODUCT_NAME "FlangerProcessorTests")
target_sources(FlangerProcessorTests PRIVATE FlangerProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/flanger/Flanger.cpp)
target_include_directories(FlangerProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(FlangerProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(FlangerProcessorTests PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME FlangerProcessorTests COMMAND FlangerProcessorTests)

juce_add_console_app(FlangerAuditionRender PRODUCT_NAME "FlangerAuditionRender")
target_sources(FlangerAuditionRender PRIVATE FlangerAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/flanger/Flanger.cpp)
target_include_directories(FlangerAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(FlangerAuditionRender PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(FlangerAuditionRender PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_console_app(RotaryProcessorTests PRODUCT_NAME "RotaryProcessorTests")
target_sources(RotaryProcessorTests PRIVATE RotaryProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/rotary/Rotary.cpp)
target_include_directories(RotaryProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(RotaryProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(RotaryProcessorTests PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME RotaryProcessorTests COMMAND RotaryProcessorTests)

juce_add_console_app(RotaryAuditionRender PRODUCT_NAME "RotaryAuditionRender")
target_sources(RotaryAuditionRender PRIVATE RotaryAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/rotary/Rotary.cpp)
target_include_directories(RotaryAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(RotaryAuditionRender PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(RotaryAuditionRender PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_console_app(SpringTankProcessorTests PRODUCT_NAME "SpringTankProcessorTests")
target_sources(SpringTankProcessorTests PRIVATE SpringTankProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/springtank/SpringTank.cpp)
target_include_directories(SpringTankProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(SpringTankProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(SpringTankProcessorTests PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME SpringTankProcessorTests COMMAND SpringTankProcessorTests)

juce_add_console_app(SpringTankAuditionRender PRODUCT_NAME "SpringTankAuditionRender")
target_sources(SpringTankAuditionRender PRIVATE SpringTankAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/springtank/SpringTank.cpp)
target_include_directories(SpringTankAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(SpringTankAuditionRender PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(SpringTankAuditionRender PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_console_app(EqProcessorTests PRODUCT_NAME "EqProcessorTests")
target_sources(EqProcessorTests PRIVATE EqProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/eq/Eq.cpp)
target_include_directories(EqProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(EqProcessorTests PRIVATE DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(EqProcessorTests PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME EqProcessorTests COMMAND EqProcessorTests)

juce_add_console_app(EqAuditionRender PRODUCT_NAME "EqAuditionRender")
target_sources(EqAuditionRender PRIVATE EqAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/eq/Eq.cpp)
target_include_directories(EqAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(EqAuditionRender PRIVATE DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(EqAuditionRender PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_console_app(LooperProcessorTests PRODUCT_NAME "LooperProcessorTests")
target_sources(LooperProcessorTests PRIVATE LooperProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/looper/Looper.cpp)
target_include_directories(LooperProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(LooperProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(LooperProcessorTests PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME LooperProcessorTests COMMAND LooperProcessorTests)

juce_add_console_app(BassProcessorTests PRODUCT_NAME "BassProcessorTests")
target_sources(BassProcessorTests PRIVATE BassProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/bass/Bass.cpp)
target_include_directories(BassProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(BassProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(BassProcessorTests PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME BassProcessorTests COMMAND BassProcessorTests)

juce_add_console_app(OrganProcessorTests PRODUCT_NAME "OrganProcessorTests")
target_sources(OrganProcessorTests PRIVATE OrganProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/organ/Organ.cpp)
target_include_directories(OrganProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(OrganProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(OrganProcessorTests PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME OrganProcessorTests COMMAND OrganProcessorTests)

juce_add_console_app(OrganAuditionRender PRODUCT_NAME "OrganAuditionRender")
target_sources(OrganAuditionRender PRIVATE OrganAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/organ/Organ.cpp)
target_include_directories(OrganAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(OrganAuditionRender PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(OrganAuditionRender PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_console_app(SoapBubblesProcessorTests PRODUCT_NAME "SoapBubblesProcessorTests")
target_sources(SoapBubblesProcessorTests PRIVATE SoapBubblesProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/soapbubbles/SoapBubbles.cpp)
target_include_directories(SoapBubblesProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(SoapBubblesProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(SoapBubblesProcessorTests PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME SoapBubblesProcessorTests COMMAND SoapBubblesProcessorTests)

juce_add_console_app(SoapBubblesAuditionRender PRODUCT_NAME "SoapBubblesAuditionRender")
target_sources(SoapBubblesAuditionRender PRIVATE SoapBubblesAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/soapbubbles/SoapBubbles.cpp)
target_include_directories(SoapBubblesAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(SoapBubblesAuditionRender PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(SoapBubblesAuditionRender PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_console_app(DroneMachineProcessorTests PRODUCT_NAME "DroneMachineProcessorTests")
target_sources(DroneMachineProcessorTests PRIVATE DroneMachineProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/dronemachine/DroneMachine.cpp)
target_include_directories(DroneMachineProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(DroneMachineProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(DroneMachineProcessorTests PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME DroneMachineProcessorTests COMMAND DroneMachineProcessorTests)

juce_add_console_app(DroneMachineAuditionRender PRODUCT_NAME "DroneMachineAuditionRender")
target_sources(DroneMachineAuditionRender PRIVATE DroneMachineAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/dronemachine/DroneMachine.cpp)
target_include_directories(DroneMachineAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(DroneMachineAuditionRender PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(DroneMachineAuditionRender PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_console_app(ElectricGardenProcessorTests PRODUCT_NAME "ElectricGardenProcessorTests")
target_sources(ElectricGardenProcessorTests PRIVATE ElectricGardenProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/electricgarden/ElectricGarden.cpp)
target_include_directories(ElectricGardenProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(ElectricGardenProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(ElectricGardenProcessorTests PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME ElectricGardenProcessorTests COMMAND ElectricGardenProcessorTests)

juce_add_console_app(ElectricGardenAuditionRender PRODUCT_NAME "ElectricGardenAuditionRender")
target_sources(ElectricGardenAuditionRender PRIVATE ElectricGardenAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/electricgarden/ElectricGarden.cpp)
target_include_directories(ElectricGardenAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(ElectricGardenAuditionRender PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(ElectricGardenAuditionRender PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_console_app(OperatorArcadeProcessorTests PRODUCT_NAME "OperatorArcadeProcessorTests")
target_sources(OperatorArcadeProcessorTests PRIVATE OperatorArcadeProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/operatorarcade/OperatorArcade.cpp)
target_include_directories(OperatorArcadeProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(OperatorArcadeProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JUCE_MODAL_LOOPS_PERMITTED=1) # pump the message loop so the Mutate Trigger timer runs
target_link_libraries(OperatorArcadeProcessorTests PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME OperatorArcadeProcessorTests COMMAND OperatorArcadeProcessorTests)

juce_add_console_app(OperatorArcadeAuditionRender PRODUCT_NAME "OperatorArcadeAuditionRender")
target_sources(OperatorArcadeAuditionRender PRIVATE OperatorArcadeAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/operatorarcade/OperatorArcade.cpp)
target_include_directories(OperatorArcadeAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(OperatorArcadeAuditionRender PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(OperatorArcadeAuditionRender PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_console_app(CabinetOfThingsProcessorTests PRODUCT_NAME "CabinetOfThingsProcessorTests")
target_sources(CabinetOfThingsProcessorTests PRIVATE CabinetOfThingsProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/cabinetofthings/CabinetOfThings.cpp)
target_include_directories(CabinetOfThingsProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(CabinetOfThingsProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(CabinetOfThingsProcessorTests PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME CabinetOfThingsProcessorTests COMMAND CabinetOfThingsProcessorTests)

juce_add_console_app(CabinetOfThingsAuditionRender PRODUCT_NAME "CabinetOfThingsAuditionRender")
target_sources(CabinetOfThingsAuditionRender PRIVATE CabinetOfThingsAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/cabinetofthings/CabinetOfThings.cpp)
target_include_directories(CabinetOfThingsAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(CabinetOfThingsAuditionRender PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(CabinetOfThingsAuditionRender PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_console_app(WireChoirProcessorTests PRODUCT_NAME "WireChoirProcessorTests")
target_sources(WireChoirProcessorTests PRIVATE WireChoirProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/wirechoir/WireChoir.cpp)
target_include_directories(WireChoirProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(WireChoirProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(WireChoirProcessorTests PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME WireChoirProcessorTests COMMAND WireChoirProcessorTests)

juce_add_console_app(WireChoirAuditionRender PRODUCT_NAME "WireChoirAuditionRender")
target_sources(WireChoirAuditionRender PRIVATE WireChoirAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/wirechoir/WireChoir.cpp)
target_include_directories(WireChoirAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(WireChoirAuditionRender PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(WireChoirAuditionRender PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_console_app(BreathEngineProcessorTests PRODUCT_NAME "BreathEngineProcessorTests")
target_sources(BreathEngineProcessorTests PRIVATE BreathEngineProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/breathengine/BreathEngine.cpp)
target_include_directories(BreathEngineProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(BreathEngineProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(BreathEngineProcessorTests PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME BreathEngineProcessorTests COMMAND BreathEngineProcessorTests)

juce_add_console_app(BreathEngineAuditionRender PRODUCT_NAME "BreathEngineAuditionRender")
target_sources(BreathEngineAuditionRender PRIVATE BreathEngineAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/breathengine/BreathEngine.cpp)
target_include_directories(BreathEngineAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(BreathEngineAuditionRender PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(BreathEngineAuditionRender PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_console_app(GhostChoirProcessorTests PRODUCT_NAME "GhostChoirProcessorTests")
target_sources(GhostChoirProcessorTests PRIVATE GhostChoirProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/ghostchoir/GhostChoir.cpp)
target_include_directories(GhostChoirProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(GhostChoirProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(GhostChoirProcessorTests PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME GhostChoirProcessorTests COMMAND GhostChoirProcessorTests)

juce_add_console_app(GhostChoirAuditionRender PRODUCT_NAME "GhostChoirAuditionRender")
target_sources(GhostChoirAuditionRender PRIVATE GhostChoirAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/ghostchoir/GhostChoir.cpp)
target_include_directories(GhostChoirAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(GhostChoirAuditionRender PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(GhostChoirAuditionRender PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_console_app(ParticleSamplerProcessorTests PRODUCT_NAME "ParticleSamplerProcessorTests")
target_sources(ParticleSamplerProcessorTests PRIVATE ParticleSamplerProcessorTests.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/sampler/Sampler.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/particlesampler/ParticleSampler.cpp)
target_include_directories(ParticleSamplerProcessorTests PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(ParticleSamplerProcessorTests PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(ParticleSamplerProcessorTests PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_dsp Catch2::Catch2WithMain PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME ParticleSamplerProcessorTests COMMAND ParticleSamplerProcessorTests)

juce_add_console_app(ParticleSamplerAuditionRender PRODUCT_NAME "ParticleSamplerAuditionRender")
target_sources(ParticleSamplerAuditionRender PRIVATE ParticleSamplerAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/sampler/Sampler.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/particlesampler/ParticleSampler.cpp)
target_include_directories(ParticleSamplerAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(ParticleSamplerAuditionRender PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(ParticleSamplerAuditionRender PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_console_app(InstrumentLevelAudit PRODUCT_NAME "InstrumentLevelAudit")
target_sources(InstrumentLevelAudit PRIVATE InstrumentLevelAudit.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/bass/Bass.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/beats/Beats.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/breathengine/BreathEngine.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/cabinetofthings/CabinetOfThings.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/circuit/Circuit.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/dronemachine/DroneMachine.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/drummachine/DrumMachine.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/drumsynth/DrumSynth.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/electricgarden/ElectricGarden.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/ghostchoir/GhostChoir.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/guitar/Guitar.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/keys/Keys.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/operatorarcade/OperatorArcade.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/organ/Organ.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/particlesampler/ParticleSampler.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/sampler/Sampler.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/soapbubbles/SoapBubbles.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/subsynth/SubSynth.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/wavetable/WaveTable.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/wirechoir/WireChoir.cpp)
target_include_directories(InstrumentLevelAudit PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(InstrumentLevelAudit PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(InstrumentLevelAudit PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME InstrumentLevelAudit COMMAND InstrumentLevelAudit --verify)

# Every bundled instrument and MIDI effect must let go of its notes: after
# note-off, all-notes-off, sustain release, voice stealing and mid-note
# setting changes. Tester report: notes sticking in some instruments.
juce_add_console_app(StuckNoteAudit PRODUCT_NAME "StuckNoteAudit")
get_target_property(_instrument_audit_sources InstrumentLevelAudit SOURCES)
list(REMOVE_ITEM _instrument_audit_sources InstrumentLevelAudit.cpp)
target_sources(StuckNoteAudit PRIVATE StuckNoteAudit.cpp ${_instrument_audit_sources}
    ${CMAKE_SOURCE_DIR}/src/plugins/midi-effects/arpeggiator/Arpeggiator.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/midi-effects/chord/Chord.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/midi-effects/humanize/Humanize.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/midi-effects/notefilter/NoteFilter.cpp)
target_include_directories(StuckNoteAudit PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(StuckNoteAudit PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(StuckNoteAudit PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_test(NAME StuckNoteAudit COMMAND StuckNoteAudit --verify)

# Opens every bundled plug-in's editor and reports the size of its controls.
# In its own folder because it renames each plug-in's entry point per source
# file, and source-file settings apply to a whole folder's targets.
add_subdirectory(editor-audit)

juce_add_console_app(BassAuditionRender PRODUCT_NAME "BassAuditionRender")
target_sources(BassAuditionRender PRIVATE BassAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/bass/Bass.cpp)
target_include_directories(BassAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(BassAuditionRender PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(BassAuditionRender PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_console_app(LooperAuditionRender PRODUCT_NAME "LooperAuditionRender")
target_sources(LooperAuditionRender PRIVATE LooperAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/looper/Looper.cpp)
target_include_directories(LooperAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(LooperAuditionRender PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(LooperAuditionRender PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_console_app(SpectralMeltAuditionRender PRODUCT_NAME "SpectralMeltAuditionRender")
target_sources(SpectralMeltAuditionRender PRIVATE SpectralMeltAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/spectralmelt/SpectralMelt.cpp)
target_include_directories(SpectralMeltAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)
target_compile_definitions(SpectralMeltAuditionRender PRIVATE DISHSOAP_NO_PLUGIN_ENTRY=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(SpectralMeltAuditionRender PRIVATE dishsoap_shared juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp PUBLIC
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

juce_add_console_app(ResonatorAuditionRender PRODUCT_NAME "ResonatorAuditionRender")

target_sources(ResonatorAuditionRender PRIVATE
    ResonatorAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/effects/resonator/Resonator.cpp)

target_include_directories(ResonatorAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(ResonatorAuditionRender PRIVATE
    DISHSOAP_NO_PLUGIN_ENTRY=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(ResonatorAuditionRender PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_audio_formats
    juce::juce_dsp
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# CI's core jobs deliberately avoid building every distributable plugin, but
# ctest still enumerates every registered executable. Keep one authoritative
# aggregate so a workflow cannot accidentally build three tests and then report
# the remaining tests as missing executables.
# Explicit full-bank audit builds/loads every actual product, independent of the
# faster processor tests used by CI. Derive coverage from the authoritative list.
juce_add_console_app(PluginBankAudit PRODUCT_NAME "PluginBankAudit")
target_sources(PluginBankAudit PRIVATE PluginBankAudit.cpp)
target_compile_definitions(PluginBankAudit PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_AU=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(PluginBankAudit PRIVATE juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
get_property(_audit_plugins GLOBAL PROPERTY DISHSOAP_PLUGIN_TARGETS)
set(_audit_paths "")
set(_audit_bundles "")
foreach(_audit_plugin IN LISTS _audit_plugins)
    # Discovery checks the path's .vst3 extension before resolving it. Keep
    # Linux/Windows bundle paths normalised, without a trailing /../.. segment.
    string(APPEND _audit_paths "$<PATH:GET_PARENT_PATH,$<PATH:GET_PARENT_PATH,$<TARGET_FILE_DIR:${_audit_plugin}_VST3>>>\n")
    list(APPEND _audit_bundles ${_audit_plugin}_VST3)
endforeach()
if(APPLE)
    # The bundle generator expression is available on macOS. Other platforms
    # use the same Contents/<architecture> executable layout above.
    set(_audit_paths "")
    foreach(_audit_plugin IN LISTS _audit_plugins)
        string(APPEND _audit_paths "$<TARGET_BUNDLE_DIR:${_audit_plugin}_VST3>\n")
    endforeach()
endif()
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/plugin-bank-audit-$<CONFIG>.txt" CONTENT "${_audit_paths}")
add_custom_target(DishSoapPluginBankAudit
    COMMAND $<TARGET_FILE:PluginBankAudit> "${CMAKE_BINARY_DIR}/plugin-bank-audit-$<CONFIG>.txt"
    DEPENDS PluginBankAudit ${_audit_bundles} USES_TERMINAL VERBATIM)

add_custom_target(DishSoapTests)
add_dependencies(DishSoapTests
    DevicesPanelTests
    ModelTests
    AgentAccessTests
    StuckNoteAudit
    EngineTests
    DspTests
    VocalPitchCorpusValidate
    VocalPitchTechniqueRender
    VocalPitchListeningValidate
    MidiFxProcessorTests
    ArpeggiatorProcessorTests
    PluginReliabilityTests
    DuckProcessorTests
    GlitchProcessorTests
    PluginScanIsolationTests
    ClapFormatTests
    PluginSandboxTransportTests
    DesktopWindowTests
    SliceToSamplesTests
    ClapCompatibilitySmoke
    SamplerProcessorTests
    DrumMachineProcessorTests
    BeatsProcessorTests
    GuitarProcessorTests
    GuitarAmpAuditionRender
    AmpProcessorTests
    ConvolutionProcessorTests
    SynthExpressionTests
    KeysProcessorTests
    CircuitProcessorTests
    GranulatorProcessorTests
    TapeMachineProcessorTests
    FilterLabProcessorTests
    TremoloProcessorTests
    ResonatorProcessorTests
    SpectralMeltProcessorTests
    FlangerProcessorTests
    RotaryProcessorTests
    SpringTankProcessorTests
    EqProcessorTests
    LooperProcessorTests
    BassProcessorTests
    OrganProcessorTests
    SoapBubblesProcessorTests
    DroneMachineProcessorTests
    ElectricGardenProcessorTests
    OperatorArcadeProcessorTests
    CabinetOfThingsProcessorTests
    WireChoirProcessorTests
    BreathEngineProcessorTests
    GhostChoirProcessorTests
    ParticleSamplerProcessorTests
    InstrumentLevelAudit)
if(TARGET PluginQualityAudit)   # Linux only (tests/editor-audit)
    add_dependencies(DishSoapTests PluginQualityAudit)
endif()

# Human listening gate rendered through the production processor and factory
# programs (the earlier prototype render remains useful feasibility evidence).
juce_add_console_app(KeysAuditionRender PRODUCT_NAME "KeysAuditionRender")

target_sources(KeysAuditionRender PRIVATE
    KeysAuditionRender.cpp
    ${CMAKE_SOURCE_DIR}/src/plugins/instruments/keys/Keys.cpp)

target_include_directories(KeysAuditionRender PRIVATE ${CMAKE_SOURCE_DIR}/src/plugins)

target_compile_definitions(KeysAuditionRender PRIVATE
    DISHSOAP_NO_PLUGIN_ENTRY=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(KeysAuditionRender PRIVATE
    dishsoap_shared
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_audio_formats
    juce::juce_dsp
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
