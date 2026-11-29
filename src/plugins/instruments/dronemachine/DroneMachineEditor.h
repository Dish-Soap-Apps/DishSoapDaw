#pragma once

#include "DroneMachine.h"
#include "core/PluginUI.h"

#include <array>
#include <map>
#include <memory>

namespace dishsoap
{
class DroneMachineEditor final : public juce::AudioProcessorEditor,
                                 private juce::Timer
{
public:
    explicit DroneMachineEditor (DroneMachineProcessor& processorToUse)
        : AudioProcessorEditor (processorToUse), drone (processorToUse), state (processorToUse.getState())
    {
        setTitle ("Dish Soap Drone Machine");
        setDescription ("Four-engine drone laboratory with MIDI anchoring, play-with-notes or free-running modes, and emergency silence.");
        colours = { juce::Colour (0xff82C7A5), juce::Colour (0xffD7B96F),
                    juce::Colour (0xff83A8C9), juce::Colour (0xffC98778) };
        for (int i = 0; i < 4; ++i)
        {
            engineLooks[(size_t) i].arc = colours[(size_t) i];
            const auto prefix = "engine" + juce::String (i + 1);
            auto& controls = engines[(size_t) i];
            controls.latch.setButtonText ("ENGINE ON");
            controls.latch.setTooltip ("Engine on: switches this engine's sound on or off. Off, it is silent "
                                       "but still feeds the next engine's cross feed");
            controls.latch.setColour (juce::ToggleButton::textColourId, paper);
            addAndMakeVisible (controls.latch);
            controls.latchAttachment = std::make_unique<ButtonAttachment> (state, prefix + "On", controls.latch);
            controls.texture.addItemList ({ "SINE", "TRIANGLE", "SAW", "PULSE", "FORMANT", "PITCHED DUST" }, 1);
            controls.ratio.addItemList ({ "x 1/5", "x 1/4", "x 1/3", "x 1/2", "x 2/3",
                                          "x 1", "x 3/2", "x 2", "x 3", "x 4" }, 1);
            controls.texture.setTooltip ("Wave: the sound this engine makes. Formant is a sung vowel; "
                                         "pitched dust is a tuned crackle");
            controls.ratio.setTooltip ("Motion speed: this engine's motion cycle runs at this multiple of Motion Rate. "
                                       "Engines at different speeds drift in and out of step");
            styleChoice (controls.texture);
            styleChoice (controls.ratio);
            addAndMakeVisible (controls.texture);
            addAndMakeVisible (controls.ratio);
            controls.textureAttachment = std::make_unique<ComboAttachment> (state, prefix + "Texture", controls.texture);
            controls.ratioAttachment = std::make_unique<ComboAttachment> (state, prefix + "Ratio", controls.ratio);
            setupKnob (controls.tune, prefix + "Tune", controls.tuneAttachment, engineLooks[(size_t) i]);
            setupKnob (controls.fine, prefix + "Fine", controls.fineAttachment, engineLooks[(size_t) i]);
            setupKnob (controls.level, prefix + "Level", controls.levelAttachment, engineLooks[(size_t) i]);
            setupKnob (controls.motion, prefix + "Motion", controls.motionAttachment, engineLooks[(size_t) i]);
            setupKnob (controls.cross, prefix + "Cross", controls.crossAttachment, engineLooks[(size_t) i]);
        }

        mintLook.arc = juce::Colour (0xff82C7A5);
        amberLook.arc = juce::Colour (0xffD7B96F);
        redLook.arc = juce::Colour (0xffC95D4E);
        addGlobals ({ { "baseNote", "BASE NOTE" }, { "anchorGlide", "GLIDE" },
                      { "motionRate", "MOTION RATE" }, { "motionDepth", "MOTION DEPTH" },
                      { "crossFeedback", "CROSS FEEDBACK" } }, mintLook);
        addGlobals ({ { "colour", "FILTER FREQUENCY" }, { "resonance", "FILTER RESONANCE" },
                      { "drive", "VALVE DRIVE" }, { "orbit", "PAN MOVEMENT" },
                      { "space", "REVERB MIX" } }, amberLook);
        addGlobals ({ { "diffusion", "REVERB DECAY" }, { "output", "OUTPUT" } }, redLook);
        showUnits();
        const auto tip = [this] (const char* id, const char* text) { globals.at (id).slider->setTooltip (text); };
        tip ("baseNote", "Base note: the drone's note before any MIDI note moves it");
        tip ("anchorGlide", "Glide: how long the drone takes to slide to a new note");
        tip ("motionRate", "Motion rate: how fast the engines' motion cycles turn");
        tip ("motionDepth", "Motion depth: how far the motion bends each engine's pitch");
        tip ("crossFeedback", "Cross feedback: how strongly each engine feeds into the next, for a thicker, rougher drone");
        tip ("colour", "Filter frequency: where the resonant filter on the whole drone sits");
        tip ("resonance", "Filter resonance: how sharply the filter rings at its frequency");
        tip ("drive", "Valve drive: warm saturation on the whole drone");
        tip ("orbit", "Pan movement: how far each engine swings between left and right with its motion");
        tip ("space", "Reverb mix: how much reverb is heard");
        tip ("diffusion", "Reverb decay: how long and dense the reverb tail is. Applies when Reverb Mix is above zero");

        anchorMode.addItemList ({ "LAST NOTE", "LOWEST NOTE", "HIGHEST NOTE" }, 1);
        scale.addItemList ({ "FREE", "CHROMATIC", "MAJOR", "MINOR", "PENTATONIC", "FIFTHS" }, 1);
        motionSync.addItemList ({ "FREE", "SONG TEMPO" }, 1);
        anchorMode.setTooltip ("Note priority: which held note the drone follows when you hold more than one");
        scale.setTooltip ("Scale: the engines' intervals snap to this scale; Free leaves them exactly where they are set");
        playMode.addItemList ({ "PLAY WITH NOTES", "PLAY ALWAYS" }, 1);
        playMode.setTooltip ("Play with notes: silent until a MIDI note arrives, sustains while notes "
                             "or the sustain pedal are held, then fades out. Play always: the "
                             "free-running drone, which keeps sounding until muted.");
        for (auto* box : { &anchorMode, &scale, &motionSync, &playMode })
        {
            styleChoice (*box);
            addAndMakeVisible (*box);
        }
        anchorModeAttachment = std::make_unique<ComboAttachment> (state, "anchorMode", anchorMode);
        scaleAttachment = std::make_unique<ComboAttachment> (state, "scale", scale);
        motionSyncAttachment = std::make_unique<ComboAttachment> (state, "motionSync", motionSync);
        playModeAttachment = std::make_unique<ComboAttachment> (state, "playMode", playMode);

        anchorHold.setButtonText ("HOLD LAST NOTE");
        anchorHold.setTooltip ("Hold last note: after you let go, the drone stays on the last note you played "
                               "instead of going back to Base Note");
        anchorHold.setColour (juce::ToggleButton::textColourId, paper);
        addAndMakeVisible (anchorHold);
        anchorHoldAttachment = std::make_unique<ButtonAttachment> (state, "anchorHold", anchorHold);

        emergency.setButtonText ("EMERGENCY\nSILENCE");
        emergency.setTooltip ("Mutes the drone and clears its feedback. Click again to resume.");
        motionSync.setTooltip ("Motion clock: Song Tempo ties the motion speed to the song's tempo (it does not start or stop the drone). In Play always mode the drone continues when the host stops; use Emergency Silence to mute it.");
        emergency.setClickingTogglesState (true);
        emergency.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff702C25));
        emergency.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffD44838));
        emergency.setColour (juce::TextButton::textColourOffId, juce::Colour (0xffFFE0C8));
        emergency.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
        addAndMakeVisible (emergency);
        emergencyAttachment = std::make_unique<ButtonAttachment> (state, "silence", emergency);

        updateControlStates();
        setResizable (false, false);
        setSize (1220, 834);
        startTimerHz (30);
    }

    ~DroneMachineEditor() override
    {
        stopTimer();
        for (auto& controls : engines)
            for (auto* slider : { &controls.tune, &controls.fine, &controls.level, &controls.motion, &controls.cross })
                slider->setLookAndFeel (nullptr);
        for (auto& [id, knob] : globals)
        {
            juce::ignoreUnused (id);
            knob.slider->setLookAndFeel (nullptr);
        }
    }

    void timerCallback() override
    {
        animation += .024f;
        updateControlStates();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto full = getLocalBounds().toFloat();
        g.setGradientFill ({ caseTop, full.getX(), full.getY(), caseBottom, full.getX(), full.getBottom(), false });
        g.fillRect (full);
        g.setColour (juce::Colours::black.withAlpha (.08f));
        for (int y = 6; y < getHeight(); y += 8)
            g.drawHorizontalLine (y, 0, (float) getWidth());

        g.setColour (paper);
        g.setFont (juce::FontOptions (21).withStyle ("Bold"));
        g.drawText ("DRONE MACHINE", 20, 5, 250, 29, juce::Justification::centredLeft);
        g.setColour (muted);
        g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
        g.drawText (drone.getState().getRawParameterValue ("playMode")->load() > .5f
                        ? "DM-4  /  PLAY ALWAYS: HOST STOP DOES NOT MUTE  /  USE EMERGENCY SILENCE"
                        : "DM-4  /  PLAYS WHILE NOTES ARE HELD  /  FADES OUT AFTER RELEASE",
                    21, 31, 590, 12, juce::Justification::centredLeft);
        g.setColour (colours[0]);
        g.drawText ("DRONE NOTE  " + juce::MidiMessage::getMidiNoteName (drone.uiAnchorNote.load(), true, true, 3),
                    getWidth() - 190, 18, 165, 14, juce::Justification::centredRight);

        static constexpr const char* titles[] { "ENGINE 1", "ENGINE 2", "ENGINE 3", "ENGINE 4" };
        for (int i = 0; i < 4; ++i)
        {
            drawCard (g, engineBounds[(size_t) i], titles[i], colours[(size_t) i]);
            drawOrbit (g, i);
            labelKnob (g, engines[(size_t) i].tune, "INTERVAL");
            labelKnob (g, engines[(size_t) i].fine, "FINE TUNE");
            labelKnob (g, engines[(size_t) i].level, "LEVEL");
            labelKnob (g, engines[(size_t) i].motion, "MOTION");
            labelKnob (g, engines[(size_t) i].cross, "CROSS FEED");
            const auto& controls = engines[(size_t) i];
            g.setColour (muted);
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText ("WAVE", controls.texture.getBounds().withHeight (13).translated (0, -14).withTrimmedLeft (2),
                        juce::Justification::bottomLeft);
            g.drawText ("MOTION SPEED", controls.ratio.getBounds().withHeight (13).translated (0, -14).withTrimmedLeft (2),
                        juce::Justification::bottomLeft);
        }
        drawCard (g, scopeBounds, "OUTPUT", colours[0]);
        drawScope (g);
        drawCard (g, masterBounds, "PLAYING, MOTION, TONE AND REVERB", colours[1]);
        for (const auto& [id, knob] : globals)
        {
            juce::ignoreUnused (id);
            g.setColour (muted);
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (knob.label, knob.labelBounds, juce::Justification::centred);
        }
        for (const auto* box : { &anchorMode, &scale, &motionSync, &playMode })
        {
            g.setColour (muted);
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            const auto b = box->getBounds();
            g.drawText (box == &anchorMode ? "NOTE PRIORITY" : box == &scale ? "SCALE"
                        : box == &playMode ? "PLAY" : "MOTION CLOCK",
                        b.getX(), b.getY() - 13, b.getWidth(), 11, juce::Justification::centred);
        }
    }

    void resized() override
    {
        auto body = getLocalBounds();
        body.removeFromTop (50);
        body.reduce (12, 8);
        auto engineRow = body.removeFromTop (446);
        const int engineWidth = (engineRow.getWidth() - 30) / 4;
        for (int i = 0; i < 4; ++i)
        {
            engineBounds[(size_t) i] = engineRow.removeFromLeft (i == 3 ? engineRow.getWidth() : engineWidth);
            if (i < 3)
                engineRow.removeFromLeft (10);
            layoutEngine (i, engineBounds[(size_t) i].reduced (10, 27));
        }
        body.removeFromTop (10);
        scopeBounds = body.removeFromLeft (420);
        body.removeFromLeft (10);
        masterBounds = body;
        emergency.setBounds (scopeBelow().removeFromRight (145).withSizeKeepingCentre (139, 58));

        auto master = masterBounds.reduced (10, 27);
        auto strip = master.removeFromTop (64);
        anchorMode.setBounds (strip.removeFromLeft (130).reduced (3, 14));
        scale.setBounds (strip.removeFromLeft (135).reduced (3, 14));
        motionSync.setBounds (strip.removeFromLeft (120).reduced (3, 14));
        anchorHold.setBounds (strip.removeFromLeft (175).reduced (4, 14));
        playMode.setBounds (strip.removeFromLeft (150).reduced (3, 14));
        master.removeFromTop (3);
        auto row1 = master.removeFromTop (91);
        layoutGlobals (row1, { "baseNote", "anchorGlide", "motionRate", "motionDepth", "crossFeedback", "colour" });
        master.removeFromTop (9);                 // so a read-out does not sit on the next row's name
        layoutGlobals (master, { "resonance", "drive", "orbit", "space", "diffusion", "output" });
    }

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    struct EngineControls
    {
        juce::ToggleButton latch;
        juce::ComboBox texture, ratio;
        juce::Slider tune, fine, level, motion, cross;
        std::unique_ptr<ButtonAttachment> latchAttachment;
        std::unique_ptr<ComboAttachment> textureAttachment, ratioAttachment;
        std::unique_ptr<SliderAttachment> tuneAttachment, fineAttachment, levelAttachment, motionAttachment, crossAttachment;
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
        // Wide enough for a value with its unit ("-12.00 st", "12.0 kHz");
        // the slider keeps it inside its own cell.
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 84, 14);
        slider.setColour (juce::Slider::textBoxTextColourId, paper);
        slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        slider.setLookAndFeel (&look);
        addAndMakeVisible (slider);
        attachment = std::make_unique<SliderAttachment> (state, id, slider);
    }

    // Every read-out says what its number is. Called once the attachments
    // exist: they install their own text functions.
    void showUnits()
    {
        for (auto& controls : engines)
        {
            pui::showUnit (controls.tune, " st");       // semitones above the anchor
            pui::showUnit (controls.fine, " ct");       // cents
            pui::showAsPercent (controls.level);
            pui::showAsPercent (controls.motion);       // -100% to 100%: the sign is the direction
            pui::showAsPercent (controls.cross);
            controls.level.setTooltip ("This engine's level in the mix. Applies while the engine is latched on.");
        }
        pui::showAsNote (*globals.at ("baseNote").slider);
        pui::showUnit (*globals.at ("anchorGlide").slider, " s");
        pui::showAsFrequency (*globals.at ("colour").slider);
        pui::showUnit (*globals.at ("output").slider, " dB");
        for (const auto* id : { "motionDepth", "crossFeedback", "resonance", "drive",
                                "orbit", "space", "diffusion" })
            pui::showAsPercent (*globals.at (id).slider);
    }

    // What depends on a switch, kept up to date from the timer.
    void updateControlStates()
    {
        // An engine that is not latched is mixed at zero whatever its Level
        // says (it still feeds the next engine's cross feed, so its other
        // controls stay live).
        for (auto& controls : engines)
            pui::setActive (controls.level, controls.latch.getToggleState());

        // Motion Rate is in Hz on the free clock, and in cycles per beat of
        // the host's tempo on the host clock.
        const int clock = motionSync.getSelectedItemIndex() == 1 ? 1 : 0;
        if (clock != motionRateClock)
        {
            motionRateClock = clock;
            pui::showUnit (*globals.at ("motionRate").slider, clock == 1 ? " /beat" : " Hz");
        }
    }

    void styleChoice (juce::ComboBox& box)
    {
        box.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff171714));
        box.setColour (juce::ComboBox::textColourId, paper);
        box.setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff625E50));
    }

    void addGlobals (std::initializer_list<std::pair<const char*, const char*>> items, juce::LookAndFeel& look)
    {
        for (const auto& item : items)
        {
            GlobalKnob knob;
            knob.label = item.second;
            knob.slider = std::make_unique<juce::Slider>();
            setupKnob (*knob.slider, item.first, knob.attachment, look);
            globals.emplace (item.first, std::move (knob));
        }
    }

    void layoutEngine (int index, juce::Rectangle<int> area)
    {
        auto& controls = engines[(size_t) index];
        orbitBounds[(size_t) index] = area.removeFromTop (76);
        controls.latch.setBounds (area.removeFromTop (36));
        area.removeFromTop (13);                 // the captions over the two drop-downs
        auto boxes = area.removeFromTop (40);
        controls.texture.setBounds (boxes.removeFromLeft (boxes.getWidth() * 3 / 5).reduced (2, 2));
        controls.ratio.setBounds (boxes.reduced (2, 2));
        area.removeFromTop (4);
        auto row1 = area.removeFromTop (119);
        layoutPair (controls.tune, controls.fine, row1);
        auto row2 = area;
        const int third = row2.getWidth() / 3;
        controls.level.setBounds (row2.removeFromLeft (third).reduced (2, 11));
        controls.motion.setBounds (row2.removeFromLeft (third).reduced (2, 11));
        controls.cross.setBounds (row2.reduced (2, 11));
    }

    static void layoutPair (juce::Component& first, juce::Component& second, juce::Rectangle<int> area)
    {
        first.setBounds (area.removeFromLeft (area.getWidth() / 2).reduced (4, 10));
        second.setBounds (area.reduced (4, 10));
    }

    void layoutGlobals (juce::Rectangle<int> area, std::initializer_list<const char*> ids)
    {
        const int width = area.getWidth() / (int) ids.size();
        for (const auto* id : ids)
        {
            auto cell = area.removeFromLeft (width);
            auto& knob = globals[id];
            knob.labelBounds = cell.removeFromTop (11);
            knob.slider->setBounds (cell.reduced (2, 0));
        }
    }

    static void drawCard (juce::Graphics& g, juce::Rectangle<int> bounds,
                          const juce::String& title, juce::Colour accent)
    {
        const auto r = bounds.toFloat();
        g.setColour (juce::Colours::black.withAlpha (.32f));
        g.fillRoundedRectangle (r.translated (0, 2), 6);
        g.setGradientFill ({ juce::Colour (0xff39372F), r.getX(), r.getY(),
                             juce::Colour (0xff1B1B18), r.getX(), r.getBottom(), false });
        g.fillRoundedRectangle (r, 6);
        g.setColour (juce::Colour (0xff625E50));
        g.drawRoundedRectangle (r.reduced (.5f), 6, 1);
        g.setColour (accent);
        g.fillRect (r.getX() + 1.0f, r.getY() + 1.0f, r.getWidth() - 2.0f, 3.0f);
        g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
        g.drawText (title, bounds.getX() + 10, bounds.getY() + 8, bounds.getWidth() - 20, 12,
                    juce::Justification::centredLeft);
    }

    // An engine's motion cycle as a clock: the satellite goes round once per
    // cycle (from the top, clockwise) and grows with the engine's level.
    void drawOrbit (juce::Graphics& g, int index)
    {
        const auto box = orbitBounds[(size_t) index];
        const auto r = box.toFloat();
        const auto centre = r.getCentre();
        const float energy = juce::jlimit (0.0f, 1.0f, drone.uiEngineEnergy[(size_t) index].load());
        const float phase = drone.uiOrbit[(size_t) index].load() * juce::MathConstants<float>::twoPi;
        const float radius = juce::jmin (r.getWidth(), r.getHeight()) * .34f;
        g.setColour (juce::Colour (0xff11120F));
        g.fillEllipse (centre.x - radius, centre.y - radius, radius * 2, radius * 2);
        g.setColour (colours[(size_t) index].withAlpha (.26f));
        for (int ring = 1; ring <= 3; ++ring)
        {
            const float fraction = (float) ring / 3.0f;
            g.drawEllipse (centre.x - radius * fraction, centre.y - radius * fraction,
                           radius * 2.0f * fraction, radius * 2.0f * fraction, 1);
        }
        const auto satellite = centre + juce::Point<float> (std::sin (phase), -std::cos (phase)) * radius * .8f;
        g.setColour (colours[(size_t) index].withAlpha (.35f + energy * .65f));
        g.fillEllipse (satellite.x - 4 - energy * 4, satellite.y - 4 - energy * 4,
                       8 + energy * 8, 8 + energy * 8);
        g.setColour (paper.withAlpha (.7f));
        g.fillEllipse (centre.x - 2, centre.y - 2, 4, 4);

        // The names sit beside the dial, clear of the centre dot.
        const int gap = (int) radius + 10;
        g.setColour (muted);
        g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
        g.drawText ("MOTION CYCLE", box.getX(), box.getCentreY() - 7,
                    box.getCentreX() - gap - box.getX(), 14, juce::Justification::centredRight);
        g.setFont (juce::FontOptions (10.0f));
        g.drawText ("dot size = level", box.getCentreX() + gap, box.getCentreY() - 7,
                    box.getRight() - (box.getCentreX() + gap), 14, juce::Justification::centredLeft);
    }

    // The left output's waveform, oldest on the left. The screen is full
    // scale high (+1 at the top, -1 at the bottom) and the trace is clipped
    // to it, so it can never run over the heading or the read-out below.
    // The screen, and the strip under it for its key, the level and the
    // silence button: the card's heading takes 27 px, its other edges 12.
    juce::Rectangle<int> scopeInner() const { return scopeBounds.reduced (12).withTrimmedTop (15); }
    juce::Rectangle<int> scopeBelow() const { return scopeInner().removeFromBottom (80); }

    void drawScope (juce::Graphics& g)
    {
        auto r = scopeInner();
        auto below = r.removeFromBottom (80);
        r.removeFromBottom (6);
        const auto screen = r.toFloat();
        g.setColour (juce::Colour (0xff07110C));
        g.fillRoundedRectangle (screen, 18);
        g.setColour (juce::Colour (0xff486C55));
        g.drawRoundedRectangle (screen.reduced (.5f), 18, 2);

        g.saveState();
        juce::Path glass;
        glass.addRoundedRectangle (screen.reduced (2.0f), 16.0f);
        g.reduceClipRegion (glass);
        g.setColour (colours[0].withAlpha (.09f));
        for (int x = r.getX() + 20; x < r.getRight(); x += 28)
            g.drawVerticalLine (x, (float) r.getY(), (float) r.getBottom());
        for (int y = r.getY() + 20; y < r.getBottom(); y += 24)
            g.drawHorizontalLine (y, (float) r.getX(), (float) r.getRight());
        g.setColour (colours[0].withAlpha (.28f));
        g.drawHorizontalLine (r.getCentreY(), (float) r.getX(), (float) r.getRight());

        constexpr float reach = .46f;       // full scale stops just inside the screen
        juce::Path path;
        const auto write = (unsigned int) drone.uiScopeWrite.load();
        for (int i = 0; i < DroneMachineProcessor::scopeSize; ++i)
        {
            const auto sample = (size_t) ((write + (unsigned int) i) % (unsigned int) DroneMachineProcessor::scopeSize);
            const float x = (float) r.getX() + (float) r.getWidth() * (float) i
                          / (float) (DroneMachineProcessor::scopeSize - 1);
            const float y = (float) r.getCentreY()
                          - juce::jlimit (-1.0f, 1.0f, drone.uiScope[sample].load()) * (float) r.getHeight() * reach;
            if (i == 0) path.startNewSubPath (x, y); else path.lineTo (x, y);
        }
        g.setColour (colours[0].withAlpha (.65f + drone.uiMasterEnergy.load() * .35f));
        g.strokePath (path, juce::PathStrokeType (1.6f));

        // The scale, inside the screen's left edge.
        g.setColour (muted);
        g.setFont (juce::FontOptions (10.0f));
        const int top = r.getCentreY() - (int) ((float) r.getHeight() * reach);
        const int bottom = r.getCentreY() + (int) ((float) r.getHeight() * reach);
        g.drawText ("+1.0", r.getX() + 12, top + 2, 40, 12, juce::Justification::centredLeft);
        g.drawText ("0", r.getX() + 12, r.getCentreY() - 13, 40, 12, juce::Justification::centredLeft);
        g.drawText ("-1.0", r.getX() + 12, bottom - 14, 40, 12, juce::Justification::centredLeft);
        g.restoreState();

        // What the screen shows, and the output's level as a meter, beside
        // the silence button.
        below.removeFromRight (155);
        below = below.withSizeKeepingCentre (below.getWidth(), 14 + 14 + 6 + 15 + 3 + 10 + 12);
        const double rate = drone.getSampleRate() > 0.0 ? drone.getSampleRate() : 48000.0;
        const int milliseconds = juce::roundToInt ((double) DroneMachineProcessor::scopeSize * 8.0 * 1000.0 / rate);
        g.setColour (muted);
        g.setFont (juce::FontOptions (10.0f));
        g.drawText ("Left output, the last " + juce::String (milliseconds) + " ms.",
                    below.removeFromTop (14), juce::Justification::centredLeft);
        g.drawText ("Top and bottom of the screen are full scale.",
                    below.removeFromTop (14), juce::Justification::centredLeft);
        below.removeFromTop (6);
        const float peakDb = juce::Decibels::gainToDecibels (drone.uiOutputPeak.load (std::memory_order_relaxed), -100.0f);
        g.setColour (paper);
        g.setFont (juce::FontOptions (11.0f).withStyle ("Bold"));
        g.drawText ("OUTPUT PEAK  " + (peakDb <= -90.0f ? juce::String ("silent")
                                                        : juce::String (peakDb, 1) + " dB"),
                    below.removeFromTop (15), juce::Justification::centredLeft);
        below.removeFromTop (3);

        // The peak on a -60 to 0 dB bar, with its scale under it.
        const auto bar = below.removeFromTop (10).toFloat();
        g.setColour (juce::Colour (0xff11120F));
        g.fillRoundedRectangle (bar, 3.0f);
        const float amount = juce::jlimit (0.0f, 1.0f, (peakDb + 60.0f) / 60.0f);
        if (amount > 0.0f)
        {
            g.setColour (peakDb > -1.0f ? juce::Colour (0xffD44838) : colours[0]);
            g.fillRoundedRectangle (bar.withWidth (juce::jmax (3.0f, bar.getWidth() * amount)), 3.0f);
        }
        g.setColour (muted);
        g.setFont (juce::FontOptions (10.0f));
        for (const int db : { -60, -48, -36, -24, -12, 0 })
        {
            const float x = bar.getX() + bar.getWidth() * (float) (db + 60) / 60.0f;
            g.setColour (juce::Colours::black.withAlpha (0.45f));
            if (db > -60 && db < 0) g.fillRect (x - 0.5f, bar.getY(), 1.0f, bar.getHeight());
            g.setColour (muted);
            const auto text = db == 0 ? juce::String ("0 dB") : juce::String (db);
            const int width = db == 0 ? 30 : 24;
            const int left = db == -60 ? (int) bar.getX() : db == 0 ? (int) bar.getRight() - width : (int) x - width / 2;
            g.drawText (text, left, below.getY(), width, 12,
                        db == -60 ? juce::Justification::centredLeft
                                  : db == 0 ? juce::Justification::centredRight : juce::Justification::centred);
        }
    }

    void labelKnob (juce::Graphics& g, const juce::Slider& slider, const juce::String& text)
    {
        const auto bounds = slider.getBounds();
        g.setColour (muted);
        g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
        // In the margin above the dial, clear of its arc.
        g.drawText (text, bounds.getX(), bounds.getY() - 12, bounds.getWidth(), 12, juce::Justification::centred);
    }

    DroneMachineProcessor& drone; juce::TooltipWindow tooltipWindow { this, 600 };
    juce::AudioProcessorValueTreeState& state;
    const juce::Colour caseTop { 0xff403D34 }, caseBottom { 0xff171815 };
    const juce::Colour paper { 0xffE5DEC7 }, muted { 0xffA39B83 };
    std::array<juce::Colour, 4> colours;
    std::array<pui::ArcKnobLNF, 4> engineLooks;
    pui::ArcKnobLNF mintLook, amberLook, redLook;
    std::array<EngineControls, 4> engines;
    std::map<juce::String, GlobalKnob> globals;
    juce::ComboBox anchorMode, scale, motionSync, playMode;
    juce::ToggleButton anchorHold;
    juce::TextButton emergency;
    std::unique_ptr<ComboAttachment> anchorModeAttachment, scaleAttachment, motionSyncAttachment,
                                     playModeAttachment;
    std::unique_ptr<ButtonAttachment> anchorHoldAttachment, emergencyAttachment;
    std::array<juce::Rectangle<int>, 4> engineBounds, orbitBounds;
    juce::Rectangle<int> scopeBounds, masterBounds;
    float animation = 0;
    int motionRateClock = -1;       // which unit Motion Rate shows: 0 Hz, 1 per beat
};
}
