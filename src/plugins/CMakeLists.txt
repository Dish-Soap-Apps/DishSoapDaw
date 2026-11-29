# ── Bundled plugins ──────────────────────────────────────────────────────────
# Each plugin is its own target sharing src/shared. Built as VST3 + Standalone
# (AU/CLAP packaging is a later sub-milestone). Developers may opt into copying
# VST3s to their user plugin folder with DISHSOAP_COPY_PLUGINS_AFTER_BUILD;
# self-contained builds, CI and packaging leave installed plugins untouched.

# add_dishsoap_plugin(<target> <4-char code> "<Product Name>" <SYNTH|FX|FXMIDI|MIDIFX> <sources…>)
function(add_dishsoap_plugin target code product kind)
    set(formats VST3 Standalone)

    if(kind STREQUAL "SYNTH")
        set(synthArgs IS_SYNTH TRUE NEEDS_MIDI_INPUT TRUE)
    elseif(kind STREQUAL "SYNTHINPUT")
        set(synthArgs IS_SYNTH TRUE NEEDS_MIDI_INPUT TRUE)
    elseif(kind STREQUAL "MIDIFX")
        # A MIDI effect: keeps audio buses (so it fits the host's uniform stereo
        # path) but takes MIDI in and emits MIDI out.
        set(synthArgs IS_SYNTH FALSE NEEDS_MIDI_INPUT TRUE NEEDS_MIDI_OUTPUT TRUE)
    elseif(kind STREQUAL "FXMIDI")
        set(synthArgs IS_SYNTH FALSE NEEDS_MIDI_INPUT TRUE)
    else()
        set(synthArgs IS_SYNTH FALSE NEEDS_MIDI_INPUT FALSE)
    endif()

    juce_add_plugin(${target}
        PRODUCT_NAME            "${product}"
        COMPANY_NAME            "Dish Soap"
        BUNDLE_ID               "org.dishsoap.${target}"
        PLUGIN_MANUFACTURER_CODE Dish
        PLUGIN_CODE             ${code}
        FORMATS                 ${formats}
        COPY_PLUGIN_AFTER_BUILD ${DISHSOAP_COPY_PLUGINS_AFTER_BUILD}
        ${synthArgs})

    target_compile_definitions(${target} PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0)

    target_link_libraries(${target} PRIVATE
        dishsoap_shared
        juce::juce_audio_utils
        juce::juce_dsp                       # FFT for the analyser/spectrogram
        PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

    target_sources(${target} PRIVATE ${ARGN})

    # A build gets the package's layout too (cmake/Packaging.cmake):
    # VST3/<Product>.vst3 beside the built app is a link to this plug-in's
    # build output. The app looks for its own plug-ins there (PluginHost), so
    # a build hosts the plug-ins built with it, never an older install's
    # copies its settings were scanned with. (macOS keeps that folder beside
    # the .app; Linux is the platform tested so far.)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND TARGET DishSoapApp)
        add_custom_command(TARGET ${target}_VST3 POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:DishSoapApp>/VST3"
            COMMAND "${CMAKE_COMMAND}" -E create_symlink
                    "$<TARGET_FILE_DIR:${target}_VST3>/../.."
                    "$<TARGET_FILE_DIR:DishSoapApp>/VST3/${product}.vst3"
            VERBATIM)
    endif()

    # Record (target, product) so the packaging step can stage each built
    # .vst3 without re-deriving product names. Parallel global lists.
    set_property(GLOBAL APPEND PROPERTY DISHSOAP_PLUGIN_TARGETS  "${target}")
    set_property(GLOBAL APPEND PROPERTY DISHSOAP_PLUGIN_PRODUCTS "${product}")
    if(kind STREQUAL "MIDIFX")
        set_property(GLOBAL APPEND PROPERTY DISHSOAP_MIDI_EFFECT_PRODUCTS "${product}")
    endif()
endfunction()

# ── Effects (easy → hard; more arrive in later sub-milestones) ───────────────
add_dishsoap_plugin(DishSoapDistortion Dist "Dish Soap Distortion" FX effects/distortion/Distortion.cpp)
add_dishsoap_plugin(DishSoapBitCrush   Btcr "Dish Soap BitCrush"   FX effects/bitcrush/BitCrush.cpp)
add_dishsoap_plugin(DishSoapDelay      Dely "Dish Soap Delay"      FX effects/delay/Delay.cpp)
add_dishsoap_plugin(DishSoapCompressor Mcmp "Dish Soap Compressor" FX effects/compressor/Compressor.cpp)
add_dishsoap_plugin(DishSoapDuck       Duck "Dish Soap Duck"       FX effects/duck/Duck.cpp)
add_dishsoap_plugin(DishSoapLimiter    Mlim "Dish Soap Limiter"    FX effects/limiter/Limiter.cpp)
add_dishsoap_plugin(DishSoapGate       Mgat "Dish Soap Gate"       FX effects/gate/Gate.cpp)
add_dishsoap_plugin(DishSoapChorus     Mcho "Dish Soap Chorus"     FX effects/chorus/Chorus.cpp)
add_dishsoap_plugin(DishSoapTremolo    Mtrm "Dish Soap Tremolo"    FX effects/tremolo/Tremolo.cpp)
add_dishsoap_plugin(DishSoapRingMod    Mrng "Dish Soap Ring Mod"   FX effects/ringmod/RingMod.cpp)
add_dishsoap_plugin(DishSoapPhaser     Mphs "Dish Soap Phaser"     FX effects/phaser/Phaser.cpp)
add_dishsoap_plugin(DishSoapImager     Mimg "Dish Soap Imager"     FX effects/imager/Imager.cpp)
add_dishsoap_plugin(DishSoapTransient  Mtra "Dish Soap Transient"  FX effects/transient/Transient.cpp)
add_dishsoap_plugin(DishSoapDeEsser    Mdes "Dish Soap De-esser"   FX effects/deesser/DeEsser.cpp)
add_dishsoap_plugin(DishSoapPingPong   Mppd "Dish Soap Ping-Pong"  FX effects/pingpong/PingPong.cpp)
add_dishsoap_plugin(DishSoapTapeDelay  Mtap "Dish Soap Tape Delay" FX effects/tapedelay/TapeDelay.cpp)
add_dishsoap_plugin(DishSoapReverb     Mrvb "Dish Soap Reverb"     FX effects/reverb/Reverb.cpp)
add_dishsoap_plugin(DishSoapConvo     Mcnv "Dish Soap Convolution" FX effects/convolution/Convolution.cpp)
add_dishsoap_plugin(DishSoapMulti     Mmbc "Dish Soap Multiband"   FX effects/multiband/Multiband.cpp)
add_dishsoap_plugin(DishSoapAmp        Mamp "Dish Soap Amp"        FX effects/ampsim/AmpSim.cpp)
add_dishsoap_plugin(DishSoapEQ         Meqz "Dish Soap EQ"         FX effects/eq/Eq.cpp)
add_dishsoap_plugin(DishSoapSpectro    Mspc "Dish Soap Spectrogram" FX effects/spectrogram/Spectrogram.cpp)
add_dishsoap_plugin(DishSoapGlitch     Mglh "Dish Soap Glitch"      FX effects/glitch/Glitch.cpp)
add_dishsoap_plugin(DishSoapGranulator Mgrn "Dish Soap Granulator"  FX effects/granulator/Granulator.cpp)
add_dishsoap_plugin(DishSoapTapeMachine Mtmc "Dish Soap Tape Machine" FX effects/tapemachine/TapeMachine.cpp)
add_dishsoap_plugin(DishSoapFilterLab  Mflb "Dish Soap Filter Lab"   FX effects/filterlab/FilterLab.cpp)
add_dishsoap_plugin(DishSoapResonator  Mrsn "Dish Soap Resonator"    FXMIDI effects/resonator/Resonator.cpp)
add_dishsoap_plugin(DishSoapSpectralMelt Mmel "Dish Soap Spectral Melt" FX effects/spectralmelt/SpectralMelt.cpp)
add_dishsoap_plugin(DishSoapFlanger      Mflg "Dish Soap Flanger"      FX effects/flanger/Flanger.cpp)
add_dishsoap_plugin(DishSoapRotary       Mrot "Dish Soap Rotary"       FX effects/rotary/Rotary.cpp)
add_dishsoap_plugin(DishSoapSpringTank   Mspr "Dish Soap Spring Tank"  FX effects/springtank/SpringTank.cpp)
add_dishsoap_plugin(DishSoapLooper       Mlop "Dish Soap Looper"       FX effects/looper/Looper.cpp)
add_dishsoap_plugin(DishSoapRadio      Mrad "Dish Soap Radio"       FX effects/radio/Radio.cpp)
add_dishsoap_plugin(DishSoapVocoder    Mvoc "Dish Soap Vocoder"     FXMIDI effects/vocoder/Vocoder.cpp)
add_dishsoap_plugin(DishSoapHarmonizer Mhrm "Dish Soap Harmonizer"  FX effects/harmonizer/Harmonizer.cpp)
target_link_libraries(DishSoapHarmonizer PRIVATE dishsoap_stretch)

# ── MIDI effects ─────────────────────────────────────────────────────────────
add_dishsoap_plugin(DishSoapArp        Marp "Dish Soap Arp"        MIDIFX midi-effects/arpeggiator/Arpeggiator.cpp)
add_dishsoap_plugin(DishSoapChord      Mchd "Dish Soap Chord"      MIDIFX midi-effects/chord/Chord.cpp)
add_dishsoap_plugin(DishSoapNoteFilter Mnfl "Dish Soap Note Filter" MIDIFX midi-effects/notefilter/NoteFilter.cpp)
add_dishsoap_plugin(DishSoapHumanize   Mhum "Dish Soap Humanize"   MIDIFX midi-effects/humanize/Humanize.cpp)

# ── Instruments ──────────────────────────────────────────────────────────────
add_dishsoap_plugin(DishSoapSubSynth   Msyn "Dish Soap SubSynth"   SYNTH instruments/subsynth/SubSynth.cpp)
add_dishsoap_plugin(DishSoapSampler    Msmp "Dish Soap Sampler"    SYNTH instruments/sampler/Sampler.cpp)
add_dishsoap_plugin(DishSoapDrums      Mdrm "Dish Soap DrumMachine" SYNTH instruments/drummachine/DrumMachine.cpp)
add_dishsoap_plugin(DishSoapBeats      Mbts "Dish Soap Beats"      SYNTH instruments/beats/Beats.cpp)
add_dishsoap_plugin(DishSoapDrumSynth  Mdsn "Dish Soap DrumSynth"  SYNTH instruments/drumsynth/DrumSynth.cpp)
add_dishsoap_plugin(DishSoapWaveTable  Mwtb "Dish Soap WaveTable"  SYNTH instruments/wavetable/WaveTable.cpp)
add_dishsoap_plugin(DishSoapGuitar     Mgtr "Dish Soap Guitar"     SYNTH instruments/guitar/Guitar.cpp)
add_dishsoap_plugin(DishSoapKeys       Mkey "Dish Soap Keys"       SYNTH instruments/keys/Keys.cpp)
add_dishsoap_plugin(DishSoapCircuit    Mcir "Dish Soap Circuit"    SYNTH instruments/circuit/Circuit.cpp)
add_dishsoap_plugin(DishSoapBass       Mbas "Dish Soap Bass"       SYNTH instruments/bass/Bass.cpp)
add_dishsoap_plugin(DishSoapOrgan      Morg "Dish Soap Organ"      SYNTH instruments/organ/Organ.cpp)
add_dishsoap_plugin(SoapBubbles        Mbub "Soap Bubbles"          SYNTH instruments/soapbubbles/SoapBubbles.cpp)
add_dishsoap_plugin(DishSoapDroneMachine Mdrn "Dish Soap Drone Machine" SYNTH instruments/dronemachine/DroneMachine.cpp)
add_dishsoap_plugin(DishSoapElectricGarden Megr "Electric Garden"       SYNTH instruments/electricgarden/ElectricGarden.cpp)
add_dishsoap_plugin(DishSoapOperatorArcade Mopa "Operator Arcade"       SYNTH instruments/operatorarcade/OperatorArcade.cpp)
add_dishsoap_plugin(DishSoapCabinetOfThings Mcot "Cabinet of Things"     SYNTH instruments/cabinetofthings/CabinetOfThings.cpp)
add_dishsoap_plugin(DishSoapWireChoir Mwcr "Wire Choir"                  SYNTH instruments/wirechoir/WireChoir.cpp)
add_dishsoap_plugin(DishSoapBreathEngine Mbre "Breath Engine"            SYNTH instruments/breathengine/BreathEngine.cpp)
add_dishsoap_plugin(DishSoapGhostChoir Mgch "Ghost Choir"                SYNTH instruments/ghostchoir/GhostChoir.cpp)
add_dishsoap_plugin(DishSoapParticleSampler Mprt "Particle Sampler"       SYNTHINPUT
    instruments/sampler/Sampler.cpp instruments/particlesampler/ParticleSampler.cpp)
target_compile_definitions(DishSoapParticleSampler PRIVATE DISHSOAP_PARTICLE_BUILD=1)

# Plug-in scans cannot tell a MIDI effect from an audio effect (VST3 has no such
# flag), so tell the host which bundled plug-ins are MIDI effects. Without this
# the browser would not list them as MIDI effects until each had loaded once.
get_property(_dishsoap_midi_effects GLOBAL PROPERTY DISHSOAP_MIDI_EFFECT_PRODUCTS)
list(JOIN _dishsoap_midi_effects "|" _dishsoap_midi_effect_list)
target_compile_definitions(DishSoapApp PRIVATE
    DISHSOAP_BUNDLED_MIDI_EFFECTS="${_dishsoap_midi_effect_list}")
