# Dish Soap Audio — the bundled standalone destructive audio-file editor.
# A deliberately separate app: the DAW's inline clip editor stays lean while
# deep editing grows here. Reuses the DAW's theme (compiled directly — the
# theme depends only on JUCE + BinaryData) and the shared DSP/core headers.

juce_add_gui_app(DishSoapAudio
    PRODUCT_NAME  "Dish Soap Audio"
    COMPANY_NAME  "Dish Soap"
    BUNDLE_ID     "org.dishsoap.audio"
    VERSION       ${PROJECT_VERSION}
    ICON_BIG      "${CMAKE_SOURCE_DIR}/design/brand/DishSoapMark.png")

target_sources(DishSoapAudio PRIVATE
    Main.cpp
    AudioEditorComponent.cpp
    BatchProcessingPanel.h
    BatchProcessor.h
    OfflineSpectrogram.h
    # The DAW's theme, compiled directly (JUCE + BinaryData only — verified).
    ../app/ui/theme/DishSoapLookAndFeel.cpp
    ../app/ui/theme/Fonts.cpp)

target_include_directories(DishSoapAudio PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../app)   # "ui/theme/Tokens.h" etc.

target_compile_definitions(DishSoapAudio PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:DishSoapAudio,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:DishSoapAudio,JUCE_VERSION>")

target_link_libraries(DishSoapAudio PRIVATE
    juce::juce_audio_utils      # device manager + formats + AudioAppComponent
    juce::juce_dsp              # offline spectral-view FFT
    DishSoapData                # embedded typefaces (BinaryData), defined in src/app
    dishsoap_shared             # WaveEditor, AudioEditOps, NoiseReduce, SampleIO
    dishsoap_stretch            # time-stretch / pitch-shift ops
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
