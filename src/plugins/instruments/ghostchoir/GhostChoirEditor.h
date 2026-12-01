#pragma once

#include "GhostChoir.h"
#include "core/PluginUI.h"

#include <array>
#include <cmath>
#include <map>
#include <memory>

namespace dishsoap
{
    class GhostChoirEditor final : public juce::AudioProcessorEditor,
                                   private juce::Timer
    {
    public:
        explicit GhostChoirEditor (GhostChoirProcessor& processorToUse)
            : AudioProcessorEditor (processorToUse), choir (processorToUse), state (processorToUse.getState())
        {
            violet.arc = juce::Colour (0xffB58AE8);
            mint.arc = juce::Colour (0xff72D9BD);
            rose.arc = juce::Colour (0xffE879A9);
            moon.arc = juce::Colour (0xffE5D9A5);
            configureChoice (sourceBox, { "CHOIR", "WHISPER", "HYBRID" });
            configureChoice (sectionBox, { "SOLO", "DUO", "QUARTET", "OCTET" });
            configureChoice (startBox, { "A", "E", "I", "O", "U" });
            configureChoice (endBox, { "A", "E", "I", "O", "U" });
            configureChoice (pitchBox, { "2 ST", "12 ST", "24 ST", "48 ST" });
            sourceAttachment = std::make_unique<ComboAttachment> (state, "source", sourceBox);
            sectionAttachment = std::make_unique<ComboAttachment> (state, "section", sectionBox);
            startAttachment = std::make_unique<ComboAttachment> (state, "vowelStart", startBox);
            endAttachment = std::make_unique<ComboAttachment> (state, "vowelEnd", endBox);
            pitchAttachment = std::make_unique<ComboAttachment> (state, "pitchRange", pitchBox);
            addKnobs ({
                {"travel","VOWEL TRAVEL",&violet},{"motionRate","MOTION RATE",&mint},
                {"motionDepth","MOTION DEPTH",&mint},{"formantShift","FORMANT SHIFT",&rose},
                {"throat","THROAT",&moon},{"brightness","BRIGHTNESS",&moon},
                {"breath","BREATH",&mint},{"attack","ATTACK",&violet},{"release","RELEASE",&violet},
                {"vibratoRate","VIBRATO RATE",&mint},{"vibratoDepth","VIBRATO DEPTH",&mint},
                {"drift","SINGER DRIFT",&rose},{"consonant","CONSONANT",&moon},
                {"shimmer","SHIMMER",&rose},{"room","CRYPT SPACE",&violet},
                {"width","WIDTH",&mint},{"output","OUTPUT",&moon}
            });
            showUnits();
            vowelStartValue = state.getRawParameterValue ("vowelStart");
            vowelEndValue = state.getRawParameterValue ("vowelEnd");
            for (const auto* id : { "travel", "motionDepth" })
                knobs.at (id).slider->setTooltip ("Moves between the start and end vowels. Applies when "
                                                  "the two vowels are different.");
            showTooltips();
            updateControlStates();
            setResizable (false, false);
            setSize (1180, 760);
            startTimerHz (30);
        }

        ~GhostChoirEditor() override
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
            paintSeance (graphics);
            paintCards (graphics);
        }

        void resized() override
        {
            sourceBox.setBounds (548, 21, 120, 36);
            sectionBox.setBounds (680, 21, 120, 36);
            startBox.setBounds (812, 21, 72, 36);
            endBox.setBounds (896, 21, 72, 36);
            pitchBox.setBounds (980, 21, 164, 36);
            displayArea = { 27, 82, 1126, 282 };
            vowelCard = { 27, 381, 1126, 143 };
            // One column width for both lower cards, so their dials match and
            // every name fits at full size.
            const int column = (1126 - 15 - 12 * 4) / 11;
            voiceCard = { 27, 541, column * 6 + 24, 192 };
            spaceCard = { voiceCard.getRight() + 15, 541, 1153 - (voiceCard.getRight() + 15), 192 };
            layoutKnobs (vowelCard.reduced (13).withTrimmedTop (29),
                         {"travel","motionRate","motionDepth","formantShift","throat","brightness"}, 6);
            layoutKnobs (voiceCard.reduced (12).withTrimmedTop (29),
                         {"breath","attack","release","vibratoRate","vibratoDepth","drift"}, 6);
            layoutKnobs (spaceCard.reduced (12).withTrimmedTop (29),
                         {"consonant","shimmer","room","width","output"}, 5);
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
            animation += .033f;
            updateControlStates();
            repaint();
        }

        // Every read-out says what its number is. Called once the attachments
        // exist: they install their own text functions.
        void showUnits()
        {
            for (const auto* id : { "travel", "motionDepth", "throat", "brightness", "breath",
                                    "vibratoDepth", "drift", "consonant", "shimmer", "room", "width" })
                pui::showAsPercent (*knobs.at (id).slider);
            pui::showUnit (*knobs.at ("motionRate").slider, " Hz");
            pui::showUnit (*knobs.at ("formantShift").slider, " st");
            pui::showUnit (*knobs.at ("attack").slider, " s");
            pui::showUnit (*knobs.at ("release").slider, " s");
            pui::showUnit (*knobs.at ("vibratoRate").slider, " Hz");
            pui::showUnit (*knobs.at ("output").slider, " dB");
        }

        // What depends on the vowels, kept up to date from the timer. With
        // the same vowel at both ends there is nothing to travel between, so
        // the position along the way (Vowel Travel, and Motion Depth that
        // sways it) changes nothing. Motion Rate also paces Singer Drift, so
        // it stays live.
        void updateControlStates()
        {
            const bool vowelsDiffer = (int) vowelStartValue->load() != (int) vowelEndValue->load();
            pui::setActive (*knobs.at ("travel").slider, vowelsDiffer);
            pui::setActive (*knobs.at ("motionDepth").slider, vowelsDiffer);
        }

        void configureChoice (juce::ComboBox& box, std::initializer_list<const char*> items)
        {
            for (auto* item : items) box.addItem (item, box.getNumItems() + 1);
            box.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff151225));
            box.setColour (juce::ComboBox::textColourId, juce::Colour (0xffEEE7D1));
            box.setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff62577A));
            box.setColour (juce::ComboBox::arrowColourId, juce::Colour (0xffB58AE8));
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
                knob.slider->setColour (juce::Slider::textBoxTextColourId, juce::Colour (0xffD8D0E0));
                knob.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
                knob.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
                addAndMakeVisible (*knob.slider);
                knob.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                    state, spec.id, *knob.slider);
                knobs.emplace (spec.id, std::move (knob));
            }
        }

        // What each control does, in plain words. Throat, Shimmer and Crypt
        // Space keep their character names; these say what they are.
        void showTooltips()
        {
            sourceBox.setTooltip ("Choir: sung voices. Whisper: breath only, no pitch. "
                                  "Hybrid: sung and whispered together.");
            sectionBox.setTooltip ("How many singers each note has: 1, 2, 4 or 8.");
            startBox.setTooltip ("The vowel the voices start from.");
            endBox.setTooltip ("The vowel the voices move towards. Vowel Travel sets how far along the way they are.");
            pitchBox.setTooltip ("How far the pitch-bend wheel bends, in semitones.");
            const std::pair<const char*, const char*> tips[] {
                { "motionRate", "How fast the vowel sways, and how fast the singers' tuning wanders." },
                { "formantShift", "Moves every vowel resonance up or down, in semitones: smaller or "
                                  "larger-sounding singers, at the same pitch." },
                { "throat", "Throat tension: a pressed, buzzier voice with sharper, more ringing vowels." },
                { "brightness", "How bright the voices are: lower is darker." },
                { "breath", "How much breath noise is mixed into the voices." },
                { "attack", "How long a note takes to swell in." },
                { "release", "How long a note takes to fade after you let go." },
                { "vibratoRate", "How fast the vibrato wobbles the pitch." },
                { "vibratoDepth", "How far the vibrato wobbles the pitch." },
                { "drift", "How far apart the singers are tuned, and how much their pitch wanders." },
                { "consonant", "A short noise at the start of each note, like a consonant." },
                { "shimmer", "Shimmer: adds a pure tone an octave above each note, for a glassy edge." },
                { "room", "Crypt Space: the echo of a large stone room around the voices." },
                { "width", "How wide the sound is between left and right." },
                { "output", "The level of everything the plug-in plays." },
            };
            for (const auto& [id, tip] : tips)
                knobs.at (id).slider->setTooltip (tip);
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
            graphics.setGradientFill ({ juce::Colour (0xff29203A), bounds.getX(), bounds.getY(),
                                        juce::Colour (0xff090B13), bounds.getRight(), bounds.getBottom(), false });
            graphics.fillRect (bounds);
            for (int star = 0; star < 110; ++star)
            {
                const float x = std::fmod ((float) star * 97.3f, (float) getWidth());
                const float y = std::fmod ((float) star * 43.7f, (float) getHeight());
                graphics.setColour (juce::Colour (0xffC7B6DF).withAlpha (.025f + (float) (star % 4) * .012f));
                graphics.fillEllipse (x, y, 1.5f, 1.5f);
            }
            graphics.setColour (juce::Colour (0xff070811));
            graphics.fillRect (0, 65, getWidth(), 7);
            graphics.setColour (juce::Colour (0xffA77DCE));
            graphics.fillRect (0, 65, getWidth(), 1);
        }

        void paintHeader (juce::Graphics& graphics)
        {
            graphics.setColour (juce::Colour (0xffEBD89A));
            graphics.setFont (juce::FontOptions (28).withStyle ("Bold"));
            graphics.drawText ("GHOST CHOIR", 28, 13, 330, 31, juce::Justification::centredLeft);
            graphics.setColour (juce::Colour (0xff83D8C0));
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("SPECTRAL VOICE ENSEMBLE  //  FIVE-FORMANT VOWEL TRAVEL",
                               30, 45, 475, 13, juce::Justification::centredLeft);
            graphics.setColour (juce::Colour (0xffB8ADC3));
            graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            graphics.drawText ("VOICE TYPE", sourceBox.getX(), 8, sourceBox.getWidth(), 13, juce::Justification::centredLeft);
            graphics.drawText ("SINGERS", sectionBox.getX(), 8, sectionBox.getWidth(), 13, juce::Justification::centredLeft);
            graphics.drawText ("FROM VOWEL", startBox.getX(), 8, startBox.getWidth() + 8, 13, juce::Justification::centredLeft);
            graphics.drawText ("TO VOWEL", endBox.getX(), 8, endBox.getWidth(), 13, juce::Justification::centredLeft);
            graphics.drawText ("PITCH BEND RANGE", pitchBox.getX(), 8, pitchBox.getWidth(), 13, juce::Justification::centredLeft);
        }

        void paintSeance (juce::Graphics& graphics)
        {
            auto area = displayArea.toFloat();
            graphics.setColour (juce::Colours::black.withAlpha (.45f));
            graphics.fillRoundedRectangle (area.translated (0, 4), 12);
            graphics.setGradientFill ({ juce::Colour (0xff34274A), area.getX(), area.getY(),
                                        juce::Colour (0xff12121E), area.getRight(), area.getBottom(), false });
            graphics.fillRoundedRectangle (area, 12);
            graphics.setColour (juce::Colour (0xff66547D));
            graphics.drawRoundedRectangle (area, 12, 1.5f);
            auto inside = area.reduced (17, 15);
            auto analysis = inside.removeFromRight (282);
            inside.removeFromRight (14);
            graphics.setColour (juce::Colour (0xff070811));
            graphics.fillRoundedRectangle (inside, 7);
            graphics.fillRoundedRectangle (analysis, 7);
            paintVowelsAndSingers (graphics, inside);
            paintAnalysis (graphics, analysis);
        }

        void paintVowelsAndSingers (juce::Graphics& graphics, juce::Rectangle<float> area)
        {
            constexpr std::array<const char*, 5> labels {{ "A", "E", "I", "O", "U" }};
            const std::array<juce::Point<float>, 5> points {{
                {area.getX()+95,area.getY()+63}, {area.getX()+238,area.getY()+31},
                {area.getX()+383,area.getY()+66}, {area.getX()+326,area.getY()+154},
                {area.getX()+162,area.getY()+161}
            }};
            graphics.setColour (juce::Colour (0xff735D91).withAlpha (.45f));
            juce::Path constellation;
            constellation.startNewSubPath (points[0]);
            for (size_t index = 1; index < points.size(); ++index) constellation.lineTo (points[index]);
            constellation.closeSubPath();
            graphics.strokePath (constellation, juce::PathStrokeType (1));

            const int start = juce::jlimit (0, 4, (int) state.getRawParameterValue ("vowelStart")->load());
            const int end = juce::jlimit (0, 4, (int) state.getRawParameterValue ("vowelEnd")->load());
            const float travel = juce::jlimit (0.0f, 1.0f, choir.uiVowel.load());
            graphics.setColour (juce::Colour (0xffBA86F0).withAlpha (.48f));
            graphics.drawLine ({ points[(size_t) start], points[(size_t) end] }, 2.0f);
            const auto orb = points[(size_t) start] + (points[(size_t) end] - points[(size_t) start]) * travel;
            graphics.setColour (juce::Colour (0xffCE9AFF).withAlpha (.15f));
            graphics.fillEllipse (orb.x - 18, orb.y - 18, 36, 36);
            graphics.setColour (juce::Colour (0xffF3D8FF));
            graphics.fillEllipse (orb.x - 5, orb.y - 5, 10, 10);
            // The vowels are a map, not buttons: plain letters on the panel
            // (a patch of the panel's own colour keeps the lines off them),
            // with the two in use bright and named FROM and TO. They are
            // chosen with the From vowel and To vowel boxes above.
            for (size_t index = 0; index < points.size(); ++index)
            {
                const bool isStart = (int) index == start, isEnd = (int) index == end;
                graphics.setColour (juce::Colour (0xff070811));
                graphics.fillEllipse (points[index].x - 14, points[index].y - 14, 28, 28);
                graphics.setColour (isStart || isEnd ? juce::Colour (0xffF3E4FA) : juce::Colour (0xff8E7FA3));
                graphics.setFont (juce::FontOptions (isStart || isEnd ? 20.0f : 17.0f).withStyle ("Bold"));
                graphics.drawText (labels[index], (int) points[index].x - 15, (int) points[index].y - 14,
                                   30, 28, juce::Justification::centred);
                if (isStart || isEnd)
                {
                    graphics.setColour (juce::Colour (0xffB58AE8));
                    graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                    // On the far side from the other vowel, so the travelling
                    // dot (which stays on the line between them) never covers it.
                    juce::Point<float> away (0.0f, 1.0f);
                    if (start != end)
                    {
                        const auto toOther = points[(size_t) (isStart ? end : start)] - points[index];
                        away = -toOther / juce::jmax (1.0f, toOther.getDistanceFromOrigin());
                    }
                    const auto tagCentre = points[index] + away * 28.0f;
                    const auto tag = juce::Rectangle<float> (80.0f, 13.0f).withCentre (tagCentre)
                                         .constrainedWithin (area.reduced (4.0f));
                    graphics.drawText (isStart && isEnd ? "FROM / TO" : (isStart ? "FROM" : "TO"),
                                       tag, juce::Justification::centred);
                }
            }
            graphics.setColour (juce::Colour (0xffB9AAC8));
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("THE DOT IS THE VOWEL SUNG NOW", (int) area.getX() + 18, (int) area.getY() + 8,
                               200, 14, juce::Justification::centredLeft);

            static constexpr std::array<int,4> singerCounts {{1,2,4,8}};
            const int count = singerCounts[(size_t) juce::jlimit (0,3,choir.uiSection.load())];
            const float energy = juce::jlimit (0.0f, 1.0f, choir.uiVoiceEnergy.load() * 2.2f);
            const float baseX = area.getX() + 520.0f;
            for (int singer = 0; singer < count; ++singer)
            {
                const int row = singer / 4;
                const int column = singer % 4;
                const float x = baseX + static_cast<float> (column) * 53.0f
                              + (row == 0 ? 0.0f : 24.0f);
                const float y = area.getY() + 75.0f + static_cast<float> (row) * 92.0f
                              + std::sin (animation * 1.3f + static_cast<float> (singer) * .77f)
                                  * energy * 5.0f;
                const float alpha = .20f + energy * .58f;
                graphics.setColour (juce::Colour (0xff89E2CC).withAlpha (alpha * .16f));
                graphics.fillEllipse (x - 25, y - 25, 50, 50);
                graphics.setColour (juce::Colour (0xffB5F2E2).withAlpha (alpha));
                graphics.fillEllipse (x - 9, y - 17, 18, 22);
                juce::Path body;
                body.startNewSubPath (x, y + 2);
                body.cubicTo (x - 21, y + 18, x - 20, y + 45, x - 28, y + 61);
                body.lineTo (x + 28, y + 61);
                body.cubicTo (x + 20, y + 45, x + 21, y + 18, x, y + 2);
                body.closeSubPath();
                graphics.setColour (juce::Colour (0xff8CCFCA).withAlpha (alpha * .54f));
                graphics.fillPath (body);
                graphics.setColour (juce::Colour (0xff190F24));
                graphics.fillEllipse (x - 4, y - 3 + travel * 5.0f, 8, 3 + travel * 8.0f);
            }
            graphics.setColour (juce::Colour (0xffB9AAC8));
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText (sourceName(), (int) area.getX() + 18, (int) area.getBottom() - 22, 240, 14,
                               juce::Justification::centredLeft);
            graphics.drawText ("VOICES " + juce::String (choir.uiActiveVoices.load()),
                               (int) area.getRight()-130, (int) area.getBottom()-22, 112, 14,
                               juce::Justification::centredRight);
        }

        // Where the five formants sit and how loud each is, from the
        // processor: a marker at each formant's frequency (it moves with the
        // vowels, Formant Shift and Throat, sounding or not) and, while a
        // voice sounds, the resonance itself drawn as high as the level it
        // adds and as narrow as Throat makes it. Silence leaves only markers.
        void paintAnalysis (juce::Graphics& graphics, juce::Rectangle<float> panel)
        {
            auto area = panel.toNearestInt().reduced (13, 8);
            const juce::Colour heading (0xffA697B7), quiet (0xff9A8EAB), peak (0xffB58AE8), marker (0xffE5D9A5);

            graphics.setColour (heading);
            graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            graphics.drawText ("VOCAL TRACT RESONANCE", area.removeFromTop (14), juce::Justification::centredLeft);
            auto key = area.removeFromTop (16);
            pui::legendKey (graphics, key, marker, "Formant frequency");
            pui::legendKey (graphics, key, peak, "Its level now");
            area.removeFromTop (2);

            const auto scopeArea = area.removeFromBottom (78);
            area.removeFromBottom (6);
            auto axis = area.removeFromBottom (14);
            auto scale = area.removeFromLeft (26);
            axis.removeFromLeft (26);
            const auto names = area.removeFromTop (26);
            const auto plotBox = area;
            const auto plot = plotBox.toFloat();

            static constexpr float lowHz = 100.0f, decades = 2.0f;         // 100 Hz to 10 kHz
            static constexpr float topDb = 6.0f, bottomDb = -60.0f;
            const auto xFor = [plot] (float hz)
            {
                return plot.getX() + juce::jlimit (0.0f, 1.0f, std::log10 (juce::jmax (1.0f, hz) / lowHz) / decades)
                                         * plot.getWidth();
            };
            const auto yFor = [plot] (float db)
            {
                return plot.getY() + (topDb - db) / (topDb - bottomDb) * plot.getHeight();
            };

            graphics.setColour (juce::Colour (0xff020307));
            graphics.fillRoundedRectangle (plot, 3);

            // The frequency axis.
            graphics.setFont (juce::FontOptions (10.0f));
            for (const float hz : { 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
            {
                const bool decade = juce::exactlyEqual (hz, 100.0f) || juce::exactlyEqual (hz, 1000.0f)
                                 || juce::exactlyEqual (hz, 10000.0f);
                graphics.setColour (quiet.withAlpha (decade ? .30f : .16f));
                graphics.drawVerticalLine (juce::jmin ((int) xFor (hz), plotBox.getRight() - 1),
                                           plot.getY() + 1.0f, plot.getBottom() + (decade ? 3.0f : 0.0f));
            }
            graphics.setColour (quiet);
            graphics.drawText ("100 Hz", axis.getX(), axis.getY() + 2, 60, 12, juce::Justification::centredLeft);
            graphics.drawText ("1 kHz", (int) xFor (1000.0f) - 30, axis.getY() + 2, 60, 12, juce::Justification::centred);
            graphics.drawText ("10 kHz", axis.getRight() - 60, axis.getY() + 2, 60, 12, juce::Justification::centredRight);

            // The level scale.
            for (int db = 0; db >= -40; db -= 20)
            {
                const int y = (int) yFor ((float) db);
                graphics.setColour (quiet.withAlpha (db == 0 ? .30f : .16f));
                graphics.drawHorizontalLine (y, plot.getX() + 1.0f, plot.getRight() - 1.0f);
                graphics.setColour (quiet);
                graphics.drawText (juce::String (db), scale.getX(), y - 6, scale.getWidth() - 4, 12,
                                   juce::Justification::centredRight);
            }
            graphics.drawText ("dB", scale.getX(), names.getBottom() - 13, scale.getWidth() - 4, 12,
                               juce::Justification::centredRight);

            constexpr std::array<const char*, 5> labels {{ "F1", "F2", "F3", "F4", "F5" }};
            std::array<float, 5> hz {}, sharpness {}, levelDb {};
            for (size_t band = 0; band < 5; ++band)
            {
                hz[band] = choir.uiFormantHz[band].load (std::memory_order_relaxed);
                sharpness[band] = juce::jmax (.5f, choir.uiFormantQ[band].load (std::memory_order_relaxed));
                levelDb[band] = juce::Decibels::gainToDecibels (choir.uiFormants[band].load(), -100.0f);
            }

            // The resonances that are sounding.
            graphics.saveState();
            graphics.reduceClipRegion (plotBox.reduced (1));
            for (size_t band = 0; band < 5; ++band)
            {
                if (hz[band] < 20.0f || levelDb[band] <= bottomDb) continue;
                juce::Path curve;
                bool started = false;       // (a path holding only its start point still counts as empty)
                for (float x = plot.getX(); x <= plot.getRight() + .5f; x += 1.5f)
                {
                    const float at = lowHz * std::pow (10.0f, (x - plot.getX()) / plot.getWidth() * decades);
                    const float ratio = at / hz[band];
                    const float detune = sharpness[band] * (ratio - 1.0f / ratio);
                    const float db = levelDb[band] - 10.0f * std::log10 (1.0f + detune * detune);
                    const float y = yFor (juce::jlimit (bottomDb - 12.0f, topDb, db));
                    if (started) curve.lineTo (x, y); else curve.startNewSubPath (x, y);
                    started = true;
                }
                juce::Path fill (curve);
                fill.lineTo (plot.getRight(), plot.getBottom() + 20.0f);
                fill.lineTo (plot.getX(), plot.getBottom() + 20.0f);
                fill.closeSubPath();
                graphics.setColour (peak.withAlpha (.20f));
                graphics.fillPath (fill);
                graphics.setColour (peak);
                graphics.strokePath (curve, juce::PathStrokeType (1.3f));
            }
            graphics.restoreState();

            // Where each formant sits, sounding or not. The names take two
            // rows by turns: F3, F4 and F5 are often close together.
            graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            for (size_t band = 0; band < 5; ++band)
            {
                if (hz[band] < 20.0f) continue;
                const float x = juce::jlimit (plot.getX() + 1.0f, plot.getRight() - 1.0f, xFor (hz[band]));
                const int row = (int) band % 2;
                const int nameX = juce::jlimit (plotBox.getX(), plotBox.getRight() - 22, (int) x - 11);
                const int nameY = names.getY() + row * 13;
                graphics.setColour (marker.withAlpha (.55f));
                graphics.drawVerticalLine ((int) x, (float) (nameY + 13), plot.getBottom() - 1.0f);
                graphics.setColour (marker);
                graphics.drawText (labels[band], nameX, nameY, 22, 13, juce::Justification::centred);
            }

            paintScope (graphics, scopeArea);
        }

        // The final left output, oldest on the left; the box is full scale
        // high and the trace cannot leave it.
        void paintScope (juce::Graphics& graphics, juce::Rectangle<int> area)
        {
            auto captions = area.removeFromTop (13);
            graphics.setColour (juce::Colour (0xffA697B7));
            graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            graphics.drawText ("OUTPUT WAVE", captions, juce::Justification::centredLeft);
            const double rate = choir.getSampleRate() > 0.0 ? choir.getSampleRate() : 48000.0;
            const int milliseconds = juce::roundToInt ((double) GhostChoirProcessor::scopeSize * 8.0 * 1000.0 / rate);
            graphics.setColour (juce::Colour (0xff9A8EAB));
            graphics.setFont (juce::FontOptions (10.0f));
            graphics.drawText ("last " + juce::String (milliseconds) + " ms, +/-1.0", captions,
                               juce::Justification::centredRight);
            area.removeFromTop (2);

            const auto box = area.toFloat();
            graphics.setColour (juce::Colour (0xff020307));
            graphics.fillRoundedRectangle (box, 3);
            graphics.setColour (juce::Colour (0xff9A8EAB).withAlpha (.18f));
            graphics.drawHorizontalLine ((int) box.getCentreY(), box.getX() + 1.0f, box.getRight() - 1.0f);
            juce::Path path;
            const auto write = (unsigned int) choir.uiScopeWrite.load();
            for (int point = 0; point < GhostChoirProcessor::scopeSize; ++point)
            {
                const auto index = (size_t) ((write + (unsigned int) point)
                                             % (unsigned int) GhostChoirProcessor::scopeSize);
                const float x = box.getX() + (float) point * box.getWidth()
                              / (float) (GhostChoirProcessor::scopeSize - 1);
                const float sample = juce::jlimit (-1.0f, 1.0f, choir.uiScope[index].load());
                const float y = box.getCentreY() - sample * box.getHeight() * .46f;
                if (point == 0) path.startNewSubPath (x, y); else path.lineTo (x, y);
            }
            graphics.saveState();
            graphics.reduceClipRegion (area);
            graphics.setColour (juce::Colour (0xffB887EA).withAlpha (.25f));
            graphics.strokePath (path, juce::PathStrokeType (4));
            graphics.setColour (juce::Colour (0xffD4B5F5));
            graphics.strokePath (path, juce::PathStrokeType (1));
            graphics.restoreState();
        }

        juce::String sourceName() const
        {
            static constexpr std::array<const char*,3> names {{
                "CHOIR: SUNG VOICES", "WHISPER: BREATH ONLY", "HYBRID: SUNG AND WHISPERED"
            }};
            return names[(size_t) juce::jlimit (0,2,choir.uiSource.load())];
        }

        void paintCards (juce::Graphics& graphics)
        {
            const std::array<std::pair<juce::Rectangle<int>,const char*>,3> cards {{
                {vowelCard,"VOWELS"},{voiceCard,"VOICE AND ENSEMBLE"},{spaceCard,"TEXTURE, ROOM AND OUTPUT"}
            }};
            for (const auto& [bounds,title] : cards)
            {
                auto area = bounds.toFloat();
                graphics.setColour (juce::Colours::black.withAlpha (.34f));
                graphics.fillRoundedRectangle (area.translated (0,3),8);
                graphics.setGradientFill ({juce::Colour(0xff252033),area.getX(),area.getY(),
                                           juce::Colour(0xff111019),area.getX(),area.getBottom(),false});
                graphics.fillRoundedRectangle (area,8);
                graphics.setColour (juce::Colour(0xff5F526F));
                graphics.drawRoundedRectangle (area,8,1);
                graphics.setColour (juce::Colour(0xffD9B36D));
                graphics.setFont (juce::FontOptions(12).withStyle("Bold"));
                graphics.drawText (title,bounds.getX()+13,bounds.getY()+8,bounds.getWidth()-26,18,
                                   juce::Justification::centredLeft);
            }
            graphics.setFont (juce::FontOptions(10.0f).withStyle("Bold"));
            for (const auto& [id,knob] : knobs)
            {
                juce::ignoreUnused(id);
                graphics.setColour (juce::Colour(0xffC8BDD2));
                graphics.drawFittedText (knob.label,knob.labelArea.expanded (4,0),juce::Justification::centred,1,1.0f);
            }
        }

        GhostChoirProcessor& choir;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF violet,mint,rose,moon;
        juce::ComboBox sourceBox,sectionBox,startBox,endBox,pitchBox;
        std::unique_ptr<ComboAttachment> sourceAttachment,sectionAttachment,startAttachment,endAttachment,pitchAttachment;
        std::map<juce::String,Knob> knobs;
        juce::Rectangle<int> displayArea,vowelCard,voiceCard,spaceCard;
        std::atomic<float>* vowelStartValue = nullptr;
        std::atomic<float>* vowelEndValue = nullptr;
        float animation=0.0f;
        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GhostChoirEditor)
    };
}
