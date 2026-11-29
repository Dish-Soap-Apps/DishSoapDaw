#pragma once

#include "BreathEngine.h"
#include "core/PluginUI.h"

#include <cmath>
#include <map>
#include <memory>

namespace dishsoap
{
    class BreathEngineEditor final : public juce::AudioProcessorEditor,
                                     private juce::Timer
    {
    public:
        explicit BreathEngineEditor (BreathEngineProcessor& processorToUse)
            : AudioProcessorEditor (processorToUse), engine (processorToUse), state (processorToUse.getState())
        {
            brass.arc = juce::Colour (0xffE9B95E);
            mint.arc = juce::Colour (0xff70D6B0);
            coral.arc = juce::Colour (0xffEF876D);
            sky.arc = juce::Colour (0xff65C9E8);
            configureChoice (modelBox, { "FLUTE", "CLARINET", "SAX", "BRASS", "HYBRID" });
            configureChoice (modeBox, { "POLY", "MONO", "LEGATO" });
            configureChoice (pitchBox, { "2 ST", "12 ST", "24 ST", "48 ST" });
            modelAttachment = std::make_unique<ComboAttachment> (state, "model", modelBox);
            modeAttachment = std::make_unique<ComboAttachment> (state, "voiceMode", modeBox);
            pitchAttachment = std::make_unique<ComboAttachment> (state, "pitchRange", pitchBox);
            addKnobs ({
                {"breath","BREATH",&sky},{"embouchure","EMBOUCHURE",&coral},
                {"reed","REED / LIP",&brass},{"bore","BORE SHAPE",&mint},
                {"bell","BELL FLARE",&brass},{"turbulence","TURBULENCE",&sky},
                {"attack","ATTACK",&mint},{"release","RELEASE",&mint},
                {"overblow","OVERBLOW",&coral},{"growl","GROWL",&coral},
                {"vibratoRate","VIBRATO RATE",&sky},{"vibratoDepth","VIBRATO DEPTH",&sky},
                {"keyNoise","KEY NOISE",&brass},{"brightness","BRIGHTNESS",&brass},
                {"body","BODY",&mint},{"room","ROOM",&sky},{"width","WIDTH",&sky},
                {"output","OUTPUT",&coral}
            });
            showUnits();
            modelValue = state.getRawParameterValue ("model");
            knobs.at ("reed").slider->setTooltip ("Reed or lip tension. Applies to the Clarinet, Sax, Brass "
                                                  "and Hybrid models: the Flute has no reed.");
            knobs.at ("embouchure").slider->setTooltip ("Applies to the Flute, Brass and Hybrid models: the "
                                                        "Clarinet and Sax reeds do not use it.");
            modelBox.setTooltip ("Which instrument is modelled. Hybrid blends the flute's air jet, the sax "
                                 "reed and the brass lips, about a third each.");
            modeBox.setTooltip ("Poly: chords. Mono: one note at a time; a new note restarts the breath. "
                                "Legato: one note at a time; a note played over a held one glides to "
                                "its pitch without a new breath.");
            pitchBox.setTooltip ("How far the pitch-bend wheel bends, in semitones.");
            updateControlStates();
            setResizable (false, false);
            setSize (1180, 760);
            startTimerHz (30);
        }

        ~BreathEngineEditor() override
        {
            stopTimer();
            for (auto& [id, knob] : knobs)
            {
                juce::ignoreUnused (id);
                knob.slider->setLookAndFeel (nullptr);
            }
        }

        void paint (juce::Graphics& graphics) override
        {
            paintBackground (graphics);
            paintHeader (graphics);
            paintMachine (graphics);
            paintCards (graphics);
        }

        void resized() override
        {
            modelBox.setBounds (688, 21, 174, 36);
            modeBox.setBounds (876, 21, 126, 36);
            pitchBox.setBounds (1016, 21, 128, 36);
            machineArea = { 27, 82, 1126, 282 };
            sourceCard = { 27, 381, 1126, 143 };
            // One column width for both lower cards, so their dials match and
            // every name fits at full size.
            const int column = (1126 - 15 - 12 * 4) / 12;
            gestureCard = { 27, 541, column * 6 + 24, 192 };
            finishCard = { gestureCard.getRight() + 15, 541, 1153 - (gestureCard.getRight() + 15), 192 };
            layoutKnobs (sourceCard.reduced (13).withTrimmedTop (29),
                         {"breath","embouchure","reed","bore","bell","turbulence"}, 6);
            layoutKnobs (gestureCard.reduced (12).withTrimmedTop (29),
                         {"attack","release","overblow","growl","vibratoRate","vibratoDepth"}, 6);
            layoutKnobs (finishCard.reduced (12).withTrimmedTop (29),
                         {"keyNoise","brightness","body","room","width","output"}, 6);
        }

    private:
        using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
        struct Knob
        {
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
            juce::String label;
            juce::Rectangle<int> labelArea;
        };
        struct KnobSpec { const char* id; const char* label; juce::LookAndFeel* look; };

        void timerCallback() override
        {
            // The air in the tube moves only while breath is going through it.
            flow += .033f * juce::jlimit (0.0f, 1.0f, engine.uiBreath.load()) * 2.15f;
            if (flow > 1000.0f) flow -= 1000.0f;
            updateControlStates();
            repaint();
        }

        // Every read-out says what its number is. Called once the attachments
        // exist: they install their own text functions.
        void showUnits()
        {
            for (const auto* id : { "breath", "embouchure", "reed", "bore", "bell", "turbulence",
                                    "overblow", "growl", "vibratoDepth", "keyNoise", "body",
                                    "room", "width" })
                pui::showAsPercent (*knobs.at (id).slider);
            pui::showUnit (*knobs.at ("attack").slider, " s");
            pui::showUnit (*knobs.at ("release").slider, " s");
            pui::showUnit (*knobs.at ("vibratoRate").slider, " Hz");
            pui::showAsFrequency (*knobs.at ("brightness").slider);
            pui::showUnit (*knobs.at ("output").slider, " dB");
        }

        // What depends on the model, kept up to date from the timer. The
        // flute jet has no reed or lip; the clarinet and sax reeds take no
        // embouchure (only the jet and the brass lip do).
        void updateControlStates()
        {
            const int model = juce::jlimit (0, 4, (int) modelValue->load());
            pui::setActive (*knobs.at ("reed").slider, model != 0);
            pui::setActive (*knobs.at ("embouchure").slider, model != 1 && model != 2);
        }

        void configureChoice (juce::ComboBox& box, std::initializer_list<const char*> items)
        {
            for (auto* item : items) box.addItem (item, box.getNumItems() + 1);
            box.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff16222A));
            box.setColour (juce::ComboBox::textColourId, juce::Colour (0xffEDE4C8));
            box.setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff51707A));
            box.setColour (juce::ComboBox::arrowColourId, juce::Colour (0xffE9B95E));
            addAndMakeVisible (box);
        }

        void addKnobs (std::initializer_list<KnobSpec> specs)
        {
            for (const auto& spec : specs)
            {
                Knob knob;
                knob.label = spec.label;
                knob.slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag,
                                                              juce::Slider::TextBoxBelow);
                knob.slider->setLookAndFeel (spec.look);
                knob.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 68, 14);
                knob.slider->setColour (juce::Slider::textBoxTextColourId, juce::Colour (0xffD9D4C3));
                knob.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
                knob.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
                addAndMakeVisible (*knob.slider);
                knob.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                    state, spec.id, *knob.slider);
                knobs.emplace (spec.id, std::move (knob));
            }
        }

        static constexpr int labelHeight = 15, valueHeight = 14;

        void layoutKnobs (juce::Rectangle<int> area, std::initializer_list<const char*> ids, int columns)
        {
            const int cellWidth = area.getWidth() / columns;
            int index = 0;
            for (auto* id : ids)
            {
                auto& knob = knobs.at (id);
                auto cell = juce::Rectangle<int> (area.getX() + index * cellWidth, area.getY(),
                                                  cellWidth, area.getHeight());
                // The name, the dial and its read-out stay together in the
                // middle of the cell: no gap between a name and its dial.
                const int dial = juce::jmin (cellWidth - 6, cell.getHeight() - labelHeight - valueHeight
                                                              - pui::knobgrid::rowGap);
                auto stack = cell.withSizeKeepingCentre (cellWidth, labelHeight + dial + valueHeight);
                knob.labelArea = stack.removeFromTop (labelHeight);
                knob.slider->setBounds (stack.withSizeKeepingCentre (juce::jmax (dial, 72), stack.getHeight()));
                ++index;
            }
        }

        void paintBackground (juce::Graphics& graphics)
        {
            auto bounds = getLocalBounds().toFloat();
            graphics.setGradientFill ({ juce::Colour (0xff253943), bounds.getX(), bounds.getY(),
                                        juce::Colour (0xff0C1115), bounds.getRight(), bounds.getBottom(), false });
            graphics.fillRect (bounds);
            graphics.setColour (juce::Colour (0xff88B7BE).withAlpha (.035f));
            for (int x = 4; x < getWidth(); x += 7) graphics.drawVerticalLine (x, 0.0f, (float) getHeight());
            graphics.setColour (juce::Colour (0xff071015));
            graphics.fillRect (0, 65, getWidth(), 7);
            graphics.setColour (juce::Colour (0xffE3A951));
            graphics.fillRect (0, 65, getWidth(), 1);
        }

        void paintHeader (juce::Graphics& graphics)
        {
            graphics.setColour (juce::Colour (0xffF0CB7A));
            graphics.setFont (juce::FontOptions (28).withStyle ("Bold"));
            graphics.drawText ("BREATH ENGINE", 28, 13, 360, 31, juce::Justification::centredLeft);
            graphics.setColour (juce::Colour (0xff70D6B0));
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("PNEUMATIC ACOUSTIC MODELLING  //  EXCITER + BORE + BELL",
                               30, 45, 500, 13, juce::Justification::centredLeft);
            graphics.setColour (juce::Colour (0xffAFC2BE));
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("MODEL", modelBox.getX(), 8, modelBox.getWidth(), 13, juce::Justification::centredLeft);
            graphics.drawText ("VOICE MODE", modeBox.getX(), 8, modeBox.getWidth(), 13, juce::Justification::centredLeft);
            graphics.drawText ("PITCH BEND RANGE", pitchBox.getX(), 8, pitchBox.getWidth(), 13, juce::Justification::centredLeft);
            graphics.drawText ("VOICES " + juce::String (engine.uiActiveVoices.load()),
                               540, 26, 122, 18, juce::Justification::centredRight);
        }

        void paintMachine (juce::Graphics& graphics)
        {
            auto area = machineArea.toFloat();
            graphics.setColour (juce::Colours::black.withAlpha (.45f));
            graphics.fillRoundedRectangle (area.translated (0, 4), 12);
            graphics.setGradientFill ({ juce::Colour (0xff35505B), area.getX(), area.getY(),
                                        juce::Colour (0xff172126), area.getRight(), area.getBottom(), false });
            graphics.fillRoundedRectangle (area, 12);
            graphics.setColour (juce::Colour (0xff72909A));
            graphics.drawRoundedRectangle (area, 12, 1.5f);
            auto inside = area.reduced (18, 16);
            auto meters = inside.removeFromRight (255);
            inside.removeFromRight (15);
            paintAirPath (graphics, inside);
            paintMeters (graphics, meters);
        }

        void paintAirPath (juce::Graphics& graphics, juce::Rectangle<float> area)
        {
            graphics.setColour (juce::Colour (0xff081216));
            graphics.fillRoundedRectangle (area, 7);
            const float energy = juce::jlimit (0.0f, 1.0f, engine.uiBreath.load());
            const float centreY = area.getCentreY();
            const float lungX = area.getX() + 72.0f;
            const float tubeStart = area.getX() + 142.0f;
            const float bellX = area.getRight() - 68.0f;

            juce::Path bellows;
            bellows.startNewSubPath (lungX - 48, centreY - 56 - energy * 6);
            bellows.lineTo (lungX + 40, centreY - 42 + energy * 4);
            bellows.lineTo (lungX + 40, centreY + 42 - energy * 4);
            bellows.lineTo (lungX - 48, centreY + 56 + energy * 6);
            bellows.closeSubPath();
            graphics.setGradientFill ({ juce::Colour (0xffD56E5D), lungX, centreY - 55,
                                        juce::Colour (0xff6E3031), lungX, centreY + 55, false });
            graphics.fillPath (bellows);
            graphics.setColour (juce::Colour (0xffF3A17B));
            graphics.strokePath (bellows, juce::PathStrokeType (2));
            for (int fold = 0; fold < 5; ++fold)
            {
                const float x = lungX - 32.0f + (float) fold * 16.0f;
                graphics.setColour (juce::Colour (0xff442326).withAlpha (.8f));
                graphics.drawLine (x, centreY - 48, x + 5, centreY + 48, 1.3f);
            }

            const float bore = engine.uiBore.load();
            const float radius = 21.0f + bore * 13.0f;
            juce::Path pipe;
            pipe.startNewSubPath (tubeStart, centreY - radius);
            pipe.lineTo (bellX - 45, centreY - radius * .66f);
            pipe.lineTo (bellX - 45, centreY + radius * .66f);
            pipe.lineTo (tubeStart, centreY + radius);
            pipe.closeSubPath();
            graphics.setGradientFill ({ juce::Colour (0xffD9A74F), tubeStart, centreY - radius,
                                        juce::Colour (0xff6D4B25), tubeStart, centreY + radius, false });
            graphics.fillPath (pipe);
            graphics.setColour (juce::Colour (0xffF1D082).withAlpha (.75f));
            graphics.strokePath (pipe, juce::PathStrokeType (1.5f));

            const float flowRight = bellX - 52.0f;
            for (int particle = 0; particle < 30; ++particle)
            {
                const float phase = std::fmod (flow + (float) particle * .137f, 1.0f);
                const float x = tubeStart + phase * (flowRight - tubeStart);
                const float y = centreY + std::sin ((float) particle * 2.31f + phase * 9.0f) * radius * .38f;
                graphics.setColour (juce::Colour (0xff70E1D1).withAlpha (energy * .80f));
                graphics.fillEllipse (x - 2.0f, y - 2.0f, 4.0f, 4.0f);
            }

            for (int hole = 0; hole < 12; ++hole)
            {
                const float x = tubeStart + 34.0f + (float) hole * (flowRight - tubeStart - 58.0f) / 11.0f;
                const float holeEnergy = engine.uiHoles[(size_t) hole].load();
                graphics.setColour (juce::Colour (0xff071013));
                graphics.fillEllipse (x - 6, centreY - 7, 12, 14);
                graphics.setColour (juce::Colour (0xff72E1B8).withAlpha (.22f + holeEnergy * .78f));
                graphics.drawEllipse (x - 7, centreY - 8, 14, 16, 1.5f + holeEnergy * 1.5f);
            }

            const float flare = 22.0f + engine.uiBell.load() * 36.0f;
            juce::Path bellShape;
            bellShape.startNewSubPath (bellX - 46, centreY - radius * .68f);
            bellShape.cubicTo (bellX - 12, centreY - radius, bellX + 8, centreY - flare, bellX + 42, centreY - flare);
            bellShape.lineTo (bellX + 42, centreY + flare);
            bellShape.cubicTo (bellX + 8, centreY + flare, bellX - 12, centreY + radius, bellX - 46, centreY + radius * .68f);
            bellShape.closeSubPath();
            graphics.setGradientFill ({ juce::Colour (0xffF0C766), bellX, centreY - flare,
                                        juce::Colour (0xff81542A), bellX, centreY + flare, false });
            graphics.fillPath (bellShape);
            graphics.setColour (juce::Colour (0xffFFE29B));
            graphics.strokePath (bellShape, juce::PathStrokeType (1.8f));
            for (int wave = 0; wave < 3; ++wave)
            {
                const float waveIndex = (float) wave;
                graphics.setColour (juce::Colour (0xff6EDBC7).withAlpha (energy * (.42f - waveIndex * .09f)));
                // Sound leaving the bell's mouth: arcs that open to the right
                // and stay inside this panel.
                juce::Path radiation;
                const float waveRadius = 28.0f + waveIndex * 8.0f;
                radiation.addCentredArc (bellX + 20.0f, centreY, waveRadius, waveRadius, 0.0f,
                                         juce::MathConstants<float>::halfPi - .7f,
                                         juce::MathConstants<float>::halfPi + .7f, true);
                graphics.saveState();
                graphics.reduceClipRegion (area.toNearestInt().reduced (2));
                graphics.strokePath (radiation, juce::PathStrokeType (1.8f));
                graphics.restoreState();
            }
            graphics.setColour (juce::Colour (0xffB8C7BE));
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText (modelName(), (int) area.getX() + 18, (int) area.getBottom() - 23, 360, 14,
                               juce::Justification::centredLeft);
        }

        void paintMeters (juce::Graphics& graphics, juce::Rectangle<float> panel)
        {
            graphics.setColour (juce::Colour (0xff071014));
            graphics.fillRoundedRectangle (panel, 7);
            const auto area = panel.toNearestInt();

            // PRESSURE: the breath pressure driving the loudest voice, as a
            // share of a full breath (the Breath dial at 100%, played at full
            // velocity, reaches 84%; breath controller and aftertouch add more).
            const float pressure = juce::jmax (0.0f, engine.uiBreath.load());
            constexpr std::array<GaugeMark, 4> percentMarks {{ { 0.0f, "0" }, { 1.0f / 3.0f, "50" },
                                                               { 2.0f / 3.0f, "100" }, { 1.0f, "150" } }};
            paintGauge (graphics, { area.getX() + 13, area.getY() + 8, 110, 108 }, pressure / 1.5f,
                        percentMarks, 15, "PRESSURE", juce::String (juce::roundToInt (pressure * 100.0f)) + "%",
                        juce::Colour (0xff1F8F6C));

            // OUTPUT: the peak of what leaves the plug-in, in dB below full scale.
            constexpr float bottomDb = -60.0f;
            const float outputDb = juce::Decibels::gainToDecibels (engine.uiOutput.load(), -100.0f);
            constexpr std::array<GaugeMark, 4> dbMarks {{ { 0.0f, "-60" }, { 1.0f / 3.0f, "-40" },
                                                          { 2.0f / 3.0f, "-20" }, { 1.0f, "0" } }};
            paintGauge (graphics, { area.getX() + 132, area.getY() + 8, 110, 108 },
                        (outputDb - bottomDb) / -bottomDb, dbMarks, 12, "OUTPUT",
                        outputDb <= bottomDb ? juce::String ("< -60 dB")
                                             : juce::String (juce::roundToInt (outputDb)) + " dB",
                        juce::Colour (0xffB8791C));

            paintScope (graphics, { area.getX() + 13, area.getY() + 124, area.getWidth() - 26, area.getHeight() - 133 });
        }

        struct GaugeMark { float position; const char* name; };

        // A dial whose needle sweeps three quarters of a turn, from lower
        // left over the top to lower right. `position` is 0 to 1 along the
        // scale; `steps` is how many equal ticks the scale has between its
        // ends. The numbers stand outside the dial and the name and reading
        // below it, so the needle can never point through any of them.
        void paintGauge (juce::Graphics& graphics, juce::Rectangle<int> cell, float position,
                         const std::array<GaugeMark, 4>& marks, int steps,
                         const char* name, const juce::String& reading, juce::Colour needle)
        {
            constexpr float radius = 38.0f;
            constexpr float sweep = juce::MathConstants<float>::pi * 1.5f;
            const juce::Point<float> centre ((float) cell.getCentreX(), (float) cell.getY() + 46.0f);
            const juce::Colour face (0xffD8D1B7), ink (0xff263036), label (0xffBECAC2);
            const auto direction = [] (float along)
            {
                const float angle = -sweep * .5f + juce::jlimit (0.0f, 1.0f, along) * sweep;   // from straight up, clockwise
                return juce::Point<float> (std::sin (angle), -std::cos (angle));
            };

            graphics.setColour (face);
            graphics.fillEllipse (centre.x - radius, centre.y - radius, radius * 2.0f, radius * 2.0f);
            graphics.setColour (juce::Colour (0xff27363A));
            graphics.drawEllipse (centre.x - radius + 2.0f, centre.y - radius + 2.0f,
                                  radius * 2.0f - 4.0f, radius * 2.0f - 4.0f, 4);

            // Ticks: a short one at every step, a long one at each numbered mark.
            graphics.setColour (ink.withAlpha (.7f));
            for (int step = 0; step <= steps; ++step)
            {
                const auto way = direction ((float) step / (float) steps);
                graphics.drawLine ({ centre + way * (radius - 9.0f), centre + way * (radius - 5.0f) }, 1.0f);
            }
            const juce::Font markFont (juce::FontOptions (10.0f));
            graphics.setFont (markFont);
            for (const auto& mark : marks)
            {
                const auto way = direction (mark.position);
                graphics.setColour (ink);
                graphics.drawLine ({ centre + way * (radius - 12.0f), centre + way * (radius - 5.0f) }, 1.8f);
                // The number stands just outside the dial, however wide it is.
                const float halfWidth = (float) juce::GlyphArrangement::getStringWidthInt (markFont, mark.name) * .5f + 1.0f;
                const float reach = radius + 3.0f + halfWidth * std::abs (way.x) + 6.0f * std::abs (way.y);
                graphics.setColour (label);
                graphics.drawText (mark.name,
                                   juce::Rectangle<float> (halfWidth * 2.0f + 2.0f, 12.0f).withCentre (centre + way * reach),
                                   juce::Justification::centred, false);
            }

            graphics.setColour (needle);
            graphics.drawLine ({ centre, centre + direction (position) * 24.0f }, 2.4f);
            graphics.setColour (ink);
            graphics.fillEllipse (centre.x - 5, centre.y - 5, 10, 10);

            graphics.setColour (label);
            graphics.setFont (juce::FontOptions (10.5f).withStyle ("Bold"));
            graphics.drawText (juce::String (name) + "  " + reading, cell.getX(), cell.getBottom() - 15, cell.getWidth(), 14,
                               juce::Justification::centred);
        }

        // The final left output, oldest on the left; the box is full scale
        // high and the trace cannot leave it.
        void paintScope (juce::Graphics& graphics, juce::Rectangle<int> area)
        {
            auto captions = area.removeFromTop (13);
            graphics.setColour (juce::Colour (0xffBECAC2));
            graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            graphics.drawText ("OUTPUT WAVE", captions, juce::Justification::centredLeft);
            const double rate = engine.getSampleRate() > 0.0 ? engine.getSampleRate() : 48000.0;
            const int milliseconds = juce::roundToInt ((double) BreathEngineProcessor::scopeSize * 8.0 * 1000.0 / rate);
            graphics.setColour (juce::Colour (0xff8FA39F));
            graphics.setFont (juce::FontOptions (10.0f));
            graphics.drawText ("last " + juce::String (milliseconds) + " ms, +/-1.0", captions,
                               juce::Justification::centredRight);
            area.removeFromTop (2);

            const auto box = area.toFloat();
            graphics.setColour (juce::Colour (0xff020708));
            graphics.fillRoundedRectangle (box, 3);
            graphics.setColour (juce::Colour (0xff8FA39F).withAlpha (.18f));
            graphics.drawHorizontalLine ((int) box.getCentreY(), box.getX() + 1.0f, box.getRight() - 1.0f);
            juce::Path path;
            const auto write = (unsigned int) engine.uiScopeWrite.load();
            for (int point = 0; point < BreathEngineProcessor::scopeSize; ++point)
            {
                const auto index = (size_t) ((write + (unsigned int) point)
                                             % (unsigned int) BreathEngineProcessor::scopeSize);
                const float x = box.getX() + (float) point * box.getWidth()
                              / (float) (BreathEngineProcessor::scopeSize - 1);
                const float sample = juce::jlimit (-1.0f, 1.0f, engine.uiScope[index].load());
                const float y = box.getCentreY() - sample * box.getHeight() * .46f;
                if (point == 0) path.startNewSubPath (x, y); else path.lineTo (x, y);
            }
            graphics.saveState();
            graphics.reduceClipRegion (area);
            graphics.setColour (juce::Colour (0xff65E0C4).withAlpha (.22f));
            graphics.strokePath (path, juce::PathStrokeType (4));
            graphics.setColour (juce::Colour (0xff9FF8D9));
            graphics.strokePath (path, juce::PathStrokeType (1));
            graphics.restoreState();
        }

        juce::String modelName() const
        {
            static constexpr std::array<const char*, 5> names {{
                "OPEN JET / FLUTE", "SINGLE REED / CLARINET", "CURVED REED / SAX",
                "LIP VALVE / BRASS", "HYBRID: FLUTE JET, SAX REED AND BRASS LIPS BLENDED"
            }};
            return names[(size_t) juce::jlimit (0, 4, engine.uiModel.load())];
        }

        void paintCards (juce::Graphics& graphics)
        {
            const std::array<std::pair<juce::Rectangle<int>, const char*>, 3> cards {{
                {sourceCard,"BREATH, MOUTHPIECE AND TUBE"}, {gestureCard,"ENVELOPE, GROWL AND VIBRATO"},
                {finishCard,"TONE, ROOM AND OUTPUT"}
            }};
            for (const auto& [bounds, title] : cards)
            {
                auto area = bounds.toFloat();
                graphics.setColour (juce::Colours::black.withAlpha (.34f));
                graphics.fillRoundedRectangle (area.translated (0, 3), 8);
                graphics.setGradientFill ({ juce::Colour (0xff233036), area.getX(), area.getY(),
                                            juce::Colour (0xff11181B), area.getX(), area.getBottom(), false });
                graphics.fillRoundedRectangle (area, 8);
                graphics.setColour (juce::Colour (0xff52676C));
                graphics.drawRoundedRectangle (area, 8, 1);
                graphics.setColour (juce::Colour (0xffE8BD65));
                graphics.setFont (juce::FontOptions (12).withStyle ("Bold"));
                graphics.drawText (title, bounds.getX() + 13, bounds.getY() + 8,
                                   bounds.getWidth() - 26, 18, juce::Justification::centredLeft);
            }
            graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            for (const auto& [id, knob] : knobs)
            {
                juce::ignoreUnused (id);
                graphics.setColour (juce::Colour (0xffBECAC2));
                graphics.drawFittedText (knob.label, knob.labelArea.expanded (4, 0), juce::Justification::centred, 1, 1.0f);
            }
        }

        BreathEngineProcessor& engine;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF brass, mint, coral, sky;
        juce::ComboBox modelBox, modeBox, pitchBox;
        std::unique_ptr<ComboAttachment> modelAttachment, modeAttachment, pitchAttachment;
        std::map<juce::String, Knob> knobs;
        juce::Rectangle<int> machineArea, sourceCard, gestureCard, finishCard;
        std::atomic<float>* modelValue = nullptr;
        float flow = 0.0f;              // how far the air in the tube has moved
        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BreathEngineEditor)
    };
}
