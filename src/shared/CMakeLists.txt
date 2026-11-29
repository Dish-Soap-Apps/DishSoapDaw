# Reusable DSP + plugin-core building blocks, shared by every bundled plugin
# (and exercised directly by DspTests). Header-only, so an INTERFACE library
# that just exposes the include root: plugins include "dsp/…" and "core/…".
add_library(dishsoap_shared INTERFACE)
target_include_directories(dishsoap_shared INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})

# Time-stretch / pitch-shift. The IStretcher interface is header-only (part of
# dishsoap_shared); this compiled lib carries the Signalsmith backend so the
# heavy template header is built in exactly one TU. Consumers link
# dishsoap_stretch and include "dsp/IStretcher.h".
add_library(dishsoap_stretch STATIC
    dsp/SignalsmithStretcher.cpp
    dsp/RealtimePitchShifter.cpp
    dsp/VocalPitchRender.cpp
    dsp/StretchRender.cpp)
target_link_libraries(dishsoap_stretch
    PUBLIC  dishsoap_shared juce::juce_audio_basics
    PRIVATE signalsmith-stretch)
