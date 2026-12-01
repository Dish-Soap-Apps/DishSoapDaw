#pragma once

#include "Bass.h"
#include "core/PluginUI.h"

#include <array>
#include <map>
#include <memory>
#include <vector>

namespace dishsoap
{
    class BassEditor final : public juce::AudioProcessorEditor, private juce::Timer
    {
    public:
        explicit BassEditor (BassProcessor& processorToUse)
            : AudioProcessorEditor (processorToUse), bass (processorToUse), state (processorToUse.getState())
        {
            brass.arc = juce::Colour (0xffD1A84C); aqua.arc = juce::Colour (0xff55D6C2);
            coral.arc = juce::Colour (0xffF06D5E); setLookAndFeel (&base);
            setTitle ("Dish Soap Bass deep-sea low-frequency instrument");
            setDescription ("Phase-stable mono bass synthesiser with sub, pick, punch and harmonic growl engines.");
            addChoice (waveBox, "wave", waveAttachment, { "SINE", "TRIANGLE", "SAW", "PULSE" });
            addChoice (subBox, "subOctave", subAttachment, { "SAME OCTAVE", "ONE OCTAVE DOWN" });
            addChoice (priorityBox, "priority", priorityAttachment, { "LAST NOTE", "LOWEST NOTE", "HIGHEST NOTE" });
            addToggle (phaseLock, "RESET WAVE", "phaseLock"); addToggle (legato, "LEGATO", "legato");
            waveBox.setTooltip ("Wave: the shape of the main oscillators");
            priorityBox.setTooltip ("Note priority: which held note sounds when you hold more than one");
            phaseLock.setTooltip ("Reset wave: each new note starts its waves from the same point, so every attack "
                                  "hits alike. Off: the waves run on freely from note to note.");
            legato.setTooltip ("Legato: a note played while another is held glides on without restarting the envelopes");
            addKnobs ({ {"sub","SUB LEVEL"},{"detune","DETUNE"},{"glide","GLIDE"},
                        {"attack","ATTACK"},{"decay","DECAY"},{"sustain","SUSTAIN"},{"release","RELEASE"} }, brass);
            addKnobs ({ {"cutoff","CUTOFF"},{"resonance","RESONANCE"},{"filterAmount","ENVELOPE"},
                        {"filterDecay","ENVELOPE DECAY"},{"drive","FILTER DRIVE"},{"growl","GROWL"},
                        {"growlTone","GROWL FOCUS"} }, aqua);
            addKnobs ({ {"pluck","PICK / PLUCK"},{"pickTone","PICK TONE"},{"punch","LOW PUNCH"},
                        {"body","BODY"},{"velocity","VELOCITY"},{"width","HARMONIC WIDTH"},
                        {"chorus","CHORUS"},{"output","OUTPUT"} }, coral);
            subBox.setTooltip ("Sub octave: the sub oscillator plays at the note or one octave below. "
                               "Applies when Sub Level is above zero");
            knobs["filterAmount"].slider->setTooltip ("Envelope: how far each note opens the filter above Cutoff "
                                                      "(below zero it closes it)");
            knobs["filterDecay"].slider->setTooltip ("Envelope decay: how long the filter takes to fall back to Cutoff. "
                                                     "Applies when Envelope is not zero");
            knobs["growl"].slider->setTooltip ("Growl: adds a band of upper harmonics on top of the low end");
            knobs["growlTone"].slider->setTooltip ("Growl focus: the frequency the growl harmonics centre on. "
                                                   "Applies when Growl is above zero");
            knobs["pluck"].slider->setTooltip ("Pick / pluck: a short pick noise at the start of each note");
            knobs["pickTone"].slider->setTooltip ("Pick tone: how bright the pick noise is. "
                                                  "Applies when Pick / Pluck is above zero");
            knobs["punch"].slider->setTooltip ("Low punch: a short low thump at the start of each note");
            knobs["body"].slider->setTooltip ("Body: boosts the warm low-mid range just above the note");
            knobs["velocity"].slider->setTooltip ("Velocity: how much harder playing makes a note louder");
            knobs["width"].slider->setTooltip ("Harmonic width: spreads the upper harmonics across left and right; "
                                               "the low end stays in the centre");
            knobs["chorus"].slider->setTooltip ("Chorus: moves the widened harmonics for a chorus shimmer. "
                                                "Applies when Harmonic Width is above zero");
            updateActive();
            setSize (1120, 720); startTimerHz (30);
        }

        ~BassEditor() override
        {
            stopTimer(); setLookAndFeel (nullptr);
            for (auto& [id, knob] : knobs) { juce::ignoreUnused (id); knob.slider->setLookAndFeel (nullptr); }
        }

        void timerCallback() override
        {
            updateActive(); repaint (scopeArea.expanded (4)); repaint (metersArea);
        }

        void paint (juce::Graphics& graphics) override
        {
            const auto full = getLocalBounds().toFloat();
            graphics.setGradientFill ({ juce::Colour (0xff07131C), full.getX(), full.getY(),
                                        juce::Colour (0xff132C35), full.getRight(), full.getBottom(), true });
            graphics.fillRect (full); drawRivets (graphics);
            graphics.setColour (juce::Colour (0xffD1A84C)); graphics.fillEllipse (16, 12, 13, 13);
            graphics.setColour (juce::Colour (0xff07131C)); graphics.fillEllipse (20, 16, 5, 5);
            graphics.setColour (juce::Colour (0xffE6E0C7)); graphics.setFont (juce::FontOptions (17).withStyle ("Bold"));
            graphics.drawText ("BASS", 38, 0, 180, 38, juce::Justification::centredLeft);
            graphics.setColour (juce::Colour (0xff728D91)); graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("DISH SOAP DEEP SONICS  /  MODEL DS-B32  /  PRESSURE TESTED",
                               0, 0, getWidth() - 16, 38, juce::Justification::centredRight);
            card (graphics, sourceCard, "OSCILLATORS", juce::Colour (0xffD1A84C));
            card (graphics, scopeCard, "OUTPUT", juce::Colour (0xff55D6C2));
            card (graphics, filterCard, "FILTER AND GROWL", juce::Colour (0xff55D6C2));
            card (graphics, articulationCard, "NOTE AND ENVELOPE", juce::Colour (0xffD1A84C));
            card (graphics, transientCard, "PICK, BODY, WIDTH AND OUTPUT", juce::Colour (0xffF06D5E));
            graphics.setColour (juce::Colour (0xff81989B)); graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("WAVE", waveCaption, juce::Justification::bottomLeft);
            graphics.drawText ("SUB OCTAVE", subCaption, juce::Justification::bottomLeft);
            graphics.drawText ("NOTE PRIORITY", priorityCaption, juce::Justification::centredLeft);
            for (auto& [id, knob] : knobs)
            {
                juce::ignoreUnused (id); graphics.setColour (juce::Colour (0xff81989B));
                graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
                graphics.drawText (knob.label, knob.labelArea, juce::Justification::centred);
            }
            paintScope (graphics); paintMeters (graphics);
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (38); body.reduce (12, 9);
            auto top = body.removeFromTop (390); body.removeFromTop (10); auto bottom = body;
            sourceCard = top.removeFromLeft (250); top.removeFromLeft (10); filterCard = top.removeFromRight (300);
            top.removeFromRight (10); scopeCard = top;
            articulationCard = bottom.removeFromLeft (545); bottom.removeFromLeft (10); transientCard = bottom;
            auto source = sourceCard.reduced (11).withTrimmedTop (23);
            waveCaption = source.removeFromTop (14); source.removeFromTop (3);
            waveBox.setBounds (source.removeFromTop (36)); source.removeFromTop (10);
            subCaption = source.removeFromTop (14); source.removeFromTop (3);
            subBox.setBounds (source.removeFromTop (36)); source.removeFromTop (8);
            layoutGrid (source, { { "sub", "detune" } }, 2, 76);
            scopeArea = scopeCard.reduced (13).withTrimmedTop (25); metersArea = scopeArea.removeFromBottom (54);
            scopeArea.removeFromBottom (8);
            layoutGrid (filterCard.reduced (10).withTrimmedTop (22),
                        { { "cutoff", "resonance", "drive" }, { "filterAmount", "filterDecay" },
                          { "growl", "growlTone" } }, 3, 62);
            auto articulation = articulationCard.reduced (10).withTrimmedTop (23);
            auto header = articulation.removeFromTop (36);
            priorityCaption = header.removeFromLeft (92); priorityBox.setBounds (header.removeFromLeft (160));
            header.removeFromLeft (16); phaseLock.setBounds (header.removeFromLeft (150)); legato.setBounds (header);
            articulation.removeFromTop (4);
            layoutGrid (articulation, { { "glide", "attack", "decay", "sustain", "release" } }, 5, 76);
            layoutGrid (transientCard.reduced (10).withTrimmedTop (23),
                        { { "pluck", "pickTone", "punch", "body" }, { "velocity", "width", "chorus", "output" } }, 4, 62);
        }

    private:
        using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
        using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
        using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
        struct Knob { std::unique_ptr<juce::Slider> slider; std::unique_ptr<SliderAttachment> attachment;
                      juce::String label; juce::Rectangle<int> labelArea; };

        void addChoice (juce::ComboBox& box, const juce::String& id,
                        std::unique_ptr<ComboAttachment>& attachment,
                        std::initializer_list<const char*> names)
        {
            juce::StringArray list; for (auto* name : names) list.add (name); box.addItemList (list, 1);
            box.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff0B1820));
            box.setColour (juce::ComboBox::textColourId, juce::Colour (0xffD9E1D8));
            box.setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff3D6670));
            addAndMakeVisible (box); attachment = std::make_unique<ComboAttachment> (state, id, box);
        }

        void addToggle (juce::ToggleButton& button, const juce::String& text, const juce::String& id)
        {
            button.setButtonText (text); button.setColour (juce::ToggleButton::textColourId, juce::Colour (0xff9CB0AE));
            addAndMakeVisible (button); toggleAttachments.push_back (std::make_unique<ButtonAttachment> (state, id, button));
        }

        void addKnobs (std::initializer_list<std::pair<const char*, const char*>> entries,
                       juce::LookAndFeel& look)
        {
            for (const auto& entry : entries)
            {
                Knob knob; knob.label = entry.second;
                knob.slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag,
                                                              juce::Slider::TextBoxBelow);
                knob.slider->setLookAndFeel (&look); knob.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 66, 14);
                knob.slider->setColour (juce::Slider::textBoxTextColourId, juce::Colour (0xffA8B7B4));
                knob.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
                knob.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
                knob.slider->setTooltip (knob.label); addAndMakeVisible (*knob.slider);
                knob.attachment = std::make_unique<SliderAttachment> (state, entry.first, *knob.slider);
                showUnits (entry.first, *knob.slider);
                knobs.emplace (entry.first, std::move (knob));
            }
        }

        // What each read-out's number is, as the processor uses it. Called
        // once the attachment exists, since that installs the plain number.
        static void showUnits (const juce::String& id, juce::Slider& slider)
        {
            if (id == "output")                                       pui::showUnit (slider, " dB");
            else if (id == "glide")                                   pui::showUnit (slider, " ms");
            else if (id == "detune")                                  pui::showUnit (slider, " ct");
            else if (id == "attack" || id == "decay" || id == "release" || id == "filterDecay")
                                                                      pui::showUnit (slider, " s");
            else if (id == "cutoff" || id == "growlTone" || id == "pickTone")
                                                                      pui::showAsFrequency (slider);
            else                                                      pui::showAsPercent (slider);
        }

        // Fades the controls the sound is not using right now: each of these
        // only shapes something whose amount is at zero.
        void updateActive()
        {
            auto value = [this] (const char* id) { return state.getRawParameterValue (id)->load(); };
            auto dial = [this] (const char* id) -> juce::Slider& { return *knobs[id].slider; };
            pui::setActive (subBox, value ("sub") > 0.0005f);
            pui::setActive (dial ("filterDecay"), std::abs (value ("filterAmount")) > 0.0005f);
            pui::setActive (dial ("growlTone"), value ("growl") > 0.0005f);
            pui::setActive (dial ("pickTone"), value ("pluck") > 0.0005f);
            pui::setActive (dial ("chorus"), value ("width") > 0.0005f);
        }

        // Lays knobs out in rows of `columns` cells; a row with fewer knobs is
        // centred. Each knob is its name, then the dial right under it, then
        // the read-out right under the dial, the three kept together and
        // centred in the cell, so a name never floats far above its dial.
        void layoutGrid (juce::Rectangle<int> bounds,
                         std::initializer_list<std::initializer_list<const char*>> rows,
                         int columns, int largestDial)
        {
            const int width = bounds.getWidth() / columns;
            const int height = bounds.getHeight() / static_cast<int> (rows.size());
            int rowIndex = 0;
            for (const auto& row : rows)
            {
                const int count = static_cast<int> (row.size());
                const int left = bounds.getX() + (columns - count) * width / 2;
                int index = 0;
                for (auto* id : row)
                {
                    const juce::Rectangle<int> cell (left + index * width, bounds.getY() + rowIndex * height, width, height);
                    const int dial = juce::jlimit (pui::knobgrid::dial, largestDial,
                                                   juce::jmin (width - 12, height - 13 - 16 - pui::knobgrid::rowGap));
                    auto stack = cell.withSizeKeepingCentre (width, 13 + dial + 16);
                    auto& knob = knobs[id]; knob.labelArea = stack.removeFromTop (13);
                    knob.slider->setBounds (stack.reduced (3, 0)); ++index;
                }
                ++rowIndex;
            }
        }

        void card (juce::Graphics& graphics, juce::Rectangle<int> bounds,
                   const juce::String& title, juce::Colour colour)
        {
            graphics.setColour (juce::Colour (0xff111E29)); graphics.fillRoundedRectangle (bounds.toFloat(), 7);
            graphics.setColour (juce::Colour (0xff28414A)); graphics.drawRoundedRectangle (bounds.toFloat(), 7, 1);
            graphics.setColour (colour); graphics.fillRoundedRectangle (
                juce::Rectangle<float> ((float) bounds.getX(), (float) bounds.getY(), (float) bounds.getWidth(), 3), 2);
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText (title, bounds.getX() + 11, bounds.getY() + 6, bounds.getWidth() - 22, 13,
                               juce::Justification::centredLeft);
        }

        // The sound coming out: the last few hundredths of a second of the left
        // output, newest on the right, with the level and time it is drawn to.
        void paintScope (juce::Graphics& graphics)
        {
            static const juce::Colour trace (0xff65F2D7), ink (0xff8EA7A8), grid (0xff17333A);
            graphics.setColour (juce::Colour (0xff050D12)); graphics.fillRoundedRectangle (scopeArea.toFloat(), 10);

            auto inner = scopeArea.reduced (10, 7);
            auto header = inner.removeFromTop (16); inner.removeFromTop (5);
            auto footer = inner.removeFromBottom (14); inner.removeFromBottom (3);
            auto scale = inner.removeFromLeft (40);
            const auto plot = inner.toFloat();

            // What the trace is, and the note being played.
            pui::legendKey (graphics, header, trace, "Output, left channel");
            const int note = bass.uiNote.load();
            graphics.setColour (ink); graphics.setFont (juce::FontOptions (10.5f).withStyle ("Bold"));
            graphics.drawText (note >= 0 ? juce::MidiMessage::getMidiNoteName (note, true, true, 3) + "   "
                                               + juce::String (bass.uiFundamental.load(), 1) + " Hz"
                                         : juce::String ("No note"),
                               header, juce::Justification::centredRight);

            // The top and bottom edges are half of full scale, -6 dB.
            static constexpr float edgeGain = 0.5f;
            const auto yOf = [&plot] (float sample)
            {
                return plot.getCentreY() - sample / edgeGain * plot.getHeight() * 0.5f;
            };
            const double sampleRate = bass.getSampleRate() > 0.0 ? bass.getSampleRate() : 48000.0;
            const float spanMs = (float) (BassProcessor::scopeSize * BassProcessor::scopeDecimation * 1000.0 / sampleRate);
            graphics.setColour (grid);
            for (float ms = 10.0f; ms < spanMs; ms += 10.0f)
                graphics.drawVerticalLine ((int) (plot.getRight() - ms / spanMs * plot.getWidth()),
                                           plot.getY(), plot.getBottom());
            for (const float level : { 0.25f, -0.25f })
                graphics.drawHorizontalLine ((int) yOf (level), plot.getX(), plot.getRight());
            graphics.setColour (grid.brighter (0.25f));
            graphics.drawHorizontalLine ((int) yOf (0.0f), plot.getX(), plot.getRight());
            graphics.drawRect (plot, 1.0f);

            graphics.setColour (ink.withAlpha (0.85f)); graphics.setFont (juce::FontOptions (10.0f));
            const auto levelLabel = [&] (const char* text, float y)
            {
                graphics.drawText (text, scale.getX(), (int) y - 6, scale.getWidth() - 5, 12,
                                   juce::Justification::centredRight);
            };
            levelLabel ("-6 dB", plot.getY() + 6.0f);
            levelLabel ("-12", yOf (0.25f));
            levelLabel ("-12", yOf (-0.25f));
            levelLabel ("-6 dB", plot.getBottom() - 6.0f);
            graphics.drawText ("10 ms per division, newest on the right",
                               footer.withTrimmedLeft (scale.getWidth()), juce::Justification::centredLeft);

            juce::Path wave; const int write = bass.uiScopeWrite.load();
            for (int point = 0; point < BassProcessor::scopeSize; ++point)
            {
                const int index = (write + point) % BassProcessor::scopeSize;
                const float x = plot.getX() + plot.getWidth() * (float) point / (float) (BassProcessor::scopeSize - 1);
                const float y = yOf (juce::jlimit (-1.0f, 1.0f, bass.uiScope[(size_t) index].load()));
                if (point == 0) wave.startNewSubPath (x, y); else wave.lineTo (x, y);
            }
            graphics.saveState(); graphics.reduceClipRegion (inner.reduced (1));
            graphics.setColour (trace); graphics.strokePath (wave, juce::PathStrokeType (1.8f));
            graphics.restoreState();
        }

        // Three things the processor measures, each empty when no note sounds:
        // the output peak, the growl harmonics in that output, and how far the
        // filter is open (its cutoff with the envelope and aftertouch applied).
        void paintMeters (juce::Graphics& graphics)
        {
            static const juce::Colour ink (0xff8EA7A8), well (0xff0A1117);
            static const juce::Colour colours[3] { juce::Colour (0xff65F2D7), juce::Colour (0xffF06D5E),
                                                   juce::Colour (0xffD1A84C) };
            static const char* const names[3] { "OUTPUT", "GROWL", "CUTOFF" };
            constexpr float floorDb = -60.0f;
            const bool sounding = bass.uiNote.load() >= 0;
            auto row = metersArea.reduced (2, 5);
            const int each = row.getWidth() / 3;
            for (int meter = 0; meter < 3; ++meter)
            {
                auto section = row.removeFromLeft (each).reduced (8, 0);
                const auto title = section.removeFromTop (14); section.removeFromTop (2);
                const auto bar = section.removeFromTop (10).toFloat(); section.removeFromTop (2);
                const auto ticks = section.removeFromTop (12);

                float amount = 0.0f; juce::String value; bool filled = true;
                if (meter < 2)
                {
                    const float db = juce::Decibels::gainToDecibels (
                        meter == 0 ? bass.uiEnergy.load() : bass.uiHarmonics.load(), -100.0f);
                    amount = juce::jlimit (0.0f, 1.0f, (db - floorDb) / -floorDb);
                    value = db > floorDb ? juce::String (db, 1) + " dB" : juce::String ("silent");
                }
                else
                {
                    float hz = bass.uiCutoff.load();
                    if (hz <= 0.0f) hz = state.getRawParameterValue ("cutoff")->load();
                    amount = juce::jlimit (0.0f, 1.0f, std::log (hz / 35.0f) / std::log (20000.0f / 35.0f));
                    value = hz >= 1000.0f ? juce::String (hz / 1000.0f, 2) + " kHz"
                                          : juce::String (juce::roundToInt (hz)) + " Hz";
                    filled = sounding;      // between notes only a mark shows where the filter rests
                }

                graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                graphics.setColour (ink); graphics.drawText (names[meter], title, juce::Justification::centredLeft);
                graphics.setColour (ink.withAlpha (amount > 0.004f && (meter < 2 || sounding) ? 1.0f : 0.6f));
                graphics.drawText (value, title, juce::Justification::centredRight);

                graphics.setColour (well); graphics.fillRoundedRectangle (bar, 3);
                if (filled && amount > 0.004f)
                {
                    graphics.setColour (colours[meter]);
                    graphics.fillRoundedRectangle (bar.withWidth (juce::jmax (3.0f, bar.getWidth() * amount)), 3);
                }
                if (meter == 2)
                {
                    graphics.setColour (colours[meter].withAlpha (sounding ? 1.0f : 0.55f));
                    graphics.fillRect (juce::jlimit (bar.getX(), bar.getRight() - 2.0f,
                                                     bar.getX() + bar.getWidth() * amount - 1.0f),
                                       bar.getY() - 1.0f, 2.0f, bar.getHeight() + 2.0f);
                }

                // The scale: decibels for the two levels, frequency for the filter.
                graphics.setFont (juce::FontOptions (10.0f));
                const auto tick = [&] (float position, const char* text, bool atRightEdge)
                {
                    const float x = bar.getX() + bar.getWidth() * position;
                    graphics.setColour (juce::Colours::black.withAlpha (0.45f));
                    if (! atRightEdge) graphics.fillRect (x - 0.5f, bar.getY(), 1.0f, bar.getHeight());
                    graphics.setColour (ink.withAlpha (0.8f));
                    if (atRightEdge)
                        graphics.drawText (text, ticks.withLeft (ticks.getRight() - 30), juce::Justification::centredRight);
                    else
                        graphics.drawText (text, juce::Rectangle<int> ((int) x - 15, ticks.getY(), 30, ticks.getHeight()),
                                           juce::Justification::centred);
                };
                if (meter < 2)
                {
                    tick (0.2f, "-48", false); tick (0.4f, "-36", false); tick (0.6f, "-24", false);
                    tick (0.8f, "-12", false); tick (1.0f, "0", true);
                }
                else
                {
                    const auto at = [] (float hz) { return std::log (hz / 35.0f) / std::log (20000.0f / 35.0f); };
                    tick (at (100.0f), "100", false); tick (at (1000.0f), "1k", false); tick (at (10000.0f), "10k", false);
                }
            }
        }

        void drawRivets (juce::Graphics& graphics)
        {
            for (auto point : std::array<juce::Point<float>, 4> {{ {8,8},{1112,8},{8,712},{1112,712} }})
            {
                graphics.setColour (juce::Colour (0xff425861)); graphics.fillEllipse (point.x - 3, point.y - 3, 6, 6);
                graphics.setColour (juce::Colour (0xff0A141A)); graphics.drawLine (point.x - 2, point.y, point.x + 2, point.y, 1);
            }
        }

        BassProcessor& bass; juce::TooltipWindow tooltipWindow { this, 600 }; juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF base, brass, aqua, coral;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox waveBox, subBox, priorityBox;
        std::unique_ptr<ComboAttachment> waveAttachment, subAttachment, priorityAttachment;
        juce::ToggleButton phaseLock, legato;
        std::vector<std::unique_ptr<ButtonAttachment>> toggleAttachments;
        juce::Rectangle<int> sourceCard, scopeCard, filterCard, articulationCard, transientCard, scopeArea, metersArea;
        juce::Rectangle<int> waveCaption, subCaption, priorityCaption;
    };
}
