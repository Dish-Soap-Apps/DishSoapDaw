#pragma once

#include "ElectricGarden.h"
#include "core/PluginUI.h"

#include <map>

namespace dishsoap
{
    class ElectricGardenEditor final : public juce::AudioProcessorEditor,
                                       private juce::Timer
    {
    public:
        explicit ElectricGardenEditor (ElectricGardenProcessor& processorToUse)
            : AudioProcessorEditor (processorToUse), garden (processorToUse), state (processorToUse.getState())
        {
            green.arc = juce::Colour (0xff7BE495);
            amber.arc = juce::Colour (0xffF0B45B);
            copper.arc = juce::Colour (0xffD47B58);
            cyan.arc = juce::Colour (0xff69D8E7);

            configureChoice (modelBox, { "TINE", "REED", "CLAV" });
            configureChoice (ampBox, { "DIRECT", "SUITCASE", "COMBO" });
            modelAttachment = std::make_unique<ComboAttachment> (state, "model", modelBox);
            ampAttachment = std::make_unique<ComboAttachment> (state, "amp", ampBox);
            modelBox.setTooltip ("Mechanism: what the hammers strike - tines (bell-like electric piano), "
                                 "reeds (reedy electric piano) or strings (clavinet)");
            ampBox.setTooltip ("Amplifier: Direct is the clean pickup signal; Suitcase and Combo are two speaker cabinets");

            addKnobs ({
                {"hardness","HAMMER HARDNESS",&amber},{"pickupPosition","PICKUP POSITION",&copper},
                {"pickupDistance","PICKUP DISTANCE",&copper},{"bark","BARK",&amber},
                {"bell","BELL",&cyan},{"damper","DAMPER",&green},
                {"decay","DECAY",&green},{"release","RELEASE",&green},
                {"keyNoise","KEY NOISE",&amber},{"releaseNoise","RELEASE NOISE",&amber},
                {"sympathy","SYMPATHETIC RESONANCE",&cyan},{"velocityCurve","VELOCITY CURVE",&green},
                {"tone","TONE",&cyan},{"drive","AMP DRIVE",&copper},
                {"tremoloRate","TREMOLO RATE",&green},{"tremoloDepth","TREMOLO DEPTH",&green},
                {"stereoPhase","TREMOLO STEREO PHASE",&cyan},{"chorus","CHORUS",&cyan},
                {"room","ROOM",&amber},{"width","WIDTH",&cyan},{"output","OUTPUT",&amber}
            });
            showUnits();
            const auto tip = [this] (const char* id, const char* text) { knobs.at (id).slider->setTooltip (text); };
            tip ("hardness", "Hammer hardness: harder hammers give a brighter, sharper attack");
            tip ("pickupPosition", "Pickup position: where along the tines the pickups sit; it changes which overtones are heard");
            tip ("pickupDistance", "Pickup distance: closer pickups give a louder, rougher, more bell-like tone");
            tip ("bark", "Bark: the growl a hard-played note gets as the pickup overdrives");
            tip ("bell", "Bell: lifts the upper overtones for a bell-like shimmer");
            tip ("damper", "Damper: how firmly the dampers stop a note when you let go");
            tip ("decay", "Decay: how long a held note rings before it dies away");
            tip ("release", "Release: how long a note takes to stop after you let go");
            tip ("keyNoise", "Key noise: the knock of the key and hammer at the start of each note");
            tip ("releaseNoise", "Release noise: the soft thud of the damper as a key comes back up");
            tip ("sympathy", "Sympathetic resonance: other tines ringing along quietly with the notes you play");
            tip ("velocityCurve", "Velocity curve: above zero, soft playing comes out louder (a light touch); "
                                  "below zero, you have to play harder for the same level");
            tip ("tone", "Tone: the amplifier's treble; lower it for a darker sound");
            tip ("drive", "Amp drive: how hard the amplifier is pushed, for warmth and grit");
            tip ("tremoloRate", "Tremolo rate: how fast the tremolo pulses");
            tip ("tremoloDepth", "Tremolo depth: how strongly the tremolo pulses");
            tip ("stereoPhase", "Tremolo stereo phase: how far apart the left and right tremolo pulses are; "
                                "180 degrees bounces the sound from side to side");
            tip ("chorus", "Chorus: a gentle chorus shimmer");
            tip ("room", "Room: how much room reverb is heard");
            tip ("width", "Width: how wide the sound spreads across left and right");
            tip ("output", "Output: the final level");
            setSize (1180, 760);
            startTimerHz (30);
        }

        ~ElectricGardenEditor() override
        {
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
            paintMechanism (graphics);
            paintControlCards (graphics);
        }

        void resized() override
        {
            const auto bounds = getLocalBounds();
            modelBox.setBounds (bounds.getWidth() - 340, 22, 142, 36);
            ampBox.setBounds (bounds.getWidth() - 184, 22, 142, 36);

            mechanismArea = { 32, 86, bounds.getWidth() - 64, 278 };
            const int top = 384;
            const int gap = 14;
            const int cardWidth = (bounds.getWidth() - 64 - gap * 2) / 3;
            mechanicsCard = { 32, top, cardWidth, 338 };
            pickupCard = { mechanicsCard.getRight() + gap, top, cardWidth, 338 };
            cabinetCard = { pickupCard.getRight() + gap, top,
                            bounds.getWidth() - 32 - (pickupCard.getRight() + gap), 338 };

            layoutKnobs (mechanicsCard.reduced (12).withTrimmedTop (28),
                         { "hardness", "damper", "decay", "release", "keyNoise", "releaseNoise", "velocityCurve" }, 4);
            layoutKnobs (pickupCard.reduced (12).withTrimmedTop (28),
                         { "pickupPosition", "pickupDistance", "bark", "bell", "sympathy", "tone", "drive" }, 4);
            layoutKnobs (cabinetCard.reduced (12).withTrimmedTop (28),
                         { "tremoloRate", "tremoloDepth", "stereoPhase", "chorus", "room", "width", "output" }, 4);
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

        struct KnobSpec
        {
            const char* id;
            const char* label;
            juce::LookAndFeel* look;
        };

        void timerCallback() override { repaint(); }

        void configureChoice (juce::ComboBox& box, std::initializer_list<const char*> names)
        {
            for (auto* name : names) box.addItem (name, box.getNumItems() + 1);
            box.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff18231B));
            box.setColour (juce::ComboBox::textColourId, juce::Colour (0xffEADDBA));
            box.setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff59705D));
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
                knob.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 76, 14);
                knob.slider->setColour (juce::Slider::textBoxTextColourId, juce::Colour (0xffBFD1BD));
                knob.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
                knob.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
                knob.slider->setTooltip (juce::String (spec.label).toLowerCase());
                addAndMakeVisible (*knob.slider);
                knob.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                    state, spec.id, *knob.slider);
                knobs.emplace (spec.id, std::move (knob));
            }
        }

        // Every read-out says what its number is. Called once the attachments
        // exist: they install their own text functions.
        void showUnits()
        {
            for (const auto* id : { "hardness", "pickupPosition", "pickupDistance", "bark", "bell",
                                    "damper", "keyNoise", "releaseNoise", "sympathy", "velocityCurve",
                                    "drive", "tremoloDepth", "chorus", "room", "width" })
                pui::showAsPercent (*knobs.at (id).slider);
            pui::showUnit (*knobs.at ("decay").slider, " s");
            pui::showUnit (*knobs.at ("release").slider, " s");
            pui::showAsFrequency (*knobs.at ("tone").slider);
            pui::showUnit (*knobs.at ("tremoloRate").slider, " Hz");
            pui::showUnit (*knobs.at ("stereoPhase").slider, juce::String (juce::CharPointer_UTF8 ("\xc2\xb0")));
            pui::showUnit (*knobs.at ("output").slider, " dB");
        }

        void layoutKnobs (juce::Rectangle<int> area, std::initializer_list<const char*> ids, int columns)
        {
            const int rows = ((int) ids.size() + columns - 1) / columns;
            const int cellWidth = area.getWidth() / columns;
            const int cellHeight = area.getHeight() / rows;
            int index = 0;
            for (auto* id : ids)
            {
                auto& knob = knobs.at (id);
                const int column = index % columns;
                const int row = index / columns;
                auto cell = juce::Rectangle<int> (area.getX() + column * cellWidth,
                                                  area.getY() + row * cellHeight,
                                                  cellWidth, cellHeight);
                // The name (one or two lines, sitting on the dial), the dial
                // and its read-out, kept together and centred in the cell.
                const int dial = juce::jlimit (pui::knobgrid::dial, 72,
                                               juce::jmin (cellWidth - 12, cellHeight - 26 - 16 - pui::knobgrid::rowGap));
                auto stack = cell.withSizeKeepingCentre (cellWidth, 26 + dial + 16);
                knob.labelArea = stack.removeFromTop (26);
                knob.slider->setBounds (stack.reduced (2, 0));
                ++index;
            }
        }

        void paintBackground (juce::Graphics& graphics)
        {
            auto bounds = getLocalBounds().toFloat();
            graphics.setGradientFill ({ juce::Colour (0xff111A14), bounds.getX(), bounds.getY(),
                                        juce::Colour (0xff070B09), bounds.getX(), bounds.getBottom(), false });
            graphics.fillRect (bounds);
            graphics.setColour (juce::Colour (0xff7BE495).withAlpha (.035f));
            for (int y = 18; y < getHeight(); y += 24)
                for (int x = 18; x < getWidth(); x += 24)
                    graphics.fillEllipse ((float) x, (float) y, 1.2f, 1.2f);
            graphics.setColour (juce::Colour (0xff5A3424));
            graphics.fillRect (0, 67, getWidth(), 5);
            graphics.setColour (juce::Colour (0xffB16B42).withAlpha (.5f));
            graphics.fillRect (0, 67, getWidth(), 1);
        }

        void paintHeader (juce::Graphics& graphics)
        {
            graphics.setColour (juce::Colour (0xffF2DCA8));
            graphics.setFont (juce::FontOptions (27).withStyle ("Bold"));
            graphics.drawText ("ELECTRIC GARDEN", 32, 17, 380, 31, juce::Justification::centredLeft);
            graphics.setColour (juce::Colour (0xff82C796));
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("ELECTROMECHANICAL GLASSHOUSE  //  MODEL EG-73",
                               34, 48, 430, 14, juce::Justification::centredLeft);
            graphics.setColour (juce::Colour (0xffA6B9A7));
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("MECHANISM", modelBox.getX(), 10, modelBox.getWidth(), 12,
                               juce::Justification::centredLeft);
            graphics.drawText ("AMPLIFIER", ampBox.getX(), 10, ampBox.getWidth(), 12,
                               juce::Justification::centredLeft);
        }

        void paintMechanism (juce::Graphics& graphics)
        {
            auto area = mechanismArea.toFloat();
            graphics.setColour (juce::Colours::black.withAlpha (.38f));
            graphics.fillRoundedRectangle (area.translated (0, 3), 11);
            graphics.setGradientFill ({ juce::Colour (0xff52311F), area.getX(), area.getY(),
                                        juce::Colour (0xff241914), area.getX(), area.getBottom(), false });
            graphics.fillRoundedRectangle (area, 11);
            graphics.setColour (juce::Colour (0xffB77B4E).withAlpha (.62f));
            graphics.drawRoundedRectangle (area, 11, 1.4f);

            auto inner = area.reduced (18, 18);
            auto scope = inner.removeFromRight (255);
            inner.removeFromRight (14);
            graphics.setColour (juce::Colour (0xff101712));
            graphics.fillRoundedRectangle (inner, 7);
            graphics.setColour (juce::Colour (0xff0A100C));
            graphics.fillRoundedRectangle (scope, 7);

            const int mechanism = juce::jlimit (0, 2, garden.uiModel.load());
            const std::array<juce::Colour, 3> mechanismColours {
                juce::Colour (0xff77DDF0), juce::Colour (0xffF0A05B), juce::Colour (0xffD7CB7A)
            };
            const auto mechanismColour = mechanismColours[(size_t) mechanism];

            // The notes that are ringing, read from the voices themselves:
            // by note for the keyboard, by note name for the twelve tines.
            std::array<float, 128> noteEnergy {};
            std::array<float, 12> nameEnergy {};
            for (size_t voice = 0; voice < (size_t) ElectricGardenProcessor::numVoices; ++voice)
            {
                const int note = garden.uiVoiceNote[voice].load (std::memory_order_relaxed) - 1;
                if (note < 0 || note > 127) continue;
                const float energy = juce::jlimit (0.0f, 1.0f, garden.uiVoiceEnergy[voice].load (std::memory_order_relaxed));
                noteEnergy[(size_t) note] = juce::jmax (noteEnergy[(size_t) note], energy);
                nameEnergy[(size_t) (note % 12)] = juce::jmax (nameEnergy[(size_t) (note % 12)], energy);
            }

            paintTines (graphics, inner, mechanism, mechanismColour, nameEnergy);
            paintKeyboard (graphics, inner, mechanismColour, noteEnergy);
            paintScopes (graphics, scope, mechanismColour);
        }

        // Twelve tines (or reeds, or strings), one for each note name: a note
        // in any octave swings its own. The hammer's reach, the swing and the
        // glow at the pickup all follow how strongly that note is ringing; at
        // rest nothing moves. The pickups sit where Pickup Pos puts them.
        void paintTines (juce::Graphics& graphics, juce::Rectangle<float> inner, int mechanism,
                         juce::Colour mechanismColour, const std::array<float, 12>& nameEnergy)
        {
            static constexpr const char* partNames[] { "TINES", "REEDS", "STRINGS" };
            static constexpr const char* noteNames[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            graphics.saveState();
            graphics.reduceClipRegion (inner.toNearestInt());

            graphics.setColour (juce::Colour (0xffA8B9A9));
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText (juce::String ("12 ") + partNames[mechanism]
                               + ", ONE FOR EACH NOTE NAME IN ANY OCTAVE  //  SWING = HOW STRONGLY IT RINGS",
                               (int) inner.getX() + 10, (int) inner.getY() + 5, (int) inner.getWidth() - 20, 14,
                               juce::Justification::centredLeft);

            const float pickupPositionValue = juce::jlimit (0.0f, 1.0f, state.getRawParameterValue ("pickupPosition")->load());
            const float pickupX = inner.getX() + 84.0f + pickupPositionValue * (inner.getWidth() - 142.0f);
            const float rowTop = inner.getY() + 30.0f, rowStep = 12.6f;
            const float tineStart = inner.getX() + 66.0f, tineEnd = inner.getRight() - 18.0f;
            for (int row = 0; row < 12; ++row)
            {
                const int name = 11 - row;                       // B at the top, C at the bottom
                const float energy = nameEnergy[(size_t) name];
                const float y = rowTop + (float) row * rowStep;
                graphics.setColour (juce::Colour (0xffA8B9A9).withAlpha (energy > .02f ? 1.0f : .6f));
                graphics.setFont (juce::FontOptions (10));
                graphics.drawText (noteNames[name], (int) inner.getX() + 4, (int) y - 6, 24, 12,
                                   juce::Justification::centredRight);
                const float hammerX = inner.getX() + 33.0f + energy * 23.0f;
                graphics.setColour (juce::Colour (0xffE7D6B6).withAlpha (.72f));
                graphics.fillRoundedRectangle (hammerX, y - 4, 28, 8, 3);
                graphics.setColour (mechanismColour.withAlpha (.42f + energy * .58f));
                if (mechanism == 1)
                {
                    juce::Path reed;
                    reed.startNewSubPath (tineStart, y);
                    reed.quadraticTo (pickupX - 16, y - energy * 6, tineEnd, y);
                    graphics.strokePath (reed, juce::PathStrokeType (2.5f));
                }
                else
                {
                    graphics.drawLine (tineStart, y, tineEnd, y - energy * (mechanism == 2 ? 4.0f : 6.0f),
                                       mechanism == 2 ? 1.2f : 2.0f);
                }
                graphics.setColour (mechanismColour.withAlpha (.10f + energy * .30f));
                graphics.fillEllipse (pickupX - 12, y - 7, 24, 14);
                graphics.setColour (juce::Colour (0xffD98653));
                graphics.drawEllipse (pickupX - 8, y - 5, 16, 10, 1.1f);
            }
            graphics.setColour (juce::Colour (0xffD98653));
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            const float labelX = juce::jlimit (inner.getX() + 4.0f, inner.getRight() - 84.0f, pickupX - 40.0f);
            graphics.drawText ("PICKUPS", (int) labelX, (int) (rowTop + 11.0f * rowStep) + 9, 80, 12,
                               juce::Justification::centred);
            graphics.restoreState();
        }

        // A real keyboard, E1 to E7 (73 keys), every C named. A key lights
        // while its own note rings. Notes beyond either end light the arrow
        // at that end.
        void paintKeyboard (juce::Graphics& graphics, juce::Rectangle<float> inner,
                            juce::Colour mechanismColour, const std::array<float, 128>& noteEnergy)
        {
            static constexpr bool isBlack[12] { false, true, false, true, false, false, true, false, true, false, true, false };
            constexpr int lowest = 28, highest = 100;
            auto keyboard = inner.withTrimmedTop (inner.getHeight() - 45.0f).reduced (10, 2);
            graphics.saveState();
            graphics.reduceClipRegion (keyboard.toNearestInt());
            const auto lowArrow = keyboard.removeFromLeft (12.0f);
            const auto highArrow = keyboard.removeFromRight (12.0f);

            int whiteCount = 0;
            for (int note = lowest; note <= highest; ++note)
                if (! isBlack[note % 12]) ++whiteCount;
            const float whiteWidth = keyboard.getWidth() / (float) whiteCount;

            int white = 0;
            graphics.setFont (juce::FontOptions (10));
            for (int note = lowest; note <= highest; ++note)
            {
                if (isBlack[note % 12]) continue;
                const float energy = noteEnergy[(size_t) note];
                const float x = keyboard.getX() + (float) white * whiteWidth;
                auto keyArea = juce::Rectangle<float> (x, keyboard.getY() + energy * 3.0f,
                                                       whiteWidth - 1, keyboard.getHeight() - energy * 3.0f);
                graphics.setGradientFill ({ juce::Colour (0xffF1E8D4).interpolatedWith (mechanismColour, energy * .85f),
                                            keyArea.getX(), keyArea.getY(),
                                            juce::Colour (0xffB6AD99).interpolatedWith (mechanismColour, energy * .55f),
                                            keyArea.getX(), keyArea.getBottom(), false });
                graphics.fillRoundedRectangle (keyArea, 2);
                if (note % 12 == 0)
                {
                    graphics.setColour (juce::Colour (0xff3A332A));
                    graphics.drawText (juce::MidiMessage::getMidiNoteName (note, true, true, 3),
                                       juce::Rectangle<float> (x - 2.0f, keyboard.getBottom() - 13.0f, whiteWidth + 3.0f, 12.0f),
                                       juce::Justification::centred);
                }
                ++white;
            }
            white = 0;
            for (int note = lowest; note <= highest; ++note)
            {
                if (! isBlack[note % 12]) { ++white; continue; }
                // A black key sits on the join after the white keys below it.
                const float energy = noteEnergy[(size_t) note];
                const float width = whiteWidth * .56f;
                auto keyArea = juce::Rectangle<float> (keyboard.getX() + (float) white * whiteWidth - width * .5f,
                                                       keyboard.getY(), width,
                                                       keyboard.getHeight() * .60f - energy * 2.0f);
                graphics.setGradientFill ({ juce::Colour (0xff263029).interpolatedWith (mechanismColour, energy * .9f),
                                            keyArea.getX(), keyArea.getY(),
                                            juce::Colour (0xff080C09).interpolatedWith (mechanismColour, energy * .6f),
                                            keyArea.getX(), keyArea.getBottom(), false });
                graphics.fillRoundedRectangle (keyArea, 2);
                graphics.setColour (juce::Colour (0xff667268));
                graphics.drawRoundedRectangle (keyArea, 2, .7f);
            }

            float below = 0.0f, above = 0.0f;
            for (int note = 0; note < lowest; ++note)        below = juce::jmax (below, noteEnergy[(size_t) note]);
            for (int note = highest + 1; note < 128; ++note) above = juce::jmax (above, noteEnergy[(size_t) note]);
            const auto arrow = [&] (juce::Rectangle<float> box, bool pointsLeft, float energy)
            {
                const float cx = box.getCentreX() + (pointsLeft ? -1.0f : 1.0f), cy = box.getCentreY();
                juce::Path shape;
                if (pointsLeft) shape.addTriangle (cx + 3.5f, cy - 7.0f, cx + 3.5f, cy + 7.0f, cx - 4.0f, cy);
                else            shape.addTriangle (cx - 3.5f, cy - 7.0f, cx - 3.5f, cy + 7.0f, cx + 4.0f, cy);
                graphics.setColour (juce::Colour (0xff3A473D).interpolatedWith (mechanismColour, energy));
                graphics.fillPath (shape);
            };
            arrow (lowArrow, true, below);
            arrow (highArrow, false, above);
            graphics.restoreState();
        }

        // Two waveforms on one clock: the signal as it leaves the pickups
        // (before chorus, tremolo, amplifier and room), and the output. Under
        // them, the level of each on a dB scale.
        void paintScopes (juce::Graphics& graphics, juce::Rectangle<float> scope, juce::Colour mechanismColour)
        {
            graphics.saveState();
            graphics.reduceClipRegion (scope.toNearestInt());
            auto panel = scope.toNearestInt().reduced (10);
            const juce::Colour caption (0xffA8B9A9);

            auto head = panel.removeFromTop (14);
            const int voices = garden.uiActiveVoices.load();
            const int shownMs = juce::roundToInt (ElectricGardenProcessor::scopeSize * 8.0
                                                  / juce::jmax (8000.0, garden.getSampleRate()) * 1000.0);
            graphics.setColour (caption);
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText (juce::String (voices) + (voices == 1 ? " VOICE" : " VOICES"), head,
                               juce::Justification::centredLeft);
            graphics.drawText ("LAST " + juce::String (shownMs) + " ms", head, juce::Justification::centredRight);

            const int write = garden.uiScopeWrite.load();
            const auto lane = [&] (juce::Rectangle<int> whole, juce::Colour colour, const char* name, const auto& data)
            {
                auto key = whole.removeFromTop (13);
                pui::legendKey (graphics, key, colour, name);
                graphics.setColour (juce::Colour (0xff7D8F80));
                graphics.setFont (juce::FontOptions (10));
                graphics.drawText ("top = -6 dB", key, juce::Justification::centredRight);
                const auto box = whole.toFloat();
                graphics.setColour (juce::Colour (0xff060A07));
                graphics.fillRoundedRectangle (box, 3);
                graphics.setColour (juce::Colour (0xff2E3D33));
                graphics.drawRoundedRectangle (box, 3, 1);
                graphics.fillRect (box.getX(), box.getCentreY(), box.getWidth(), 1.0f);

                graphics.saveState();
                graphics.reduceClipRegion (whole.reduced (1));
                juce::Path waveform;
                const float half = box.getHeight() * .5f - 2.0f;
                for (int index = 0; index < ElectricGardenProcessor::scopeSize; ++index)
                {
                    const auto source = (size_t) ((write + index) % ElectricGardenProcessor::scopeSize);
                    const float x = box.getX() + box.getWidth() * (float) index
                                                  / (float) (ElectricGardenProcessor::scopeSize - 1);
                    // Top and bottom of the lane are -6 dB (half of full scale).
                    const float y = box.getCentreY()
                                  - juce::jlimit (-1.0f, 1.0f, data[source].load (std::memory_order_relaxed) * 2.0f) * half;
                    if (index == 0) waveform.startNewSubPath (x, y); else waveform.lineTo (x, y);
                }
                graphics.setColour (colour);
                graphics.strokePath (waveform, juce::PathStrokeType (1.4f));
                graphics.restoreState();
            };
            lane (panel.removeFromTop (75), mechanismColour, "Pickup signal, before the amp", garden.uiPickupScope);
            panel.removeFromTop (4);
            lane (panel.removeFromTop (75), pui::after, "Output", garden.uiScope);
            panel.removeFromTop (6);

            const auto toDb = [] (float gain) { return juce::Decibels::gainToDecibels (gain, -100.0f); };
            const auto meter = [&] (juce::Rectangle<int> row, juce::Colour colour, const char* name, float level)
            {
                graphics.setColour (caption);
                graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
                graphics.drawText (name, row.removeFromLeft (50), juce::Justification::centredLeft);
                graphics.setFont (juce::FontOptions (10));
                graphics.drawText (level > .001f ? juce::String (toDb (level), 1) + " dB" : juce::String ("silent"),
                                   row.removeFromRight (52), juce::Justification::centredRight);
                const auto bar = row.toFloat().reduced (0.0f, 3.0f);
                graphics.setColour (juce::Colour (0xff243229));
                graphics.fillRoundedRectangle (bar, 3);
                const float filled = juce::jlimit (0.0f, 1.0f, (toDb (level) + 60.0f) / 60.0f);
                if (filled > 0.0f)
                {
                    graphics.setColour (colour);
                    graphics.fillRoundedRectangle (bar.withWidth (juce::jmax (3.0f, bar.getWidth() * filled)), 3);
                }
            };
            meter (panel.removeFromTop (14), mechanismColour, "PICKUP", garden.uiPickupEnergy.load());
            meter (panel.removeFromTop (14), pui::after, "OUTPUT", garden.uiOutputLevel.load());
            auto scale = panel.removeFromTop (12);
            scale.removeFromLeft (50);
            scale.removeFromRight (52);
            graphics.setColour (juce::Colour (0xff7D8F80));
            graphics.setFont (juce::FontOptions (10));
            graphics.drawText ("-60", scale, juce::Justification::centredLeft);
            graphics.drawText ("-30", scale, juce::Justification::centred);
            graphics.drawText ("0 dB", scale, juce::Justification::centredRight);
            graphics.restoreState();
        }

        void paintControlCards (juce::Graphics& graphics)
        {
            paintCard (graphics, mechanicsCard, "HAMMER, DAMPER AND TOUCH", juce::Colour (0xffF0B45B));
            paintCard (graphics, pickupCard, "PICKUP, TONE AND DRIVE", juce::Colour (0xffD47B58));
            paintCard (graphics, cabinetCard, "TREMOLO, CHORUS, ROOM AND OUTPUT", juce::Colour (0xff7BE495));
            for (const auto& [id, knob] : knobs)
            {
                juce::ignoreUnused (id);
                graphics.setColour (juce::Colour (0xffAFC0AF));
                graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
                // 10 pt, never narrowed: a long name takes a second line, so
                // neighbouring names keep a clear gap between them.
                graphics.drawFittedText (knob.label, knob.labelArea.reduced (8, 0), juce::Justification::centredBottom, 2, 1.0f);
            }
        }

        static void paintCard (juce::Graphics& graphics, juce::Rectangle<int> card,
                               const juce::String& title, juce::Colour colour)
        {
            graphics.setColour (juce::Colour (0xff151C17));
            graphics.fillRoundedRectangle (card.toFloat(), 8);
            graphics.setColour (juce::Colour (0xff415145));
            graphics.drawRoundedRectangle (card.toFloat(), 8, 1);
            graphics.setColour (colour);
            graphics.fillRoundedRectangle ((float) card.getX() + 1, (float) card.getY() + 1,
                                           (float) card.getWidth() - 2, 3, 2);
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText (title, card.getX() + 12, card.getY() + 8,
                               card.getWidth() - 24, 14, juce::Justification::centredLeft);
        }

        ElectricGardenProcessor& garden; juce::TooltipWindow tooltipWindow { this, 600 };
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF green, amber, copper, cyan;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox modelBox, ampBox;
        std::unique_ptr<ComboAttachment> modelAttachment, ampAttachment;
        juce::Rectangle<int> mechanismArea, mechanicsCard, pickupCard, cabinetCard;
    };
}
