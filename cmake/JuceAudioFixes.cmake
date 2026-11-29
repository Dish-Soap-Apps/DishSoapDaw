# Local audio-device fixes for the pinned JUCE 8.0.13 sources. Uses the
# fail-closed dishsoap_patch_juce_literal() helper from JuceGuiFixes.cmake:
# an upstream change to the patched text stops the configure step for review.

# JUCE starts its ALSA callback thread with Thread::Priority::high, which is a
# no-op on Linux, so the whole mix and every plug-in ran on an ordinary
# SCHED_OTHER thread. Under desktop load (plug-in editors, a browser, a
# compiler) that thread missed its deadlines and playback cut out; through
# PipeWire's ALSA bridge the gaps did not even register as ALSA xruns.
# Ask for a realtime thread instead, and keep the stock behaviour when the
# system denies realtime scheduling (no RLIMIT_RTPRIO).
#
# JUCE priority 8 maps to SCHED_RR 79: above interrupt threads (50) and below
# PipeWire's own data loop (88), matching PlaybackEngine's render workers.
dishsoap_patch_juce_literal(
    "${juce_SOURCE_DIR}/modules/juce_audio_devices/native/juce_ALSA_linux.cpp"
    "        startThread (Priority::high);\n"
    "        // Dish Soap: realtime ALSA callback thread (see cmake/JuceAudioFixes.cmake).\n        if (! startRealtimeThread (RealtimeOptions{}.withPriority (8)))\n            startThread (Priority::high);\n")

# A float parameter whose range has no step was shown with seven decimals
# ("0.0000000", and 80 Hz stored as "79.9999847") in every bundled plug-in
# that does not format its own values - the generic editor, automation lanes
# and agents all read this text. Show about four significant figures instead;
# ranges with a step keep the decimals the step implies.
set(dishsoap_parameter_float "${juce_SOURCE_DIR}/modules/juce_audio_processors_headless/utilities/juce_AudioParameterFloat.cpp")
dishsoap_patch_juce_literal("${dishsoap_parameter_float}"
    "            return numDecimalPlaces;\n        }();"
    "            return approximatelyEqual (range.interval, 0.0f) ? -1 : numDecimalPlaces;\n        }();")
dishsoap_patch_juce_literal("${dishsoap_parameter_float}"
    "            String asText (v, numDecimalPlacesToDisplay);"
    "            const auto magnitude = std::abs (v);\n            const int places = numDecimalPlacesToDisplay >= 0 ? numDecimalPlacesToDisplay\n                             : magnitude >= 1000.0f ? 0 : magnitude >= 100.0f ? 1 : magnitude >= 10.0f ? 2 : 3;\n            String asText = places == 0 && numDecimalPlacesToDisplay < 0 ? String (roundToInt (v)) : String (v, places);")
unset(dishsoap_parameter_float)
