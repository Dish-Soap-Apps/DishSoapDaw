#pragma once

#include "ParticleSampler.h"
#include "core/PluginUI.h"

#include <juce_gui_extra/juce_gui_extra.h>
#include <array>
#include <memory>
#include <vector>

namespace dishsoap
{
    class ParticleSamplerEditor final : public juce::AudioProcessorEditor,
                                        private juce::Timer,
                                        private juce::ChangeListener,
                                        public juce::FileDragAndDropTarget
    {
    public:
        explicit ParticleSamplerEditor (ParticleSamplerProcessor& processorToUse)
            : AudioProcessorEditor (processorToUse), particle (processorToUse)
        {
            setSize (1180, 760);
            setResizable (true, true);
            setResizeLimits (920, 650, 1500, 980);
            particle.addChangeListener (this);

            presetBox.setTooltip ("Particle Sampler's factory programs");
            for (int index = 0; index < particle.getNumPrograms(); ++index)
                presetBox.addItem (particle.getProgramName (index), index + 1);
            presetBox.setSelectedId (particle.getCurrentProgram() + 1, juce::dontSendNotification);
            presetBox.onChange = [this]
            {
                particle.setCurrentProgram (presetBox.getSelectedId() - 1);
                repaint();
            };
            addAndMakeVisible (presetBox);

            configureButton (replaceButton, "REPLACE SAMPLE");
            configureButton (layersButton, "ADD SOUNDS");
            replaceButton.setTooltip ("Choose one audio file to play on every key, in place of the current sound.");
            layersButton.setTooltip ("Choose several audio files; each is placed on the keyboard by the note "
                                     "name in its file name.");
            recordButton.setTooltip ("Record up to 20 s of the plug-in's audio input and use it as the sound.");
            configureButton (recordButton, "RECORD INPUT");
            replaceButton.onClick = [this] { chooseFiles (false); };
            layersButton.onClick = [this] { chooseFiles (true); };
            recordButton.onClick = [this]
            {
                if (particle.isRecording() || particle.hasPendingRecording()) particle.finishRecording();
                else particle.beginRecording();
                updateRecordButton();
            };

            // First row: the grains. Second row: what shapes the sound after them.
            addKnob ("grainsize", "GRAIN SIZE", violet);
            addKnob ("graindensity", "DENSITY", aqua);
            addKnob ("grainpos", "POSITION", gold);
            addKnob ("grainspray", "SPRAY", pink);
            addKnob ("grainpitch", "RANDOM PITCH", violet);
            addKnob ("grainspread", "STEREO SPREAD", aqua);
            addKnob ("lforate", "SCAN RATE", gold);
            addKnob ("cutoff", "FILTER", gold);
            addKnob ("reso", "RESONANCE", pink);
            addKnob ("att", "FADE IN", violet);
            addKnob ("rel", "TAIL", aqua);
            // A sound of your own needs tuning to the keyboard.
            addKnob ("tune", "TUNE", violet);
            addKnob ("fine", "FINE TUNE", aqua);
            addKnob ("gain", "OUTPUT", pink);

            configureToggle (freezeButton, "FREEZE", "grainfreeze");
            freezeButton.setTooltip ("Holds the grains at Position instead of moving through the sound. "
                                     "Applies while the Granular parameter is on.");
            configureToggle (reverseButton, "REVERSE", "reverse");
            // (There is no Loop switch: grains ignore it.)
            configureButton (builtInButton, "BUILT-IN SOUND");
            builtInButton.setTooltip ("Go back to this program's own sound");
            builtInButton.onClick = [this] { particle.useBuiltInSource(); repaint(); };
            updateRecordButton();
            resized();
            startTimerHz (30);
        }

        ~ParticleSamplerEditor() override
        {
            particle.removeChangeListener (this);
            for (auto& knob : knobs) knob->slider.setLookAndFeel (nullptr);
        }

        bool isInterestedInFileDrag (const juce::StringArray& files) override
        {
            for (const auto& path : files)
                if (path.endsWithIgnoreCase (".wav") || path.endsWithIgnoreCase (".aif")
                    || path.endsWithIgnoreCase (".aiff") || path.endsWithIgnoreCase (".flac"))
                    return true;
            return false;
        }

        void filesDropped (const juce::StringArray& files, int, int) override
        {
            juce::Array<juce::File> audio;
            for (const auto& path : files) audio.add (juce::File (path));
            if (audio.size() == 1) particle.loadSampleFile (audio[0]);
            else particle.addZoneFiles (audio);
        }

        void paint (juce::Graphics& graphics) override
        {
            const auto scaleX = (float) getWidth() / 1180.0f;
            const auto scaleY = (float) getHeight() / 760.0f;
            graphics.addTransform (juce::AffineTransform::scale (scaleX, scaleY));
            pui::background (graphics, { 0, 0, 1180, 760 });
            paintHeader (graphics);
            paintParticleChamber (graphics, { 28, 104, 1124, 330 });
            paintControlDeck (graphics);
        }

        void resized() override
        {
            const float sx = (float) getWidth() / 1180.0f;
            const float sy = (float) getHeight() / 760.0f;
            auto scaled = [sx, sy] (juce::Rectangle<int> r)
            {
                return juce::Rectangle<int> ((int) std::round ((float) r.getX() * sx),
                    (int) std::round ((float) r.getY() * sy),
                    (int) std::round ((float) r.getWidth() * sx),
                    (int) std::round ((float) r.getHeight() * sy));
            };
            presetBox.setBounds (scaled ({ 755, 30, 397, 36 }));
            replaceButton.setBounds (scaled ({ 42, 386, 145, 36 }));
            layersButton.setBounds (scaled ({ 197, 386, 112, 36 }));
            recordButton.setBounds (scaled ({ 319, 386, 126, 36 }));
            builtInButton.setBounds (scaled ({ 455, 386, 150, 36 }));
            freezeButton.setBounds (scaled ({ 942, 386, 82, 36 }));
            reverseButton.setBounds (scaled ({ 1032, 386, 96, 36 }));
            // Two rows of seven, each under its own heading (painted in
            // paintControlDeck): the name sits right on its dial.
            for (size_t index = 0; index < knobs.size(); ++index)
            {
                const int row = (int) index / 7;
                const int column = (int) index % 7;
                const int x = 34 + column * 160;
                const int y = knobRowTop[(size_t) row];
                // The name overlaps the top of the slider's (empty) room a
                // little, so it sits about 8 px above the drawn dial.
                knobs[index]->label.setBounds (scaled ({ x, y - 12, 122, 18 }));
                knobs[index]->slider.setBounds (scaled ({ x, y, 122, 92 }));
            }
        }

    private:
        // Where each row of dials starts, and the heading over it.
        static constexpr std::array<int, 2> knobRowTop {{ 494, 630 }};
        static constexpr std::array<int, 2> rowHeadingTop {{ 456, 594 }};

        struct Knob
        {
            juce::String id;
            juce::Slider slider;
            juce::Label label;
            pui::ArcKnobLNF look;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
        };

        void configureButton (juce::TextButton& button, const juce::String& text)
        {
            button.setButtonText (text);
            button.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff211B31));
            button.setColour (juce::TextButton::textColourOffId, juce::Colour (0xffE9DFFF));
            addAndMakeVisible (button);
        }

        void configureToggle (juce::ToggleButton& button, const juce::String& text, const char* id)
        {
            button.setButtonText (text);
            button.setColour (juce::ToggleButton::tickColourId, aqua);
            button.setColour (juce::ToggleButton::textColourId, juce::Colour (0xffD8CDEA));
            addAndMakeVisible (button);
            toggles.push_back (std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
                particle.apvts, id, button));
        }

        void addKnob (const char* id, const char* title, juce::Colour colour)
        {
            auto knob = std::make_unique<Knob>();
            knob->id = id;
            knob->look.arc = colour;
            knob->slider.setLookAndFeel (&knob->look);
            knob->slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            knob->slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 104, 20);
            knob->slider.setColour (juce::Slider::textBoxTextColourId, juce::Colour (0xffEDE5F5));
            knob->slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            const juce::String parameterId (id);
            if (parameterId == "grainsize") knob->slider.setTextValueSuffix (" ms");
            else if (parameterId == "tune") knob->slider.setTextValueSuffix (" st");
            else if (parameterId == "fine") knob->slider.setTextValueSuffix (" ct");
            else if (parameterId == "graindensity") knob->slider.setTextValueSuffix (" /s");
            else if (parameterId == "grainpitch") knob->slider.setTextValueSuffix (" st");
            else if (parameterId == "cutoff") knob->slider.setTextValueSuffix (" Hz");
            else if (parameterId == "att" || parameterId == "rel") knob->slider.setTextValueSuffix (" s");
            else if (parameterId == "lforate") knob->slider.setTextValueSuffix (" Hz");
            else if (parameterId == "gain") knob->slider.setTextValueSuffix (" dB");
            knob->label.setText (title, juce::dontSendNotification);
            knob->label.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            knob->label.setColour (juce::Label::textColourId, juce::Colour (0xffAFA1C2));
            knob->label.setJustificationType (juce::Justification::centred);
            addAndMakeVisible (knob->slider);
            knob->label.setInterceptsMouseClicks (false, false);   // clicks reach the dial under it
            addAndMakeVisible (knob->label);
            knob->attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                particle.apvts, id, knob->slider);
            // The 0 to 1 amounts read as percentages (after the attachment,
            // which installs its own text): where in the sound, how far
            // around it, how wide, how resonant.
            if (parameterId == "grainpos" || parameterId == "grainspray"
                || parameterId == "grainspread" || parameterId == "reso")
                pui::showAsPercent (knob->slider);
            const juce::String what = describe (parameterId);
            if (parameterId == "cutoff" || parameterId == "reso")
                knob->slider.setTooltip (what + " Applies while the Filter parameter is on. Every program "
                                         "turns it on; a host can switch it off.");
            else if (isGrainControl (parameterId))
                knob->slider.setTooltip (what + " Applies while the Granular parameter is on. Every program "
                                         "turns it on; a host can switch it off.");
            else
                knob->slider.setTooltip (what);
            knobs.push_back (std::move (knob));
        }

        // What a dial does, in plain words (the host's name for it in brackets
        // where it differs from the label).
        static juce::String describe (const juce::String& id)
        {
            if (id == "grainsize")    return "How long each grain lasts.";
            if (id == "graindensity") return "How many new grains start each second.";
            if (id == "grainpos")     return "Where in the sound the grains are taken from.";
            if (id == "grainspray")   return "How far around Position each grain may be taken from, at random.";
            if (id == "grainpitch")   return "Random pitch: each grain is played up to this many semitones above "
                                             "or below the note, at random (Pitch Jitter).";
            if (id == "grainspread")  return "How far each grain may be placed to the left or right, at random.";
            if (id == "cutoff")       return "Where the filter cuts the sound.";
            if (id == "reso")         return "How much the filter rings at its cut-off.";
            if (id == "att")          return "How long a note takes to fade in (Attack).";
            if (id == "rel")          return "How long a note takes to fade after you let go (Release).";
            if (id == "tune")         return "Moves every note up or down, in semitones.";
            if (id == "fine")         return "Fine tuning, in cents (hundredths of a semitone).";
            if (id == "gain")         return "The level of everything the plug-in plays.";
            return {};
        }

        static bool isGrainControl (const juce::String& id)
        {
            return id == "grainsize" || id == "graindensity" || id == "grainpos"
                || id == "grainspray" || id == "grainpitch" || id == "grainspread";
        }

        float value (const char* id) const
        {
            if (auto* parameter = particle.apvts.getRawParameterValue (id)) return parameter->load();
            return 0.0f;
        }

        void paintHeader (juce::Graphics& graphics)
        {
            graphics.setColour (juce::Colour (0xff171023).withAlpha (.92f));
            graphics.fillRect (0, 0, 1180, 88);
            graphics.setGradientFill ({ pink, 24, 87, aqua, 720, 87, false });
            graphics.fillRect (0, 86, 1180, 2);
            graphics.setColour (juce::Colour (0xffFAE8B5));
            graphics.setFont (juce::FontOptions (27).withStyle ("Bold"));
            graphics.drawText ("PARTICLE SAMPLER", 28, 18, 440, 36, juce::Justification::centredLeft);
            graphics.setColour (aqua);
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("PLAYABLE GRAIN FIELD  //  CAPTURE // MAP // SCATTER", 30, 55, 500, 18,
                               juce::Justification::centredLeft);
            graphics.setColour (juce::Colour (0xff887B9B));
            // How many sounds are loaded: one plays on every key; several are
            // spread across the keyboard by their note names.
            const int zones = particle.getNumZones();
            graphics.drawText (zones == 1 ? juce::String ("1 SOUND, PLAYED ON EVERY KEY")
                                          : juce::String (zones) + " SOUNDS, SPREAD ACROSS THE KEYS",
                               440, 55, 290, 16, juce::Justification::centredRight);
            graphics.setColour (juce::Colour (0xffAFA1C2));
            graphics.drawText ("PROGRAM", 755, 14, 200, 14, juce::Justification::centredLeft);
        }

        // ── The grain display ────────────────────────────────────────────────
        // What it can honestly show. The grains themselves live inside the
        // sampler voices and are not visible to this plug-in, so the display
        // is built from the things that are known: the source sound, the
        // Position / Spray / Freeze settings and the routes that scan
        // Position, the newest note's place in that scan (from the processor),
        // the keys held and the output level. The grain bars are drawn from
        // the settings, and the key says so. They move only while sound is
        // coming out; with nothing playing they sit still and dim.
        struct Chamber
        {
            std::shared_ptr<const juce::AudioBuffer<float>> sample;
            int length = 0, winStart = 0, winLength = 1, zones = 0, keys = 0;
            double sourceRate = 48000.0;
            bool granular = false, frozen = true, sounding = false;
            bool nowKnown = false;        // the newest note's place can be drawn
            bool otherRoutes = false;     // something other than an LFO is routed to Position
            float position = 0.5f, spray = 0.0f, spread = 0.0f, sizeMs = 80.0f, density = 18.0f;
            float level = 0.0f;
            float scanReach = 0.0f;       // how far each side of Position the LFO routes sweep (0..1 of the sound)
            double setCentre = 0.0;       // Position, in samples of the source
            double nowCentre = 0.0;       // where the newest note takes its grains from right now
        };

        float rawValue (const juce::String& id) const
        {
            if (auto* parameter = particle.apvts.getRawParameterValue (id)) return parameter->load();
            return 0.0f;
        }

        Chamber readChamber() const
        {
            Chamber c;
            c.zones = particle.getNumZones();
            c.sample = particle.getSample();
            c.length = c.sample != nullptr ? c.sample->getNumSamples() : 0;
            if (c.zones > 0) c.sourceRate = juce::jmax (1.0, particle.getZone (0).sampleRate);
            c.granular = value ("granular") > .5f;
            c.frozen = value ("grainfreeze") > .5f;
            c.position = juce::jlimit (0.0f, 1.0f, value ("grainpos"));
            c.spray = juce::jlimit (0.0f, 1.0f, value ("grainspray"));
            c.spread = juce::jlimit (0.0f, 1.0f, value ("grainspread"));
            c.sizeMs = juce::jlimit (5.0f, 400.0f, value ("grainsize"));
            c.density = juce::jlimit (1.0f, 80.0f, value ("graindensity"));
            c.level = particle.uiLevel.load (std::memory_order_relaxed);
            c.keys = particle.uiKeysHeld.load (std::memory_order_relaxed);
            c.sounding = c.level > 0.001f;                       // above -60 dB
            if (c.length <= 0) return c;

            // The part of the sound the voices play from (the sampler's own rule).
            c.winStart = juce::jlimit (0, c.length - 1, (int) (value ("loopstart") * (float) c.length));
            const int winEnd = juce::jlimit (c.winStart + 1, c.length, (int) (value ("loopend") * (float) c.length));
            c.winLength = winEnd - c.winStart;
            const double span = juce::jmax (1.0, (double) c.winLength - 1.0);
            c.setCentre = (double) c.winStart + (double) c.position * span;
            c.nowCentre = c.setCentre;
            const int newest = particle.uiNewestNote.load (std::memory_order_relaxed);

            if (c.frozen)
            {
                // Frozen grains sit at Position plus whatever is routed to it.
                // The two LFOs can be followed; the other sources cannot.
                const float lfo1 = dsp::lfoValueBipolar ((dsp::LfoShape) (int) value ("lfo1shape"),
                    (double) particle.uiLfo1Cycles.load (std::memory_order_relaxed));
                const float lfo2 = dsp::lfoValueBipolar ((dsp::LfoShape) (int) value ("lfo2shape"),
                    (double) particle.uiLfo2Cycles.load (std::memory_order_relaxed));
                float offset = 0.0f;
                for (int slot = 1; slot <= 4; ++slot)
                {
                    const juce::String number (slot);
                    const int source = (int) rawValue ("mod" + number + "src");
                    const int destination = (int) rawValue ("mod" + number + "dst");
                    const float amount = juce::jlimit (-1.0f, 1.0f, rawValue ("mod" + number + "amt"));
                    if (destination != 5 || source == 0 || amount == 0.0f) continue;
                    if (source == 1)      { offset += lfo1 * amount * .5f; c.scanReach += std::abs (amount) * .5f; }
                    else if (source == 2) { offset += lfo2 * amount * .5f; c.scanReach += std::abs (amount) * .5f; }
                    else c.otherRoutes = true;
                }
                if (c.sounding && newest >= 0 && c.scanReach > 0.0f)
                {
                    c.nowCentre = (double) c.winStart
                                + (double) juce::jlimit (0.0f, 1.0f, c.position + offset) * span;
                    c.nowKnown = true;
                }
            }
            else if (c.sounding && newest >= 0 && c.zones == 1)
            {
                // Freeze off: the note runs through the sound from where
                // Position was when it began, at its own pitch.
                const double start = (double) c.winStart
                    + (double) juce::jlimit (0.0f, 1.0f, particle.uiStartPosition.load (std::memory_order_relaxed)) * span;
                double p = start + (double) particle.uiTravelSeconds.load (std::memory_order_relaxed) * c.sourceRate;
                p = std::fmod (p - (double) c.winStart, (double) c.winLength);
                if (p < 0.0) p += (double) c.winLength;
                c.nowCentre = p + (double) c.winStart;
                c.nowKnown = true;
            }
            return c;
        }

        // One bar of the grain picture: where in the played part of the sound
        // (0..1), where between left and right (-1..1), and how old it is.
        struct ShownGrain
        {
            bool active = false;
            float centre01 = 0.5f, pan = 0.0f, age = 0.0f, life = 0.08f;
        };

        static float wrap01 (float v) noexcept
        {
            v = std::fmod (v, 1.0f);
            return v < 0.0f ? v + 1.0f : v;
        }

        void advanceGrainPicture (const Chamber& c, float dt)
        {
            const float life = c.sizeMs / 1000.0f;
            const float setCentre01 = c.length > 0
                ? (float) ((c.setCentre - (double) c.winStart) / (double) c.winLength) : 0.5f;
            // Grains can only be placed while it is known where they come from.
            const bool live = c.sounding && c.granular && c.length > 0 && (c.frozen || c.nowKnown);
            if (live)
            {
                // As the voices do it: Density new grains a second, each
                // lasting Grain Size, placed within Spray of the centre and
                // within Stereo Spread of the middle.
                for (auto& grain : shownGrains)
                    if (grain.active && (grain.age += dt) >= grain.life) grain.active = false;
                const float centre01 = (float) ((c.nowCentre - (double) c.winStart) / (double) c.winLength);
                spawnDebt += c.density * dt;
                for (int guard = 0; spawnDebt >= 1.0f && guard < 32; ++guard)
                {
                    spawnDebt -= 1.0f;
                    ShownGrain* target = &shownGrains[0];
                    for (auto& grain : shownGrains)
                    {
                        if (! grain.active) { target = &grain; break; }
                        if (grain.age > target->age) target = &grain;
                    }
                    target->active = true;
                    target->centre01 = wrap01 (centre01 + (random.nextFloat() * 2.0f - 1.0f) * c.spray * .5f);
                    target->pan = (random.nextFloat() * 2.0f - 1.0f) * c.spread;
                    target->age = 0.0f;
                    target->life = life;
                }
                spawnDebt = juce::jmin (spawnDebt, 1.0f);
                pictureIsLive = true;
                return;
            }

            // Nothing playing: one still picture of the settings, redrawn only
            // when a setting changes.
            const std::array<float, 9> signature { c.position, c.spray, c.spread, c.sizeMs, c.density,
                                                   c.frozen ? 1.0f : 0.0f, c.granular ? 1.0f : 0.0f,
                                                   (float) c.winStart, (float) c.winLength };
            if (! pictureIsLive && pictureBuilt && signature == stillSignature) return;
            stillSignature = signature;
            pictureBuilt = true;
            pictureIsLive = false;
            spawnDebt = 0.0f;
            for (auto& grain : shownGrains) grain = {};
            if (! c.granular || c.length <= 0) return;
            // About as many as overlap in one voice: Density x Grain Size.
            const int count = juce::jlimit (1, (int) shownGrains.size(), juce::roundToInt (c.density * life));
            juce::Random still (0x51ed);
            for (int index = 0; index < count; ++index)
            {
                auto& grain = shownGrains[(size_t) index];
                grain.active = true;
                grain.centre01 = wrap01 (setCentre01 + (still.nextFloat() * 2.0f - 1.0f) * c.spray * .5f);
                grain.pan = (still.nextFloat() * 2.0f - 1.0f) * c.spread;
                grain.life = life;
                grain.age = life * .5f;
            }
        }

        // A short note on a dark tab, so it reads over the picture.
        static void drawTab (juce::Graphics& graphics, const juce::String& text, juce::Colour colour,
                             int x, int y, bool rightAligned, juce::Rectangle<int> within)
        {
            const juce::Font font (juce::FontOptions (10.5f).withStyle ("Bold"));
            int width = juce::GlyphArrangement::getStringWidthInt (font, text) + 14;
            width = juce::jmin (width, within.getWidth() - 8);
            int left = rightAligned ? x - width : x;
            left = juce::jlimit (within.getX() + 4, juce::jmax (within.getX() + 4, within.getRight() - 4 - width), left);
            const juce::Rectangle<int> tab (left, y, width, 16);
            graphics.setColour (juce::Colour (0xff050610).withAlpha (.88f));
            graphics.fillRoundedRectangle (tab.toFloat(), 3.0f);
            graphics.setColour (colour);
            graphics.setFont (font);
            graphics.drawText (text, tab, juce::Justification::centred);
        }

        void paintParticleChamber (juce::Graphics& graphics, juce::Rectangle<float> area)
        {
            graphics.setColour (juce::Colour (0xff2B203B));
            graphics.fillRoundedRectangle (area, 14.0f);
            graphics.setColour (juce::Colour (0xff71528E));
            graphics.drawRoundedRectangle (area, 14.0f, 1.5f);
            const auto display = area.reduced (14.0f).withTrimmedBottom (42.0f);
            graphics.setColour (juce::Colour (0xff050610));
            graphics.fillRoundedRectangle (display, 9.0f);

            const auto c = readChamber();
            const juce::Colour waveColour (0xff8E6BB5), nowColour (0xffC8FFF4);

            // Everything below stays inside the dark well.
            graphics.saveState();
            graphics.reduceClipRegion (display.toNearestInt());

            auto inner = display.toNearestInt().reduced (12, 6);
            auto keyRow = inner.removeFromTop (16);
            inner.removeFromTop (4);
            auto nameRow = inner.removeFromBottom (16);
            auto timeRow = inner.removeFromBottom (14);
            auto meterColumn = inner.removeFromRight (62);
            inner.removeFromRight (10);
            auto sideColumn = inner.removeFromLeft (14);
            const auto plot = inner;
            const auto plotF = plot.toFloat();

            graphics.setColour (juce::Colour (0xff2B203B));
            graphics.drawRect (plot.expanded (1), 1);

            const bool hasSound = c.length > 0;
            const auto xOf = [&] (double samplePosition)
            {
                return plotF.getX() + (float) (samplePosition / (double) juce::jmax (1, c.length)) * plotF.getWidth();
            };
            // The band where the grain bars sit: top is hard left, bottom hard right.
            const float bandTop = plotF.getY() + 38.0f, bandBottom = plotF.getBottom() - 26.0f;
            const float bandCentre = (bandTop + bandBottom) * .5f, bandHalf = (bandBottom - bandTop) * .5f - 3.0f;
            const bool overlays = hasSound && c.granular;
            const bool scanShown = overlays && c.frozen && c.scanReach > 0.0f;
            const bool nowShown = overlays && c.nowKnown;

            graphics.saveState();
            graphics.reduceClipRegion (plot);
            if (hasSound)
            {
                const float winLeft = xOf ((double) c.winStart), winRight = xOf ((double) (c.winStart + c.winLength));

                // Time grid.
                graphics.setColour (juce::Colour (0xff2B203B).withAlpha (.8f));
                for (int tick = 1; tick < 4; ++tick)
                    graphics.fillRect (plotF.getX() + plotF.getWidth() * (float) tick * .25f, plotF.getY(), 1.0f, plotF.getHeight());

                // Spray: the stretch of the sound grains are taken from,
                // wrapped round the played part as the voices wrap it.
                if (overlays)
                {
                    const double centre = nowShown ? c.nowCentre : c.setCentre;
                    const double half = (double) c.spray * (double) c.winLength * .5;
                    const auto band = [&] (double from, double to)
                    {
                        const float x0 = xOf (from), x1 = xOf (to);
                        graphics.setColour (pink.withAlpha (c.sounding ? .16f : .09f));
                        graphics.fillRect (x0, plotF.getY(), juce::jmax (1.0f, x1 - x0), plotF.getHeight());
                    };
                    const double winStart = (double) c.winStart, winEnd = winStart + (double) c.winLength;
                    if (half * 2.0 >= (double) c.winLength) band (winStart, winEnd);
                    else
                    {
                        const double from = centre - half, to = centre + half;
                        band (juce::jmax (winStart, from), juce::jmin (winEnd, to));
                        if (from < winStart) band (winEnd - (winStart - from), winEnd);
                        if (to > winEnd)     band (winStart, winStart + (to - winEnd));
                    }
                }

                // The source sound.
                juce::Path waveform;
                const float centreY = plotF.getCentreY();
                for (int pixel = 0; pixel < plot.getWidth(); ++pixel)
                {
                    const int source = juce::jlimit (0, c.length - 1,
                        (int) ((double) pixel / (double) plot.getWidth() * (double) c.length));
                    const float y = centreY - juce::jlimit (-1.0f, 1.0f, c.sample->getSample (0, source))
                                                  * plotF.getHeight() * .34f;
                    if (pixel == 0) waveform.startNewSubPath (plotF.getX(), y);
                    else waveform.lineTo (plotF.getX() + (float) pixel, y);
                }
                graphics.setColour (waveColour.withAlpha (.55f));
                graphics.strokePath (waveform, juce::PathStrokeType (1.2f));

                // What lies outside the played part is not used.
                graphics.setColour (juce::Colour (0xff050610).withAlpha (.62f));
                if (winLeft > plotF.getX() + .5f)
                    graphics.fillRect (plotF.getX(), plotF.getY(), winLeft - plotF.getX(), plotF.getHeight());
                if (winRight < plotF.getRight() - .5f)
                    graphics.fillRect (winRight, plotF.getY(), plotF.getRight() - winRight, plotF.getHeight());

                if (overlays)
                {
                    // Scan range: how far the LFO routes carry Position.
                    if (scanShown)
                    {
                        const double span = juce::jmax (1.0, (double) c.winLength - 1.0);
                        const float x0 = xOf ((double) c.winStart + (double) juce::jlimit (0.0f, 1.0f, c.position - c.scanReach) * span);
                        const float x1 = xOf ((double) c.winStart + (double) juce::jlimit (0.0f, 1.0f, c.position + c.scanReach) * span);
                        const float y = plotF.getY() + 29.0f;
                        graphics.setColour (aqua.withAlpha (c.sounding ? .95f : .55f));
                        graphics.fillRect (x0, y - 1.0f, juce::jmax (2.0f, x1 - x0), 2.0f);
                        graphics.fillRect (x0 - 1.0f, y - 5.0f, 2.0f, 10.0f);
                        graphics.fillRect (x1 - 1.0f, y - 5.0f, 2.0f, 10.0f);
                    }

                    // Grain bars: as long as Grain Size on this time axis.
                    const float barLength = juce::jlimit (4.0f, plotF.getWidth() * .5f,
                        (float) ((double) c.sizeMs / 1000.0 * c.sourceRate / (double) c.length) * plotF.getWidth());
                    const float loudness = juce::jlimit (0.0f, 1.0f,
                        (juce::Decibels::gainToDecibels (c.level, -100.0f) + 60.0f) / 54.0f);
                    for (const auto& grain : shownGrains)
                    {
                        if (! grain.active) continue;
                        const float x = xOf ((double) c.winStart + (double) grain.centre01 * (double) c.winLength);
                        const float y = bandCentre + juce::jlimit (-1.0f, 1.0f, grain.pan) * bandHalf;
                        float alpha = .22f;                                   // still and dim
                        if (pictureIsLive)
                        {
                            const float through = juce::jlimit (0.0f, 1.0f,
                                (grain.age + .016f) / juce::jmax (.033f, grain.life));
                            alpha = (.40f + .60f * loudness) * (.45f + .55f * std::sin (through * juce::MathConstants<float>::pi));
                        }
                        graphics.setColour (violet.withAlpha (alpha));
                        graphics.fillRoundedRectangle (x - barLength * .5f, y - 2.0f, barLength, 4.0f, 2.0f);
                        // A bar that runs past one end of the played part comes
                        // back in at the other, as the voices wrap it.
                        const float played = winRight - winLeft;
                        if (x - barLength * .5f < winLeft)
                            graphics.fillRoundedRectangle (x - barLength * .5f + played, y - 2.0f, barLength, 4.0f, 2.0f);
                        else if (x + barLength * .5f > winRight)
                            graphics.fillRoundedRectangle (x - barLength * .5f - played, y - 2.0f, barLength, 4.0f, 2.0f);
                    }

                    // Position: the set point.
                    const float positionX = xOf (c.setCentre);
                    graphics.setColour (pui::setPoint.withAlpha (.9f));
                    graphics.fillRect (positionX - .75f, plotF.getY(), 1.5f, plotF.getHeight());

                    // Where the newest note is taking its grains from now.
                    if (nowShown)
                    {
                        const float nowX = xOf (c.nowCentre);
                        graphics.setColour (nowColour);
                        graphics.fillRect (nowX - .75f, plotF.getY() + 22.0f, 1.5f, plotF.getHeight() - 22.0f);
                        graphics.fillEllipse (nowX - 3.5f, plotF.getY() + 25.5f, 7.0f, 7.0f);
                    }

                    const juce::String positionText = juce::String (c.frozen ? "Position " : "Start (Position) ")
                                                    + juce::String (juce::roundToInt (c.position * 100.0f)) + "%";
                    const bool labelLeft = positionX > plotF.getRight() - 150.0f;
                    drawTab (graphics, positionText, pui::setPoint,
                             (int) positionX + (labelLeft ? -5 : 5), plot.getY() + 4, labelLeft, plot);
                }

                // What the settings mean for where grains come from.
                juce::String note;
                if (! c.granular)        note = "GRANULAR IS OFF: the sound plays straight through, no grains";
                else if (! c.frozen)     note = c.zones == 1 ? "FREEZE OFF: each note runs through the sound from Position, at its own speed"
                                                             : "FREEZE OFF: each note runs through its own sound (not drawn)";
                else if (c.scanReach > 0.0f) note = "FREEZE ON: Scan Rate sweeps the grains across the scan range";
                else                     note = "FREEZE ON: grains stay at Position (nothing is routed to scan it)";
                if (c.granular && c.frozen && c.otherRoutes) note << "; other routes to Position are not drawn";
                drawTab (graphics, note, juce::Colour (0xffB8AAC8), plot.getX() + 4, plot.getBottom() - 20, false, plot);
            }
            else
            {
                graphics.setColour (juce::Colour (0xff81758D));
                graphics.setFont (juce::FontOptions (12.0f).withStyle ("Bold"));
                graphics.drawText ("NO SOUND LOADED", plot, juce::Justification::centred);
            }

            // Is anything playing?
            const juce::String status = ! c.sounding ? juce::String ("NOTHING PLAYING")
                : c.keys > 0 ? "PLAYING: " + juce::String (c.keys) + (c.keys == 1 ? " KEY HELD" : " KEYS HELD")
                             : juce::String ("PLAYING: TAIL RINGING");
            drawTab (graphics, status, c.sounding ? pui::after : juce::Colour (0xff81758D),
                     plot.getRight() - 4, plot.getBottom() - 20, true, plot);
            graphics.restoreState();

            // Time along the source sound.
            graphics.setFont (juce::FontOptions (10.0f));
            graphics.setColour (juce::Colour (0xff81758D));
            if (hasSound)
            {
                const double seconds = (double) c.length / c.sourceRate;
                for (int tick = 0; tick <= 4; ++tick)
                {
                    const double at = seconds * (double) tick * .25;
                    const juce::String text = juce::String (at, at < 10.0 ? 2 : 1) + " s";
                    const int x = plot.getX() + plot.getWidth() * tick / 4;
                    const auto where = tick == 0 ? juce::Rectangle<int> (x, timeRow.getY(), 70, timeRow.getHeight())
                                     : tick == 4 ? juce::Rectangle<int> (x - 70, timeRow.getY(), 70, timeRow.getHeight())
                                                 : juce::Rectangle<int> (x - 35, timeRow.getY(), 70, timeRow.getHeight());
                    graphics.drawText (text, where, tick == 0 ? juce::Justification::centredLeft
                                                  : tick == 4 ? juce::Justification::centredRight
                                                              : juce::Justification::centred);
                }
                if (overlays)
                {
                    // Left and right, for the grain bars.
                    graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                    graphics.drawText ("L", sideColumn.getX(), (int) bandTop - 6, sideColumn.getWidth() - 2, 12,
                                       juce::Justification::centred);
                    graphics.drawText ("R", sideColumn.getX(), (int) bandBottom - 6, sideColumn.getWidth() - 2, 12,
                                       juce::Justification::centred);
                }
            }

            // Output level, the one thing here that is measured.
            {
                const juce::Rectangle<float> bar ((float) meterColumn.getRight() - 20.0f, plotF.getY(), 16.0f, plotF.getHeight());
                pui::displayPanel (graphics, bar, 3.0f);
                const auto yOf = [&bar] (float db)
                {
                    return bar.getY() + (0.0f - juce::jlimit (-60.0f, 0.0f, db)) / 60.0f * bar.getHeight();
                };
                graphics.setFont (juce::FontOptions (10.0f));
                for (int db = 0; db >= -48; db -= 12)
                {
                    const int y = (int) yOf ((float) db);
                    graphics.setColour (juce::Colour (0xff4A3D5C));
                    graphics.fillRect (bar.getX() - 5.0f, (float) y, 4.0f, 1.0f);
                    graphics.setColour (juce::Colour (0xff81758D));
                    graphics.drawText (juce::String (db), meterColumn.getX(), juce::jmax (plot.getY() - 1, y - 6),
                                       meterColumn.getWidth() - 28, 12, juce::Justification::centredRight);
                }
                const float levelDb = juce::Decibels::gainToDecibels (c.level, -100.0f);
                if (c.sounding)
                {
                    const float top = yOf (levelDb);
                    graphics.setColour (pui::after);
                    graphics.fillRoundedRectangle (juce::Rectangle<float> (bar.getX(), top, bar.getWidth(), bar.getBottom() - top)
                                                       .reduced (2.0f, 1.0f), 2.0f);
                }
                graphics.setColour (juce::Colour (0xffB8AAC8));
                graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                graphics.drawText ("OUTPUT dB", meterColumn.getX() - 10, keyRow.getY(), meterColumn.getWidth() + 10, keyRow.getHeight(),
                                   juce::Justification::centredRight);
                graphics.setFont (juce::FontOptions (10.0f));
                graphics.drawText (c.sounding ? juce::String (levelDb, 1) + " dB" : juce::String ("silent"),
                                   meterColumn.getX(), timeRow.getY(), meterColumn.getWidth(), timeRow.getHeight(),
                                   juce::Justification::centredRight);
            }

            // What each thing is.
            auto key = keyRow.withTrimmedRight (meterColumn.getWidth() + 10);
            pui::legendKey (graphics, key, waveColour, "Source sound");
            if (overlays)
            {
                pui::legendKey (graphics, key, pui::setPoint, c.frozen ? "Position" : "Start (Position)");
                pui::legendKey (graphics, key, pink.withAlpha (.6f), "Spray: where grains come from");
                if (scanShown) pui::legendKey (graphics, key, aqua, "Scan range");
                if (scanShown || (! c.frozen && c.zones == 1))
                    pui::legendKey (graphics, key, nowColour, "Newest note now");
                pui::legendKey (graphics, key, violet, "Grains (drawn from the settings, not measured)");
            }

            graphics.setColour (juce::Colour (0xffB8AAC8));
            graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            juce::String name = particle.getSampleName().toUpperCase();
            if (c.zones > 1) name << "  (SOUND 1 OF " << c.zones << " SHOWN)";
            graphics.drawText (name, nameRow.withWidth (470), juce::Justification::centredLeft);
            graphics.setColour (juce::Colour (0xff81758D));
            graphics.drawText ("DROP AUDIO HERE // SEVERAL FILES ARE SPREAD ACROSS THE KEYS BY NOTE NAME",
                               nameRow.withTrimmedLeft (480), juce::Justification::centredRight);
            graphics.restoreState();

            if (particle.isRecording())
            {
                const float progress = particle.recordingProgress();
                graphics.setColour (juce::Colour (0xffFF557E).withAlpha (.18f));
                graphics.fillRoundedRectangle (display.reduced (4.0f), 7.0f);
                graphics.setColour (juce::Colour (0xffFF7D9A));
                graphics.fillRoundedRectangle (display.getX() + 10, display.getBottom() - 9,
                                               (display.getWidth() - 20) * progress, 3, 1.5f);
            }
        }

        void paintControlDeck (juce::Graphics& graphics)
        {
            pui::card (graphics, { 28, 450, 1124, 286 });
            graphics.setColour (gold);
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("GRAINS", 42, rowHeadingTop[0], 400, 16, juce::Justification::centredLeft);
            graphics.drawText ("FILTER, FADES, TUNING AND OUTPUT", 42, rowHeadingTop[1], 400, 16,
                               juce::Justification::centredLeft);
        }

        void chooseFiles (bool multiple)
        {
            chooser = std::make_unique<juce::FileChooser> (
                multiple ? "Add multisample layers" : "Replace the particle source", juce::File(),
                "*.wav;*.aif;*.aiff;*.flac");
            int flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
            if (multiple) flags |= juce::FileBrowserComponent::canSelectMultipleItems;
            chooser->launchAsync (flags,
                [safe = juce::Component::SafePointer<ParticleSamplerEditor> (this), multiple] (const juce::FileChooser& selected)
            {
                if (safe == nullptr) return;
                const auto files = selected.getResults();
                if (files.isEmpty()) return;
                if (multiple) safe->particle.addZoneFiles (files);
                else safe->particle.loadSampleFile (files[0]);
            });
        }

        void updateRecordButton()
        {
            recordButton.setButtonText (particle.isRecording() ? "STOP + USE"
                : particle.hasPendingRecording() ? "USE CAPTURE" : "RECORD INPUT");
            recordButton.setColour (juce::TextButton::buttonColourId,
                particle.isRecording() ? juce::Colour (0xff8B2949) : juce::Colour (0xff211B31));
        }

        void timerCallback() override
        {
            advanceGrainPicture (readChamber(), 1.0f / 30.0f);
            if (particle.hasPendingRecording()) particle.finishRecording();
            updateRecordButton();
            builtInButton.setEnabled (particle.hasOwnSource());
            // Scan moves the frozen position, so it does nothing unless
            // Freeze is on: show that.
            const bool frozen = freezeButton.getToggleState();
            for (auto& knob : knobs)
                if (knob->label.getText() == "SCAN RATE" && knob->slider.isEnabled() != frozen)
                {
                    knob->slider.setEnabled (frozen);
                    knob->slider.setAlpha (frozen ? 1.0f : 0.35f);
                    knob->label.setAlpha (frozen ? 1.0f : 0.5f);
                    knob->slider.setTooltip (frozen ? "How fast the frozen position sweeps through the sound"
                                                    : "Scan sweeps the frozen position: turn Freeze on to use it");
                }
            // Two switches this editor has no button for (programs turn both
            // on, a host can turn them off): with the filter off the voice
            // skips Filter and Resonance, and with granular off it makes no
            // grains, so the grain dials and Freeze do nothing.
            const bool filterOn = value ("filteron") > .5f;
            const bool granular = value ("granular") > .5f;
            for (auto& knob : knobs)
            {
                const bool isFilter = knob->id == "cutoff" || knob->id == "reso";
                if (! isFilter && ! isGrainControl (knob->id)) continue;
                const bool active = isFilter ? filterOn : granular;
                if (knob->slider.isEnabled() != active)
                {
                    pui::setActive (knob->slider, active);
                    knob->label.setAlpha (active ? 1.0f : 0.5f);   // as Scan Rate's label fades
                }
            }
            pui::setActive (freezeButton, granular);
            repaint (0, (int) (104.0f * (float) getHeight() / 760.0f), getWidth(),
                     (int) (330.0f * (float) getHeight() / 760.0f));
        }

        void changeListenerCallback (juce::ChangeBroadcaster*) override { repaint(); }

        ParticleSamplerProcessor& particle;
        juce::ComboBox presetBox;
        juce::TextButton replaceButton, layersButton, recordButton, builtInButton;
        juce::ToggleButton freezeButton, reverseButton;
        std::vector<std::unique_ptr<Knob>> knobs;
        std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>> toggles;
        std::unique_ptr<juce::FileChooser> chooser;
        // The grain picture (see paintParticleChamber).
        std::array<ShownGrain, 32> shownGrains {};
        std::array<float, 9> stillSignature {};
        juce::Random random;
        float spawnDebt = 0.0f;
        bool pictureIsLive = false, pictureBuilt = false;

        const juce::Colour violet { 0xffB67BFF }, aqua { 0xff69E6D0 };
        const juce::Colour gold { 0xffF2D38A }, pink { 0xffF080B6 };

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ParticleSamplerEditor)
    };
}
