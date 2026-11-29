#pragma once

#include "SoapBubbles.h"
#include "core/PluginUI.h"

#include <array>
#include <map>
#include <memory>

namespace dishsoap
{
class SoapBubblesEditor final : public juce::AudioProcessorEditor,
                                private juce::Timer
{
public:
    explicit SoapBubblesEditor (SoapBubblesProcessor& processorToUse)
        : AudioProcessorEditor (processorToUse), bubbles (processorToUse), state (processorToUse.getState())
    {
        setTitle ("Soap Bubbles");
        setDescription ("Four-layer morphing pad instrument with expressive motion and a diffusion garden.");
        colours = { juce::Colour (0xff8FE8FF), juce::Colour (0xffFF91C8),
                    juce::Colour (0xff9FA7FF), juce::Colour (0xffFFD981) };
        for (int i = 0; i < 4; ++i)
        {
            layerLooks[(size_t) i].arc = colours[(size_t) i];
            auto& controls = layers[(size_t) i];
            const auto prefix = "layer" + juce::String (i + 1);
            setupKnob (controls.morph, prefix + "Morph", controls.morphAttachment, layerLooks[(size_t) i]);
            setupKnob (controls.level, prefix + "Level", controls.levelAttachment, layerLooks[(size_t) i]);
            setupKnob (controls.detune, prefix + "Detune", controls.detuneAttachment, layerLooks[(size_t) i]);
            setupKnob (controls.motion, prefix + "Motion", controls.motionAttachment, layerLooks[(size_t) i]);
            controls.octave.addItemList ({ "2 OCTAVES DOWN", "1 OCTAVE DOWN", "AS PLAYED", "1 OCTAVE UP", "2 OCTAVES UP" }, 1);
            styleChoice (controls.octave);
            addAndMakeVisible (controls.octave);
            controls.octaveAttachment = std::make_unique<ComboAttachment> (state, prefix + "Octave", controls.octave);
        }

        globalLook.arc = juce::Colour (0xffB7F3E4);
        warmLook.arc = juce::Colour (0xffFFD981);
        roseLook.arc = juce::Colour (0xffFF91C8);
        addGlobals ({ { "attack", "ATTACK" }, { "decay", "DECAY" }, { "sustain", "SUSTAIN" },
                      { "release", "RELEASE" }, { "cutoff", "CUTOFF" }, { "resonance", "RESONANCE" },
                      { "filterMotion", "FILTER MOTION" }, { "motionRate", "MOTION RATE" } }, globalLook);
        addGlobals ({ { "bloom", "BLOOM" }, { "drift", "DRIFT" }, { "shimmer", "SHIMMER" },
                      { "width", "WIDTH" } }, warmLook);
        addGlobals ({ { "space", "REVERB MIX" }, { "reverb", "REVERB DECAY" },
                      { "diffusion", "DIFFUSION" }, { "output", "OUTPUT" } }, roseLook);
        motionSync.addItemList ({ "FREE", "2 BARS", "1 BAR", "1/2", "1/4" }, 1);
        styleChoice (motionSync);
        addAndMakeVisible (motionSync);
        motionSyncAttachment = std::make_unique<ComboAttachment> (state, "motionSync", motionSync);

        motionSync.setTooltip ("Motion sync: Free runs the motion LFO at Motion Rate; the others lock it to the song's bars and beats");
        globals["cutoff"].slider->setTooltip ("Cutoff: the filter's frequency; below it the sound passes, above it is softened");
        globals["filterMotion"].slider->setTooltip ("Filter motion: how far the motion LFO sweeps the cutoff (below zero, the other way)");
        globals["motionRate"].slider->setTooltip ("Motion rate: how fast the motion LFO turns. Applies when Motion Sync is Free; "
                                                  "otherwise motion follows the Sync division");
        globals["bloom"].slider->setTooltip ("Bloom: how much brighter each note gets as it swells");
        globals["drift"].slider->setTooltip ("Drift: how far each layer's Motion bends its pitch and level. "
                                             "Applies when a layer that is turned up has its Motion away from zero");
        globals["shimmer"].slider->setTooltip ("Shimmer: adds a soft tone an octave above each layer");
        globals["width"].slider->setTooltip ("Width: how far the layers spread across left and right");
        globals["space"].slider->setTooltip ("Reverb mix: how much reverb is heard");
        globals["reverb"].slider->setTooltip ("Reverb decay: how long the reverb tail lasts. Applies when Reverb Mix is above zero");
        globals["diffusion"].slider->setTooltip ("Diffusion: how smooth and smeared the reverb is. Applies when Reverb Mix is above zero");
        for (auto& controls : layers)
        {
            const juce::String when (". Applies when this layer's Level is above zero");
            controls.morph.setTooltip ("Wave: blends through Sine, Triangle, Saw and Pulse; the read-out names the blend" + when);
            controls.detune.setTooltip ("Detune: tunes this layer a little up or down, in cents" + when);
            controls.motion.setTooltip ("Motion: how much the motion LFO moves this layer's pitch and level "
                                        "(below zero, the other way)" + when);
            controls.octave.setTooltip ("Octave: plays this layer up or down from the note you play" + when);
        }
        updateActive();

        setResizable (false, false);
        setSize (1180, 750);
        startTimerHz (30);
    }

    ~SoapBubblesEditor() override
    {
        stopTimer();
        for (auto& controls : layers)
        {
            controls.morph.setLookAndFeel (nullptr);
            controls.level.setLookAndFeel (nullptr);
            controls.detune.setLookAndFeel (nullptr);
            controls.motion.setLookAndFeel (nullptr);
        }
        for (auto& [id, knob] : globals)
        {
            juce::ignoreUnused (id);
            knob.slider->setLookAndFeel (nullptr);
        }
    }

    void timerCallback() override
    {
        updateActive();
        // Levels fall back gently so the read-outs can be read.
        const auto follow = [] (float& shown, float now) { shown = juce::jmax (now, shown * .88f); if (shown < 1.0e-5f) shown = 0; };
        follow (shownOut, bubbles.uiOutPeak.load (std::memory_order_relaxed));
        follow (shownWet, bubbles.uiWetPeak.load (std::memory_order_relaxed));
        for (size_t layer = 0; layer < 4; ++layer)
            follow (shownLayer[layer], bubbles.uiLayerPeak[layer].load (std::memory_order_relaxed));
        repaint (gardenBounds);
        // The voice count sits in the header, outside the garden.
        const int voicesNow = bubbles.uiActiveVoices.load();
        if (voicesNow != shownVoices)
        {
            shownVoices = voicesNow;
            repaint (voiceCountBounds());
        }
    }

    juce::Rectangle<int> voiceCountBounds() const { return { getWidth() - 150, 16, 130, 18 }; }

    void paint (juce::Graphics& g) override
    {
        auto full = getLocalBounds().toFloat();
        g.setGradientFill ({ juce::Colour (0xff17182A), full.getX(), full.getY(),
                             juce::Colour (0xff090A14), full.getRight(), full.getBottom(), true });
        g.fillRect (full);
        juce::ColourGradient glow (juce::Colour (0xff764DFF).withAlpha (.14f), 180, 80,
                                   juce::Colour (0xff17C9E8).withAlpha (0.0f), 700, 500, true);
        g.setGradientFill (glow);
        g.fillRect (full);

        g.setColour (juce::Colours::white.withAlpha (.025f));
        for (int y = 8; y < getHeight(); y += 9)
            g.drawHorizontalLine (y, 0, (float) getWidth());

        g.setFont (juce::FontOptions (22).withStyle ("Bold"));
        g.setColour (juce::Colour (0xffF5F2FF));
        g.drawText ("SOAP BUBBLES", 20, 6, 250, 30, juce::Justification::centredLeft);
        g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
        g.setColour (juce::Colour (0xffA8A9C8));
        g.drawText ("FOUR-LAYER IRIDESCENT PAD GARDEN  /  POLYPHONIC MOTION ENGINE",
                    21, 31, 500, 14, juce::Justification::centredLeft);
        g.setColour (juce::Colour (0xffB7F3E4));
        g.drawText (juce::String (bubbles.uiActiveVoices.load()) + " OF "
                    + juce::String (SoapBubblesProcessor::numVoices) + " VOICES",
                    voiceCountBounds(), juce::Justification::centredRight);

        drawCard (g, gardenBounds, "VOICES, LAYER LEVELS AND OUTPUT", juce::Colour (0xff8FE8FF));
        drawGarden (g);
        drawCard (g, globalBounds, "ENVELOPE, FILTER, MOTION AND REVERB", juce::Colour (0xffFF91C8));
        static constexpr const char* layerNames[] { "PEARL", "ROSE", "SKY", "GOLD" };
        for (int i = 0; i < 4; ++i)
        {
            drawCard (g, layerBounds[(size_t) i], "LAYER " + juce::String (i + 1) + "  (" + layerNames[i] + ")",
                      colours[(size_t) i]);
            const auto& controls = layers[(size_t) i];
            label (g, controls.morph, "WAVE");
            label (g, controls.level, "LEVEL");
            label (g, controls.detune, "DETUNE");
            label (g, controls.motion, "MOTION");
            g.setColour (juce::Colour (0xff9295B5));
            g.setFont (juce::FontOptions (10).withStyle ("Bold"));
            auto oct = controls.octave.getBounds();
            g.drawText ("OCTAVE", oct.getX(), oct.getY() - 14, oct.getWidth(), 13, juce::Justification::centred);
        }
        for (const auto& [id, knob] : globals)
        {
            juce::ignoreUnused (id);
            g.setColour (juce::Colour (0xff9295B5));
            // 10 pt, never narrowed: a long name takes a second line, sitting
            // on the dial like a one-line name does.
            g.setFont (juce::FontOptions (10).withStyle ("Bold"));
            g.drawFittedText (knob.label, knob.labelBounds.reduced (1, 0), juce::Justification::centredBottom, 2, 1.0f);
        }
        g.setColour (juce::Colour (0xff9295B5));
        // Beside the box: there is no room above it inside the window.
        g.setFont (juce::FontOptions (10).withStyle ("Bold"));
        auto sync = motionSync.getBounds();
        g.drawText ("MOTION SYNC", sync.getX() - 96, sync.getY(), 88, sync.getHeight(), juce::Justification::centredRight);
    }

    void resized() override
    {
        auto body = getLocalBounds();
        body.removeFromTop (50);
        body.reduce (12, 8);
        auto top = body.removeFromTop (270);
        gardenBounds = top.removeFromLeft (575);
        top.removeFromLeft (10);
        globalBounds = top;
        body.removeFromTop (10);
        const int cardWidth = (body.getWidth() - 30) / 4;
        for (int i = 0; i < 4; ++i)
        {
            layerBounds[(size_t) i] = body.removeFromLeft (i == 3 ? body.getWidth() : cardWidth);
            if (i < 3)
                body.removeFromLeft (10);
            layoutLayer (layers[(size_t) i], layerBounds[(size_t) i].reduced (10, 26));
        }

        auto global = globalBounds.reduced (10, 27);
        auto row1 = global.removeFromTop (105);
        layoutGlobals (row1, { "attack", "decay", "sustain", "release", "cutoff", "resonance",
                               "filterMotion", "motionRate" });
        global.removeFromTop (5);
        layoutGlobals (global, { "bloom", "drift", "shimmer", "width", "space", "reverb",
                                 "diffusion", "output" });
        motionSync.setBounds (getWidth() - 250, 10, 92, 36);
    }

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    struct LayerControls
    {
        juce::Slider morph, level, detune, motion;
        juce::ComboBox octave;
        std::unique_ptr<SliderAttachment> morphAttachment, levelAttachment, detuneAttachment, motionAttachment;
        std::unique_ptr<ComboAttachment> octaveAttachment;
    };
    struct GlobalKnob
    {
        std::unique_ptr<juce::Slider> slider;
        std::unique_ptr<SliderAttachment> attachment;
        juce::String label;
        juce::Rectangle<int> labelBounds;
    };

    void setupKnob (juce::Slider& slider, const juce::String& id,
                    std::unique_ptr<SliderAttachment>& attachment, juce::LookAndFeel& look)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        // Wide enough for the number and its unit; the narrowest dial is 64 wide.
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, id.endsWith ("Morph") ? 96 : 62, 14);
        slider.setColour (juce::Slider::textBoxTextColourId, juce::Colour (0xffBEC1D9));
        slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        slider.setLookAndFeel (&look);
        addAndMakeVisible (slider);
        attachment = std::make_unique<SliderAttachment> (state, id, slider);
        showUnits (id, slider);
    }

    // What each read-out's number is, as the processor uses it. Called once
    // the attachment exists, since that installs the plain number.
    static void showUnits (const juce::String& id, juce::Slider& slider)
    {
        if (id.endsWith ("Morph"))                                  showAsWaveBlend (slider);
        else if (id.endsWith ("Detune"))                            pui::showUnit (slider, " ct");
        else if (id == "attack" || id == "decay" || id == "release") pui::showUnit (slider, " s");
        else if (id == "cutoff")                                    pui::showAsFrequency (slider);
        else if (id == "motionRate")                                pui::showUnit (slider, " Hz");
        else if (id == "output")                                    pui::showUnit (slider, " dB");
        else                                                        pui::showAsPercent (slider);
    }

    // A layer's Morph runs 0 to 3 through four waves, blending neighbours:
    // "Sine", "Sine>Tri 40%", "Tri", ... A plain number typed in still works.
    static void showAsWaveBlend (juce::Slider& slider)
    {
        static const char* const names[] { "Sine", "Tri", "Saw", "Pulse" };
        slider.textFromValueFunction = [] (double value)
        {
            const double position = juce::jlimit (0.0, 3.0, value);
            const int percent = juce::roundToInt (position * 100.0);
            const int index = juce::jmin (3, percent / 100), blend = percent - index * 100;
            if (blend == 0)
                return juce::String (names[index]);
            return juce::String (names[index]) + ">" + names[index + 1] + " " + juce::String (blend) + "%";
        };
        slider.valueFromTextFunction = [] (const juce::String& text)
        {
            const auto trimmed = text.trim();
            if (trimmed.containsOnly ("-0123456789."))
                return trimmed.getDoubleValue();
            for (int index = 0; index < 4; ++index)
                if (trimmed.startsWithIgnoreCase (names[index]))
                {
                    const double blend = trimmed.fromLastOccurrenceOf (" ", false, false)
                                                .retainCharacters ("0123456789.").getDoubleValue();
                    return (double) index + (trimmed.containsChar ('>') ? blend / 100.0 : 0.0);
                }
            return 0.0;
        };
        slider.setTextValueSuffix ({});
        slider.updateText();
    }

    // Fades the controls the sound is not using right now.
    void updateActive()
    {
        auto value = [this] (const juce::String& id) { return state.getRawParameterValue (id)->load(); };
        // Motion runs at the Sync division unless Sync is Free.
        pui::setActive (*globals["motionRate"].slider, (int) value ("motionSync") == 0);
        // Reverb and Diffusion shape the wet sound, whose level is Space.
        const bool wetHeard = value ("space") > 0.0005f;
        pui::setActive (*globals["reverb"].slider, wetHeard);
        pui::setActive (*globals["diffusion"].slider, wetHeard);
        // A layer at zero level is silent, so its other controls do nothing;
        // Drift scales the layers' Motion, so it needs a heard layer that moves.
        bool anyLayerMoves = false;
        for (int i = 0; i < 4; ++i)
        {
            const auto prefix = "layer" + juce::String (i + 1);
            const bool heard = value (prefix + "Level") > 0.0005f;
            auto& controls = layers[(size_t) i];
            pui::setActive (controls.morph, heard);
            pui::setActive (controls.detune, heard);
            pui::setActive (controls.motion, heard);
            pui::setActive (controls.octave, heard);
            anyLayerMoves = anyLayerMoves || (heard && std::abs (value (prefix + "Motion")) > 0.0005f);
        }
        pui::setActive (*globals["drift"].slider, anyLayerMoves);
    }

    void styleChoice (juce::ComboBox& box)
    {
        box.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff121421));
        box.setColour (juce::ComboBox::textColourId, juce::Colour (0xffEDEBFA));
        box.setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff434763));
    }

    void addGlobals (std::initializer_list<std::pair<const char*, const char*>> list, juce::LookAndFeel& look)
    {
        for (const auto& item : list)
        {
            GlobalKnob knob;
            knob.label = item.second;
            knob.slider = std::make_unique<juce::Slider>();
            setupKnob (*knob.slider, item.first, knob.attachment, look);
            globals.emplace (item.first, std::move (knob));
        }
    }

    void layoutLayer (LayerControls& controls, juce::Rectangle<int> area)
    {
        auto first = area.removeFromTop (146);
        auto second = area.removeFromTop (146);
        layoutPair (controls.morph, controls.level, first);
        layoutPair (controls.detune, controls.motion, second);
        controls.octave.setBounds (area.reduced (20, 9).withHeight (36));
    }

    static void layoutPair (juce::Component& first, juce::Component& second, juce::Rectangle<int> area)
    {
        const int half = area.getWidth() / 2;
        first.setBounds (area.removeFromLeft (half).reduced (3, 14));
        second.setBounds (area.reduced (3, 14));
    }

    void layoutGlobals (juce::Rectangle<int> area, std::initializer_list<const char*> ids)
    {
        const int widthPerControl = area.getWidth() / (int) ids.size();
        for (const auto* id : ids)
        {
            auto cell = area.removeFromLeft (widthPerControl);
            auto& knob = globals[id];
            knob.labelBounds = cell.removeFromTop (24);
            knob.slider->setBounds (cell.reduced (2, 0));
        }
    }

    static void label (juce::Graphics& g, const juce::Slider& slider, const juce::String& text)
    {
        const auto bounds = slider.getBounds();
        g.setColour (juce::Colour (0xff9295B5));
        // In the gap above the dial, clear of its arc.
        g.setFont (juce::FontOptions (10).withStyle ("Bold"));
        g.drawText (text, bounds.getX(), bounds.getY() - 14, bounds.getWidth(), 13, juce::Justification::centred);
    }

    static void drawCard (juce::Graphics& g, juce::Rectangle<int> bounds,
                          const juce::String& title, juce::Colour colour)
    {
        auto r = bounds.toFloat();
        g.setColour (juce::Colours::black.withAlpha (.35f));
        g.fillRoundedRectangle (r.translated (0, 2), 9);
        g.setGradientFill ({ juce::Colour (0xff202238), r.getX(), r.getY(),
                             juce::Colour (0xff11131F), r.getX(), r.getBottom(), false });
        g.fillRoundedRectangle (r, 9);
        g.setColour (juce::Colour (0xff434763));
        g.drawRoundedRectangle (r.reduced (.5f), 9, 1);
        g.setColour (colour.withAlpha (.9f));
        g.fillRoundedRectangle (r.getX() + 1, r.getY() + 1, r.getWidth() - 2, 3, 2);
        g.setFont (juce::FontOptions (10).withStyle ("Bold"));
        g.drawText (title, bounds.getX() + 10, bounds.getY() + 7, bounds.getWidth() - 20, 14,
                    juce::Justification::centredLeft);
    }

    // ── The garden ───────────────────────────────────────────────────────
    // Everything in it is read from the processor. One bubble for each of
    // the twelve voices that is sounding, named by its note and sized by its
    // envelope; the level of each of the four layers; the output waveform;
    // and three read-outs named for what they are. Nothing moves unless the
    // sound does.
    void drawGarden (juce::Graphics& g)
    {
        const auto well = gardenBounds.reduced (12, 27);
        const auto r = well.toFloat();
        g.setColour (juce::Colour (0xff090B15));
        g.fillRoundedRectangle (r, 7);
        g.setColour (juce::Colour (0xff292D47));
        g.drawRoundedRectangle (r, 7, 1);

        g.saveState();
        g.reduceClipRegion (well);
        const juce::Colour faint (0xff9295B5), film (0xffE6E1FF);
        const juce::Font small (juce::FontOptions (10.0f));
        const juce::Font smallBold (juce::FontOptions (10.0f).withStyle ("Bold"));
        const auto toDb = [] (float gain) { return juce::Decibels::gainToDecibels (gain, -100.0f); };

        auto inner = well.reduced (8, 6);
        auto readRow = inner.removeFromBottom (14);
        inner.removeFromBottom (4);
        auto scopeArea = inner.removeFromBottom (46);
        inner.removeFromBottom (6);
        auto layerArea = inner.removeFromRight (128);
        inner.removeFromRight (10);
        auto voiceArea = inner;

        // ── Voices ───────────────────────────────────────────────────────
        {
            auto keyRow = voiceArea.removeFromTop (14);
            pui::legendKey (g, keyRow, film, "Held voice");
            pui::legendKey (g, keyRow, film.withAlpha (.4f), "Fading out");
            g.setColour (faint);
            g.setFont (small);
            g.drawText ("bubble size = its level now", keyRow, juce::Justification::centredLeft);

            const int columns = 6, rows = SoapBubblesProcessor::numVoices / columns;
            const float cellW = (float) voiceArea.getWidth() / (float) columns;
            const float cellH = (float) voiceArea.getHeight() / (float) rows;
            const float largest = juce::jmin (cellW, cellH) * .5f - 3.0f;
            for (int index = 0; index < SoapBubblesProcessor::numVoices; ++index)
            {
                const float cx = (float) voiceArea.getX() + cellW * ((float) (index % columns) + .5f);
                const float cy = (float) voiceArea.getY() + cellH * ((float) (index / columns) + .5f);
                const int note = bubbles.uiVoiceNote[(size_t) index].load (std::memory_order_relaxed) - 1;
                if (note < 0)
                {
                    // An idle voice: just its place.
                    g.setColour (faint.withAlpha (.22f));
                    g.drawEllipse (cx - 4.0f, cy - 4.0f, 8.0f, 8.0f, 1.0f);
                    continue;
                }
                const bool held = bubbles.uiVoiceHeld[(size_t) index].load (std::memory_order_relaxed) != 0;
                const float envelope = juce::jlimit (0.0f, 1.0f,
                    bubbles.uiVoiceEnvelope[(size_t) index].load (std::memory_order_relaxed));
                // Never smaller than its note name.
                const float radius = juce::jmin (largest, 13.0f + envelope * (largest - 13.0f));
                const juce::Rectangle<float> bubble (cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);
                juce::ColourGradient fill (film.withAlpha (.10f + envelope * .26f),
                                           cx - radius * .35f, cy - radius * .4f,
                                           juce::Colour (0xff784BFF).withAlpha (.05f),
                                           cx + radius, cy + radius, true);
                fill.addColour (.52, juce::Colour (0xff5DE9C6).withAlpha (.06f + envelope * .16f));
                fill.addColour (.78, juce::Colour (0xffFF86B8).withAlpha (.05f + envelope * .10f));
                g.setGradientFill (fill);
                g.fillEllipse (bubble);
                if (held)
                {
                    g.setColour (film.withAlpha (.55f + envelope * .40f));
                    g.drawEllipse (bubble, 1.4f);
                }
                else
                {
                    juce::Path ring, dashed;
                    ring.addEllipse (bubble);
                    const float dashes[] { 4.0f, 3.0f };
                    juce::PathStrokeType (1.2f).createDashedStroke (dashed, ring, dashes, 2);
                    g.setColour (film.withAlpha (.45f));
                    g.fillPath (dashed);
                }
                g.setColour (film.withAlpha (held ? .95f : .65f));
                g.setFont (smallBold);
                g.drawText (juce::MidiMessage::getMidiNoteName (note, true, true, 3),
                            juce::Rectangle<float> (cx - cellW * .5f, cy - 7.0f, cellW, 14.0f),
                            juce::Justification::centred);
            }
        }

        // ── The four layers ──────────────────────────────────────────────
        {
            g.setColour (faint);
            g.setFont (smallBold);
            g.drawText ("LAYER LEVELS, dB", layerArea.removeFromTop (14), juce::Justification::centredLeft);
            auto numbers = layerArea.removeFromBottom (14);
            layerArea.removeFromBottom (2);
            auto scale = layerArea.removeFromLeft (26);
            numbers.removeFromLeft (26);
            const auto bars = layerArea.toFloat();
            const auto yOf = [&bars] (float db)
            {
                return bars.getY() + (0.0f - juce::jlimit (-48.0f, 0.0f, db)) / 48.0f * bars.getHeight();
            };
            g.setFont (small);
            for (int db = 0; db >= -48; db -= 24)
            {
                const float y = juce::jlimit (bars.getY(), bars.getBottom() - 1.0f, yOf ((float) db));
                g.setColour (juce::Colour (0xff292D47));
                g.fillRect (bars.getX(), y, bars.getWidth(), 1.0f);
                g.setColour (faint);
                g.drawText (juce::String (db), scale.getX(),
                            juce::jlimit (scale.getY(), scale.getBottom() - 12, (int) y - 6),
                            scale.getWidth() - 4, 12, juce::Justification::centredRight);
            }
            const float slot = bars.getWidth() / 4.0f;
            for (int layer = 0; layer < 4; ++layer)
            {
                const float x = bars.getX() + slot * (float) layer + 3.0f;
                const float level = shownLayer[(size_t) layer];
                if (level > .004f)                                   // above -48 dB
                {
                    const float top = yOf (toDb (level));
                    g.setColour (colours[(size_t) layer]);
                    g.fillRoundedRectangle (x, top, slot - 6.0f, bars.getBottom() - top, 2.0f);
                }
                g.setColour (colours[(size_t) layer]);
                g.setFont (smallBold);
                g.drawText (juce::String (layer + 1), (int) x, numbers.getY(), (int) (slot - 6.0f), numbers.getHeight(),
                            juce::Justification::centred);
            }
        }

        // ── Output waveform ──────────────────────────────────────────────
        {
            const double rate = juce::jmax (8000.0, bubbles.getSampleRate());
            const int shownMs = juce::roundToInt (SoapBubblesProcessor::scopeSize * 8.0 / rate * 1000.0);
            auto caption = scopeArea.removeFromTop (13);
            g.setColour (faint);
            g.setFont (smallBold);
            g.drawText ("OUTPUT WAVEFORM, LAST " + juce::String (shownMs) + " ms", caption, juce::Justification::centredLeft);
            g.setFont (small);
            g.drawText ("top and bottom = -12 dB", caption, juce::Justification::centredRight);

            const auto box = scopeArea.toFloat();
            g.setColour (juce::Colour (0xff0D101D));
            g.fillRoundedRectangle (box, 3.0f);
            g.setColour (juce::Colour (0xff292D47));
            g.drawRoundedRectangle (box, 3.0f, 1.0f);
            g.fillRect (box.getX(), box.getCentreY(), box.getWidth(), 1.0f);

            g.saveState();
            g.reduceClipRegion (scopeArea.reduced (1));
            juce::Path scope;
            const int write = bubbles.uiScopeWrite.load();
            const float half = box.getHeight() * .5f - 1.0f;
            for (int i = 0; i < SoapBubblesProcessor::scopeSize; ++i)
            {
                const int index = (write + i) % SoapBubblesProcessor::scopeSize;
                const float x = box.getX() + box.getWidth() * (float) i / (SoapBubblesProcessor::scopeSize - 1);
                const float y = box.getCentreY()
                              - juce::jlimit (-1.0f, 1.0f, bubbles.uiScope[(size_t) index].load() * 4.0f) * half;
                if (i == 0) scope.startNewSubPath (x, y); else scope.lineTo (x, y);
            }
            g.setColour (juce::Colour (0xff8FE8FF).withAlpha (.85f));
            g.strokePath (scope, juce::PathStrokeType (1.2f));
            g.restoreState();
        }

        // ── Read-outs, named for what they are ───────────────────────────
        {
            const int voicesNow = bubbles.uiActiveVoices.load();
            const int sync = (int) state.getRawParameterValue ("motionSync")->load();
            static constexpr const char* divisions[] { "", "2 bars", "1 bar", "1/2", "1/4" };
            const juce::String speed = sync == 0
                ? juce::String (state.getRawParameterValue ("motionRate")->load(), 2) + " Hz"
                : juce::String (divisions[juce::jlimit (1, 4, sync)]);
            // The motion LFO turns whether or not anything plays; its place
            // in the cycle is only worth showing while it has a voice to move.
            const juce::String motion = voicesNow > 0
                ? "MOTION LFO " + juce::String (juce::roundToInt (bubbles.uiMotion.load() * 100.0f)) + "% (" + speed + ")"
                : "MOTION LFO " + speed;
            const auto level = [&toDb] (float gain)
            {
                return gain > .001f ? juce::String (toDb (gain), 1) + " dB" : juce::String ("silent");
            };
            g.setFont (small);
            g.setColour (faint);
            auto row = readRow;
            g.drawText (motion, row.removeFromLeft (190), juce::Justification::centredLeft);
            g.drawText ("OUTPUT " + level (shownOut), row.removeFromLeft (140), juce::Justification::centredLeft);
            g.drawText ("REVERB PART OF OUTPUT " + level (shownWet), row, juce::Justification::centredRight);
        }
        g.restoreState();
    }

    SoapBubblesProcessor& bubbles; juce::TooltipWindow tooltipWindow { this, 600 };
    juce::AudioProcessorValueTreeState& state;
    std::array<juce::Colour, 4> colours;
    std::array<pui::ArcKnobLNF, 4> layerLooks;
    pui::ArcKnobLNF globalLook, warmLook, roseLook;
    std::array<LayerControls, 4> layers;
    std::map<juce::String, GlobalKnob> globals;
    juce::ComboBox motionSync;
    std::unique_ptr<ComboAttachment> motionSyncAttachment;
    std::array<juce::Rectangle<int>, 4> layerBounds;
    juce::Rectangle<int> gardenBounds, globalBounds;
    // What the garden's meters show: the processor's peaks, falling back gently.
    std::array<float, 4> shownLayer {};
    float shownOut = 0, shownWet = 0;
    int shownVoices = -1;
};
}
