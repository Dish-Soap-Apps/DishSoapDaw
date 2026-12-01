#pragma once

#include "CabinetOfThings.h"
#include "core/PluginUI.h"

#include <map>
#include <memory>

namespace dishsoap
{
    class CabinetOfThingsEditor final : public juce::AudioProcessorEditor,
                                         private juce::Timer
    {
    public:
        explicit CabinetOfThingsEditor (CabinetOfThingsProcessor& processorToUse)
            : AudioProcessorEditor (processorToUse), cabinet (processorToUse), state (processorToUse.getState())
        {
            green.arc = juce::Colour (0xff70D7A2);
            gold.arc = juce::Colour (0xffE2B85C);
            copper.arc = juce::Colour (0xffD77B55);
            blue.arc = juce::Colour (0xff6EC6D9);
            configureChoice (modelBox, { "KALIMBA", "MARIMBA", "HANDPAN", "BELL", "HARP", "PREPARED" });
            configureChoice (pitchBox, { "2 ST", "12 ST", "24 ST", "48 ST" });
            modelAttachment = std::make_unique<ComboAttachment> (state, "model", modelBox);
            pitchAttachment = std::make_unique<ComboAttachment> (state, "pitchRange", pitchBox);
            addKnobs ({
                {"mallet","MALLET",&gold},{"strike","STRIKE POINT",&copper},
                {"material","MATERIAL",&gold},{"size","SIZE",&green},
                {"mechanics","HIT NOISE",&copper},{"attack","ATTACK",&green},
                {"velocityCurve","VELOCITY CURVE",&green},{"damping","DAMPING",&green},
                {"decay","DECAY",&gold},{"release","RELEASE",&green},
                {"body","BODY",&copper},{"buzz","BUZZ",&copper},{"sympathy","SYMPATHY",&blue},
                {"tone","TONE",&blue},{"drive","DRIVE",&copper},
                {"motionRate","MOTION RATE",&green},{"motionDepth","MOTION DEPTH",&green},
                {"room","ROOM",&gold},{"width","WIDTH",&blue},{"output","OUTPUT",&gold}
            });
            showUnits();
            showTooltips();
            setResizable (false, false);
            setSize (1180, 760);
            startTimerHz (30);
        }

        ~CabinetOfThingsEditor() override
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
            paintDisplayCabinet (graphics);
            paintCards (graphics);
        }

        void resized() override
        {
            modelBox.setBounds (813, 22, 172, 36);
            pitchBox.setBounds (999, 22, 143, 36);
            displayArea = { 28, 83, 1124, 282 };
            // The cards share one column width, so every dial is the same size
            // and the four-column cards are wider than the three-column one.
            const int top = 382, gap = 14, padding = 11;
            const int column = (getWidth() - 56 - gap * 2 - padding * 6) / 11;
            exciterCard = { 28, top, column * 4 + padding * 2, 350 };
            resonanceCard = { exciterCard.getRight() + gap, top, column * 3 + padding * 2, 350 };
            cabinetCard = { resonanceCard.getRight() + gap, top,
                            getWidth() - 28 - (resonanceCard.getRight() + gap), 350 };
            layoutKnobs (exciterCard.reduced (11).withTrimmedTop (29),
                {"mallet","strike","material","size","mechanics","attack","velocityCurve"}, 4);
            layoutKnobs (resonanceCard.reduced (11).withTrimmedTop (29),
                {"damping","decay","release","body","buzz","sympathy"}, 3);
            layoutKnobs (cabinetCard.reduced (11).withTrimmedTop (29),
                {"tone","drive","motionRate","motionDepth","room","width","output"}, 4);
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

        void timerCallback() override { repaint(); }

        void configureChoice (juce::ComboBox& box, std::initializer_list<const char*> names)
        {
            for (auto* name : names) box.addItem (name, box.getNumItems() + 1);
            box.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff181713));
            box.setColour (juce::ComboBox::textColourId, juce::Colour (0xffF0DCAC));
            box.setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff756445));
            box.setColour (juce::ComboBox::arrowColourId, juce::Colour (0xffD7A94F));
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
                knob.slider->setColour (juce::Slider::textBoxTextColourId, juce::Colour (0xffCFCCBA));
                knob.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
                knob.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
                knob.slider->setTooltip (spec.label);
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
            for (const auto* id : { "mallet", "strike", "material", "size", "mechanics", "velocityCurve",
                                    "damping", "body", "buzz", "sympathy", "drive", "motionDepth",
                                    "room", "width" })
                pui::showAsPercent (*knobs.at (id).slider);
            for (const auto* id : { "attack", "decay", "release" })
                pui::showUnit (*knobs.at (id).slider, " s");
            pui::showAsFrequency (*knobs.at ("tone").slider);
            pui::showUnit (*knobs.at ("motionRate").slider, " Hz");
            pui::showUnit (*knobs.at ("output").slider, " dB");
        }

        static constexpr int labelHeight = 15, valueHeight = 14;

        // What each dial does, in plain words.
        void showTooltips()
        {
            const std::pair<const char*, const char*> tips[] {
                { "mallet", "Mallet hardness: soft gives a round, dull hit; hard a short, bright one." },
                { "strike", "Where the object is struck. It changes which overtones ring." },
                { "material", "How stiff the material is. Higher stretches the overtones away from the "
                              "note, for a more metallic sound." },
                { "size", "How big the object is: bigger rings longer and sounds fuller." },
                { "mechanics", "The noise of the mechanism: the click of each hit and the clatter when "
                               "you let go of a note." },
                { "attack", "How quickly the sound rises after the hit." },
                { "velocityCurve", "How the sound follows how hard you play. Above 0%, soft notes come out "
                                   "louder; below 0%, you must play harder for loud notes." },
                { "damping", "How much faster the high overtones die away than the low ones." },
                { "decay", "How long the object rings while the note is held." },
                { "release", "How long it keeps ringing after you let go of the note." },
                { "body", "The resonance of a body under the object, like a marimba's tubes." },
                { "buzz", "Buzz and rattle, like a loose part touching the object." },
                { "sympathy", "Sympathetic resonance: ringing that carries across into the room." },
                { "tone", "Brightness: a high-cut filter on the whole sound." },
                { "drive", "Saturation: rounds the peaks and thickens the sound." },
                { "motionRate", "How fast the object's tuning drifts." },
                { "motionDepth", "How far the object's tuning drifts. The mod wheel adds more." },
                { "room", "How much room sound is added." },
                { "width", "How wide the sound is between left and right." },
                { "output", "The level of everything the plug-in plays." },
            };
            for (const auto& [id, tip] : tips)
                knobs.at (id).slider->setTooltip (tip);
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
                auto cell = juce::Rectangle<int> (area.getX() + (index % columns) * cellWidth,
                                                  area.getY() + (index / columns) * cellHeight,
                                                  cellWidth, cellHeight);
                // The name, the dial and its read-out stay together in the
                // middle of the cell: no gap between a name and its dial.
                const int dial = juce::jmin (cellWidth - 6,
                                             cellHeight - labelHeight - valueHeight - pui::knobgrid::rowGap);
                auto stack = cell.withSizeKeepingCentre (cellWidth, labelHeight + dial + valueHeight);
                knob.labelArea = stack.removeFromTop (labelHeight);
                knob.slider->setBounds (stack.withSizeKeepingCentre (juce::jmax (dial, 80), stack.getHeight()));
                ++index;
            }
        }

        void paintBackground (juce::Graphics& graphics)
        {
            auto bounds = getLocalBounds().toFloat();
            graphics.setGradientFill ({ juce::Colour (0xff30271C), bounds.getX(), bounds.getY(),
                                        juce::Colour (0xff0C0D0B), bounds.getRight(), bounds.getBottom(), false });
            graphics.fillRect (bounds);
            graphics.setColour (juce::Colour (0xffD9B469).withAlpha (.035f));
            for (int y = 8; y < getHeight(); y += 7)
                graphics.drawHorizontalLine (y, 0.0f, (float) getWidth());
            graphics.setColour (juce::Colour (0xff080806));
            graphics.fillRect (0, 66, getWidth(), 6);
            graphics.setColour (juce::Colour (0xffB98A46));
            graphics.fillRect (0, 66, getWidth(), 1);
        }

        void paintHeader (juce::Graphics& graphics)
        {
            graphics.setColour (juce::Colour (0xffF0D28A));
            graphics.setFont (juce::FontOptions (27).withStyle ("Bold"));
            graphics.drawText ("CABINET OF THINGS", 28, 15, 430, 31, juce::Justification::centredLeft);
            graphics.setColour (juce::Colour (0xff79C99B));
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("MODAL CURIOSITIES  //  STRUCK, PLUCKED AND FOUND",
                               30, 47, 470, 13, juce::Justification::centredLeft);
            graphics.setColour (juce::Colour (0xffAFA58C));
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("OBJECT", modelBox.getX(), 9, modelBox.getWidth(), 13,
                               juce::Justification::centredLeft);
            graphics.drawText ("PITCH BEND RANGE", pitchBox.getX(), 9, pitchBox.getWidth(), 13,
                               juce::Justification::centredLeft);
            graphics.drawText ("VOICES " + juce::String (cabinet.uiActiveVoices.load()),
                               674, 27, 117, 18, juce::Justification::centredRight);
        }

        void paintDisplayCabinet (juce::Graphics& graphics)
        {
            auto area = displayArea.toFloat();
            graphics.setColour (juce::Colours::black.withAlpha (.45f));
            graphics.fillRoundedRectangle (area.translated (0, 4), 11);
            graphics.setGradientFill ({ juce::Colour (0xff694429), area.getX(), area.getY(),
                                        juce::Colour (0xff241A13), area.getRight(), area.getBottom(), false });
            graphics.fillRoundedRectangle (area, 11);
            graphics.setColour (juce::Colour (0xffC18D52).withAlpha (.72f));
            graphics.drawRoundedRectangle (area, 11, 1.5f);

            auto inside = area.reduced (18, 15);
            auto meter = inside.removeFromRight (232);
            inside.removeFromRight (14);
            graphics.setColour (juce::Colour (0xff080C0A));
            graphics.fillRoundedRectangle (inside, 6);
            graphics.setColour (juce::Colour (0xff070A08));
            graphics.fillRoundedRectangle (meter, 6);

            graphics.setColour (juce::Colour (0xff8B5B36));
            graphics.fillRect (inside.getX(), inside.getCentreY() - 4.0f, inside.getWidth(), 8.0f);
            graphics.setColour (juce::Colour (0xffD09A59).withAlpha (.55f));
            graphics.fillRect (inside.getX(), inside.getCentreY() - 4.0f, inside.getWidth(), 1.0f);
            paintObjects (graphics, inside, cabinet.uiModel.load());
            paintScope (graphics, meter.toNearestInt().reduced (12, 10));
        }

        void paintObjects (juce::Graphics& graphics, juce::Rectangle<float> area, int object)
        {
            const auto colour = objectColours[(size_t) juce::jlimit (0, 5, object)];
            const float shelfY[2] { area.getY() + area.getHeight() * .27f,
                                    area.getY() + area.getHeight() * .73f };
            for (int item = 0; item < 18; ++item)
            {
                const int row = item / 9, column = item % 9;
                const float energy = juce::jlimit (0.0f, 1.0f, cabinet.uiObjectEnergy[(size_t) item].load());
                const float x = area.getX() + 38.0f + (float) column * (area.getWidth() - 76.0f) / 8.0f;
                const float y = shelfY[row] - energy * 8.0f;
                graphics.setColour (colour.withAlpha (.08f + energy * .26f));
                graphics.fillEllipse (x - 25 - energy * 5, y - 25 - energy * 5,
                                      50 + energy * 10, 50 + energy * 10);
                if (object == 0)
                {
                    const float length = 26.0f + (float) ((column * 7 + row * 3) % 6) * 5.0f;
                    graphics.setGradientFill ({ colour.brighter (.24f), x - 6, y - length * .5f,
                                                colour.darker (.42f), x + 7, y + length * .5f, false });
                    graphics.fillRoundedRectangle (x - 7, y - length * .5f, 14, length, 4);
                }
                else if (object == 1)
                {
                    const float width = 32.0f + (float) ((column + row) % 4) * 5.0f;
                    graphics.setGradientFill ({ colour.brighter (.16f), x, y - 10,
                                                colour.darker (.38f), x, y + 10, false });
                    graphics.fillRoundedRectangle (x - width * .5f, y - 10, width, 20, 4);
                }
                else if (object == 2)
                {
                    graphics.setGradientFill ({ colour.brighter (.20f), x - 14, y - 16,
                                                colour.darker (.5f), x + 15, y + 16, true });
                    graphics.fillEllipse (x - 17, y - 17, 34, 34);
                    graphics.setColour (juce::Colour (0xff171713));
                    graphics.fillEllipse (x - 4, y - 4, 8, 8);
                }
                else if (object == 3)
                {
                    juce::Path bell;
                    bell.startNewSubPath (x - 16, y + 13);
                    bell.quadraticTo (x - 12, y - 17, x, y - 19);
                    bell.quadraticTo (x + 12, y - 17, x + 16, y + 13);
                    bell.closeSubPath();
                    graphics.setGradientFill ({ colour.brighter (.25f), x - 12, y - 10,
                                                colour.darker (.45f), x + 14, y + 12, false });
                    graphics.fillPath (bell);
                    graphics.fillEllipse (x - 3, y + 11, 6, 6);
                }
                else if (object == 4)
                {
                    graphics.setColour (juce::Colour (0xff8B5B36));
                    graphics.drawRoundedRectangle (x - 18, y - 21, 36, 43, 5, 3);
                    graphics.setColour (colour.withAlpha (.8f));
                    for (int string = 0; string < 5; ++string)
                        graphics.drawLine (x - 12.0f + (float) string * 6.0f, y - 17.0f,
                                           x - 12.0f + (float) string * 6.0f, y + 17.0f, 1.0f + energy);
                }
                else
                {
                    graphics.setColour (colour.withAlpha (.82f));
                    graphics.drawEllipse (x - 15, y - 15, 30, 30, 5);
                    graphics.setColour (juce::Colour (0xffB8A584));
                    graphics.drawLine (x - 18, y + 16, x + 16, y - 13, 3);
                    graphics.fillEllipse (x - 5, y - 5, 10, 10);
                }
                graphics.setColour (juce::Colours::white.withAlpha (.07f + energy * .32f));
                graphics.drawEllipse (x - 19, y - 19, 38, 38, 1);
            }
        }

        // The right-hand panel: the output's waveform, then four meters on
        // one dB scale. Each meter is a different thing, read from the
        // processor: the hit, the ringing modes, the room, the output.
        void paintScope (juce::Graphics& graphics, juce::Rectangle<int> area)
        {
            const juce::Colour caption (0xffC6B995), quiet (0xff9E9A83);

            auto captions = area.removeFromTop (13);
            graphics.setColour (caption);
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("OUTPUT WAVE", captions, juce::Justification::centredLeft);
            const double rate = cabinet.getSampleRate() > 0.0 ? cabinet.getSampleRate() : 48000.0;
            const int milliseconds = juce::roundToInt ((double) CabinetOfThingsProcessor::scopeSize * 8.0 * 1000.0 / rate);
            graphics.setColour (quiet);
            graphics.setFont (juce::FontOptions (10));
            graphics.drawText ("last " + juce::String (milliseconds) + " ms, +/-1.0", captions,
                               juce::Justification::centredRight);
            area.removeFromTop (3);

            const auto scopeBox = area.removeFromTop (68);
            const auto scope = scopeBox.toFloat();
            graphics.setColour (juce::Colour (0xff020503));
            graphics.fillRoundedRectangle (scope, 4);
            graphics.setColour (juce::Colour (0xff67E0A2).withAlpha (.14f));
            for (int line = 1; line < 4; ++line)
                graphics.drawHorizontalLine ((int) (scope.getY() + scope.getHeight() * (float) line / 4.0f),
                                             scope.getX(), scope.getRight());
            juce::Path path;
            const auto write = (unsigned int) cabinet.uiScopeWrite.load();
            for (int point = 0; point < CabinetOfThingsProcessor::scopeSize; ++point)
            {
                const auto index = (size_t) ((write + (unsigned int) point)
                                             % (unsigned int) CabinetOfThingsProcessor::scopeSize);
                const float x = scope.getX() + (float) point * scope.getWidth()
                    / (float) (CabinetOfThingsProcessor::scopeSize - 1);
                const float sample = juce::jlimit (-1.0f, 1.0f, cabinet.uiScope[index].load());
                const float y = scope.getCentreY() - sample * scope.getHeight() * .46f;
                if (point == 0) path.startNewSubPath (x, y); else path.lineTo (x, y);
            }
            graphics.saveState();
            graphics.reduceClipRegion (scopeBox);
            graphics.setColour (juce::Colour (0xff75EDAC).withAlpha (.24f));
            graphics.strokePath (path, juce::PathStrokeType (4));
            graphics.setColour (juce::Colour (0xffA4FFCC));
            graphics.strokePath (path, juce::PathStrokeType (1.1f));
            graphics.restoreState();
            area.removeFromTop (8);

            // The meters. -60 dB at the left of each bar, 0 dB at the right;
            // nothing is drawn for anything quieter, so silence is empty.
            constexpr int labelWidth = 56, rowHeight = 18;
            static constexpr float bottomDb = -60.0f;
            struct Meter { const char* name; float gain; juce::Colour colour; };
            const std::array<Meter, 4> meters {{
                { "STRIKE", cabinet.uiStrike.load (std::memory_order_relaxed), juce::Colour (0xffE2B85C) },
                { "MODES", cabinet.uiModes.load (std::memory_order_relaxed),
                  objectColours[(size_t) juce::jlimit (0, 5, cabinet.uiModel.load())] },
                { "ROOM", cabinet.uiRoom.load (std::memory_order_relaxed), juce::Colour (0xff6EC6D9) },
                { "OUTPUT", cabinet.uiOutputLevel.load(), pui::after }
            }};
            auto rows = area.removeFromTop (rowHeight * (int) meters.size());
            auto scale = area.removeFromTop (14);
            const auto bars = rows.withTrimmedLeft (labelWidth).toFloat();
            const auto xFor = [bars] (float db)
            {
                return bars.getX() + juce::jlimit (0.0f, 1.0f, (db - bottomDb) / -bottomDb) * bars.getWidth();
            };
            for (size_t index = 0; index < meters.size(); ++index)
            {
                auto row = rows.removeFromTop (rowHeight);
                graphics.setColour (caption);
                graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
                graphics.drawText (meters[index].name, row.removeFromLeft (labelWidth).withTrimmedRight (7),
                                   juce::Justification::centredRight);
                const auto track = row.toFloat().withSizeKeepingCentre ((float) row.getWidth(), 8.0f);
                graphics.setColour (juce::Colour (0xff29291F));
                graphics.fillRoundedRectangle (track, 2);
                const float db = juce::Decibels::gainToDecibels (meters[index].gain, -100.0f);
                const float width = xFor (db) - track.getX();
                if (width > .5f)
                {
                    graphics.setColour (meters[index].colour);
                    graphics.fillRoundedRectangle (track.withWidth (width), 2);
                }
            }
            graphics.setFont (juce::FontOptions (10));
            for (int db = -48; db <= 0; db += 12)
            {
                const float x = xFor ((float) db);
                graphics.setColour (quiet.withAlpha (.35f));
                graphics.drawVerticalLine ((int) x, bars.getY() + 1.0f, bars.getBottom() + 3.0f);
                graphics.setColour (quiet);
                if (db == 0)
                    graphics.drawText ("0", (int) x - 24, scale.getY() + 2, 24, 12, juce::Justification::centredRight);
                else
                    graphics.drawText (juce::String (db), (int) x - 14, scale.getY() + 2, 28, 12,
                                       juce::Justification::centred);
            }
            graphics.drawText ("dB", scale.getX(), scale.getY() + 2, labelWidth - 7, 12,
                               juce::Justification::centredRight);

            area.removeFromTop (3);
            graphics.setColour (quiet);
            graphics.drawFittedText ("STRIKE the hit itself. MODES the object ringing, before drive, body and room. "
                                     "ROOM what the room adds. OUTPUT what leaves.",
                                     area, juce::Justification::topLeft, 4, 1.0f);
        }

        void paintCards (juce::Graphics& graphics)
        {
            const std::array<std::pair<juce::Rectangle<int>, const char*>, 3> cards {{
                {exciterCard,"OBJECT AND HIT"},
                {resonanceCard,"RINGING"},
                {cabinetCard,"TONE, ROOM AND OUTPUT"}
            }};
            for (const auto& [bounds, title] : cards)
            {
                auto area = bounds.toFloat();
                graphics.setColour (juce::Colours::black.withAlpha (.36f));
                graphics.fillRoundedRectangle (area.translated (0, 3), 8);
                graphics.setGradientFill ({ juce::Colour (0xff28241C), area.getX(), area.getY(),
                                            juce::Colour (0xff151510), area.getX(), area.getBottom(), false });
                graphics.fillRoundedRectangle (area, 8);
                graphics.setColour (juce::Colour (0xff756344));
                graphics.drawRoundedRectangle (area, 8, 1);
                graphics.setColour (juce::Colour (0xffE1BB67));
                graphics.setFont (juce::FontOptions (12).withStyle ("Bold"));
                graphics.drawText (title, bounds.getX() + 13, bounds.getY() + 9,
                                   bounds.getWidth() - 26, 17, juce::Justification::centredLeft);
            }
            graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            for (const auto& [id, knob] : knobs)
            {
                juce::ignoreUnused (id);
                graphics.setColour (juce::Colour (0xffC6B995));
                graphics.drawFittedText (knob.label, knob.labelArea.expanded (6, 0), juce::Justification::centred, 1, 1.0f);
            }
        }

        CabinetOfThingsProcessor& cabinet;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF green, gold, copper, blue;
        const std::array<juce::Colour, 6> objectColours {{
            juce::Colour (0xff73D6A2), juce::Colour (0xffD99A54), juce::Colour (0xff65BFCF),
            juce::Colour (0xffE1B957), juce::Colour (0xffB98BDE), juce::Colour (0xffD66D5A)
        }};
        juce::ComboBox modelBox, pitchBox;
        std::unique_ptr<ComboAttachment> modelAttachment, pitchAttachment;
        std::map<juce::String, Knob> knobs;
        juce::Rectangle<int> displayArea, exciterCard, resonanceCard, cabinetCard;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CabinetOfThingsEditor)
    };
}
