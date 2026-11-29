# ── Isolated native-plugin scanner ───────────────────────────────────────────
# A deliberately small helper process probes exactly one plugin per launch. It
# is copied beside the DAW executable on every platform so a plugin crash cannot
# bring down either the application or the remainder of a scan.
juce_add_console_app(DishSoapPluginScanner
    PRODUCT_NAME "Dish Soap Plugin Scanner"
    COMPANY_NAME "Dish Soap"
    BUNDLE_ID "org.dishsoap.plugin-scanner")
set_target_properties(DishSoapPluginScanner PROPERTIES OUTPUT_NAME "Dish Soap Plugin Scanner")

target_sources(DishSoapPluginScanner PRIVATE
    hosting/PluginScannerMain.cpp
    hosting/PluginScanIsolation.cpp
    hosting/ClapPluginFormat.cpp)

target_include_directories(DishSoapPluginScanner PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(DishSoapPluginScanner PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=1)
target_link_libraries(DishSoapPluginScanner PRIVATE
    juce::juce_audio_utils
    dishsoap_clap_sdk
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# Runtime sandbox worker. It loads a serialized native-plugin description and
# state, then processes fixed-capacity audio/MIDI blocks through the separately
# packaged child. Host/engine proxy integration is layered on this foundation.
juce_add_console_app(DishSoapPluginWorker
    PRODUCT_NAME "Dish Soap Plugin Worker"
    COMPANY_NAME "Dish Soap"
    BUNDLE_ID "org.dishsoap.plugin-worker")
set_target_properties(DishSoapPluginWorker PROPERTIES OUTPUT_NAME "Dish Soap Plugin Worker")
target_sources(DishSoapPluginWorker PRIVATE
    hosting/PluginWorkerMain.cpp
    hosting/PluginSandboxConfig.h
    hosting/ClapPluginFormat.cpp
    ui/DesktopWindowOwnership.cpp)
target_include_directories(DishSoapPluginWorker PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/src/shared)
target_compile_definitions(DishSoapPluginWorker PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=1
    JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(DishSoapPluginWorker PRIVATE
    juce::juce_audio_utils
    dishsoap_clap_sdk
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# ── Agent access helper (dishsoap-mcp) ────────────────────────────────────────
# The stdio MCP server that MCP clients launch. It relays tool calls to a
# running Dish Soap over the per-user local socket (agent/AgentSocket) and
# links juce_core only: no networking, no GUI. Off unless the user enables
# Settings > General > Agent access. See docs/AGENT_ACCESS.md.
juce_add_console_app(DishSoapMcpBridge
    PRODUCT_NAME "dishsoap-mcp"
    COMPANY_NAME "Dish Soap"
    BUNDLE_ID "org.dishsoap.mcp-bridge")
set_target_properties(DishSoapMcpBridge PROPERTIES OUTPUT_NAME "dishsoap-mcp")
target_sources(DishSoapMcpBridge PRIVATE
    agent/McpBridgeMain.cpp
    agent/McpSession.cpp
    agent/AgentClient.cpp
    agent/AgentSocket.cpp
    agent/AgentToolCatalog.cpp)
target_include_directories(DishSoapMcpBridge PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(DishSoapMcpBridge PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)
target_link_libraries(DishSoapMcpBridge PRIVATE
    juce::juce_core
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# ── Dish Soap host application (Phase 0: hello-audio shell) ────────────────────
juce_add_gui_app(DishSoapApp
    PRODUCT_NAME  "Dish Soap"
    COMPANY_NAME  "Dish Soap"
    BUNDLE_ID     "org.dishsoap.daw"
    VERSION       ${PROJECT_VERSION}
    # JUCE fits the supplied compact mark into square .icns/.ico canvases,
    # preserving its aspect ratio and transparent background.
    ICON_BIG      "${CMAKE_SOURCE_DIR}/design/brand/DishSoapMark.png"
    # Recording: macOS denies audio input unless the bundle declares why.
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Dish Soap uses your audio input to record tracks.")

target_sources(DishSoapApp PRIVATE
    Main.cpp
    MainComponent.cpp
    model/ProjectModel.cpp
    io/MusicXml.cpp
    io/ScorePdf.cpp
    io/VocalAnalysisCoordinator.cpp
    io/VocalEditorSession.h
    io/SampleCache.cpp
    engine/PlaybackEngine.cpp
    engine/ToneEngine.cpp
    hosting/PluginHost.cpp
    hosting/ClapPluginFormat.cpp
    hosting/PluginRenderProxy.h
    hosting/PluginSandboxEligibility.h
    hosting/PluginSandboxRecovery.h
    hosting/PluginStateFingerprint.h
    hosting/PluginScanIsolation.cpp
    hosting/PluginSandboxProcess.cpp
    agent/AgentAnalysis.cpp
    agent/AgentEditTools.cpp
    agent/AgentAutomationTools.cpp
    agent/AgentGuide.cpp
    agent/AgentProjectTools.cpp
    agent/AgentServer.cpp
    agent/AgentSocket.cpp
    agent/AgentToolCatalog.cpp
    agent/AgentTools.cpp
    ui/AudioSettingsPanel.cpp
    ui/BrowserPanel.cpp
    ui/ComputerKeyboardPlayer.cpp
    ui/DesktopWindowOwnership.cpp
    ui/DrumGridEditor.cpp
    ui/EditorPanel.cpp
    ui/MixerView.cpp
    ui/PianoRollEditor.cpp
    ui/ScoreEditor.cpp
    ui/SliceEditor.cpp
    ui/PluginChainPanel.cpp
    ui/TimelineView.cpp
    ui/VocalPitchEditorComponent.cpp
    ui/TransportBar.cpp
    ui/LauncherPanel.cpp
    ui/theme/DishSoapLookAndFeel.cpp
    ui/theme/Fonts.cpp
    ../plugins/effects/eq/Eq.cpp
    ../plugins/effects/compressor/Compressor.cpp
    ../plugins/effects/limiter/Limiter.cpp)

# Bundled typefaces (Inter + Space Mono, both SIL OFL 1.1) embedded as
# binary resources so the app ships its own look — no system-font fallback, and
# self-contained for the AGPL build. juce_add_binary_data generates BinaryData.h
# with one symbol per file (e.g. BinaryData::InterRegular_ttf).
# The guide agents read through get_guide (and get_plugin_info's entries):
# docs/AGENT_GUIDE.md, embedded so the app serves the copy it was built with.
juce_add_binary_data(DishSoapAgentGuide
    HEADER_NAME AgentGuideData.h
    NAMESPACE AgentGuideData
    SOURCES ${CMAKE_SOURCE_DIR}/docs/AGENT_GUIDE.md)

juce_add_binary_data(DishSoapData SOURCES
    ui/theme/fonts/InterRegular.ttf
    ui/theme/fonts/InterSemiBold.ttf
    ui/theme/fonts/SpaceMonoRegular.ttf
    ${CMAKE_SOURCE_DIR}/design/brand/DishSoapMark.png
    ${CMAKE_SOURCE_DIR}/design/brand/DishSoapMarkSmall.svg
    ${CMAKE_SOURCE_DIR}/design/brand/DishSoapWordmark.png)

# Each target sees headers relative to src/app (e.g. "ui/theme/Tokens.h").
target_include_directories(DishSoapApp PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/src/plugins)

# Module flags JUCE recommends; warnings are on so we catch mistakes early.
target_compile_definitions(DishSoapApp PRIVATE
    JUCE_WEB_BROWSER=0          # we host no web views
    JUCE_USE_CURL=0             # no networking in the app
    JUCE_PLUGINHOST_VST3=1      # third-party (and our Phase 8) plugins
    JUCE_PLUGINHOST_AU=1        # ignored off-macOS
    JUCE_MODAL_LOOPS_PERMITTED=1  # ThreadWithProgressWindow::runThread (plugin scan)
    DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT=1
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:DishSoapApp,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:DishSoapApp,JUCE_VERSION>")

target_link_libraries(DishSoapApp PRIVATE
    juce::juce_audio_utils      # AudioAppComponent, device manager, formats
    juce::juce_dsp              # FFT: browser key detection, spectrum views
    Ableton::Link                # local-network tempo / beat / phase sync
    DishSoapData                # embedded typefaces (BinaryData)
    DishSoapAgentGuide          # docs/AGENT_GUIDE.md for the get_guide agent tool
    dishsoap_shared             # shared DSP (Biquad for the LUFS K-weighting)
    dishsoap_stretch            # offline pitch-preserving warp bake (tempo follow)
    dishsoap_clap_sdk            # official CLAP ABI headers (MIT)
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# This target is intentionally always out-of-date when DishSoapApp is built:
# changing only a helper must still refresh the copies inside an existing app
# bundle even when the main executable itself does not need to relink.
add_custom_target(DishSoapAppHelpers
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:DishSoapApp>
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:DishSoapPluginScanner>
            $<TARGET_FILE_DIR:DishSoapApp>
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:DishSoapPluginWorker>
            $<TARGET_FILE_DIR:DishSoapApp>
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:DishSoapMcpBridge>
            $<TARGET_FILE_DIR:DishSoapApp>
    DEPENDS DishSoapPluginScanner DishSoapPluginWorker DishSoapMcpBridge
    COMMENT "Refreshing isolated plugin scanner, runtime worker and agent helpers")
add_dependencies(DishSoapApp DishSoapAppHelpers)
