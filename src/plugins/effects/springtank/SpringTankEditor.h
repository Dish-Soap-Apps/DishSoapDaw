#pragma once

#include "SpringTank.h"
#include "core/PluginUI.h"

#include <array>
#include <cmath>
#include <map>

namespace dishsoap
{
    class SpringTankEditor final : public juce::AudioProcessorEditor, private juce::Timer
    {
    public:
        explicit SpringTankEditor (SpringTankProcessor& owner)
            : juce::AudioProcessorEditor (owner), proc (owner), state (owner.getState())
        {
            gold.arc = juce::Colour (0xffFFD166); cyan.arc = juce::Colour (0xff55E6E0);
            coral.arc = juce::Colour (0xffFF7B72); steel.arc = juce::Colour (0xff9AA9C4);
            setLookAndFeel (&base);
            setTitle ("Dish Soap Spring Tank physical spring reverb");
            setDescription ("Dispersive coupled springs with transient drip, drive, stereo tank geometry and a physical kick gesture.");
            addKnob ("size", "TANK SIZE", &steel); addKnob ("decay", "DECAY", &steel);
            addKnob ("tension", "TENSION", &gold); addKnob ("damping", "DAMPING", &gold);
            addKnob ("dispersion", "DISPERSION", &cyan); addKnob ("coupling", "COUPLING", &cyan);
            addKnob ("drive", "INPUT DRIVE", &coral); addKnob ("drip", "DRIP", &coral);
            addKnob ("dripTone", "DRIP TONE", &coral); addKnob ("predelay", "PRE-DELAY", &steel);
            addKnob ("width", "STEREO WIDTH", &cyan); addKnob ("tone", "OUTPUT TONE", &cyan);
            addKnob ("mix", "MIX", &cyan); addKnob ("output", "OUTPUT", &cyan);

            // Read-outs say what their number is.
            pui::showUnit (*knobs["size"].slider, "x");
            pui::showUnit (*knobs["decay"].slider, " s");
            for (const auto* id : { "tension", "damping", "dispersion", "coupling", "drive",
                                    "drip", "dripTone", "width", "mix" })
                pui::showAsPercent (*knobs[id].slider);
            pui::showUnit (*knobs["predelay"].slider, " ms");
            pui::showAsFrequency (*knobs["tone"].slider);
            pui::showUnit (*knobs["output"].slider, " dB");
            knobs["dripTone"].slider->setTooltip ("DRIP TONE: the pitch and length of the drip. "
                                                  "It applies when Drip is above zero.");

            modelBox.addItemList ({ "COMPACT", "STUDIO", "LONG", "BROKEN" }, 1);
            modelBox.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff141A24));
            modelBox.setColour (juce::ComboBox::textColourId, pui::text);
            modelBox.setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff536079));
            addAndMakeVisible (modelBox);
            modelAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
                state, "model", modelBox);

            kickButton.setButtonText ("KICK THE TANK");
            kickButton.setTooltip ("Strike the spring enclosure to excite a bounded physical crash");
            kickButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff4E2830));
            kickButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffFF7B72));
            kickButton.setColour (juce::TextButton::textColourOffId, juce::Colour (0xffFFD7D2));
            kickButton.onClick = [this] { proc.triggerPhysicalKick(); };
            addAndMakeVisible (kickButton);
            setSize (1120, 720); refreshActive(); startTimerHz (30);
        }

        ~SpringTankEditor() override
        {
            stopTimer(); setLookAndFeel (nullptr);
            for (auto& [id, knob] : knobs) { juce::ignoreUnused (id); knob.slider->setLookAndFeel (nullptr); }
        }

        void timerCallback() override
        {
            // Each coil's ripple travels only while its own spring is ringing
            // (or the tank has just been kicked): a silent tank sits still.
            const float kick = juce::jlimit (0.0f, 1.0f, proc.uiKickFlash.load());
            for (size_t spring = 0; spring < 4; ++spring)
            {
                const float ringing = juce::jlimit (0.0f, 1.0f,
                    proc.uiLineEnergy[spring].load (std::memory_order_relaxed) * 3.5f + kick);
                if (ringing > 0.004f)
                    coilPhase[spring] = std::fmod (coilPhase[spring] + (0.25f + ringing * 0.75f) * (1.0f + (float) spring * .19f),
                                                   juce::MathConstants<float>::twoPi);
            }
            refreshActive(); repaint (tankArea.expanded (4)); repaint (meterArea);
        }

        void paint (juce::Graphics& g) override
        {
            pui::background (g, getLocalBounds().toFloat());
            g.setColour (juce::Colour (0xffB7C4D8)); g.fillRoundedRectangle (16, 12, 18, 13, 5);
            g.setColour (juce::Colour (0xffFFD166)); g.drawLine (19, 18, 31, 18, 2);
            g.setColour (pui::text); g.setFont (juce::FontOptions (17).withStyle ("Bold"));
            g.drawText ("Spring Tank", 42, 0, 280, 38, juce::Justification::centredLeft);
            g.setColour (pui::faint); g.setFont (juce::FontOptions (10));
            g.drawText ("DISH SOAP  |  ELECTROMECHANICAL REVERBERATOR", 0, 0, getWidth() - 16, 38,
                        juce::Justification::centredRight);
            pui::card (g, mechanicsCard.toFloat()); pui::card (g, tankCard.toFloat());
            pui::card (g, colourCard.toFloat()); pui::card (g, outputCard.toFloat());
            heading (g, mechanicsCard, "SPRINGS AND DECAY", juce::Colour (0xffFFD166));
            heading (g, tankCard, "INSIDE THE TANK: FOUR SPRINGS", juce::Colour (0xffB7C4D8));
            heading (g, colourCard, "DRIVE, DRIP AND TONE", juce::Colour (0xffFF7B72));
            heading (g, outputCard, "LEVELS AND OUTPUT", juce::Colour (0xff55E6E0));
            g.setColour (pui::dim); g.setFont (juce::FontOptions (10).withStyle ("Bold"));
            g.drawText ("TANK TYPE", modelLabel, juce::Justification::centredLeft);
            for (auto& [id, knob] : knobs) { juce::ignoreUnused (id); g.drawText (knob.label, knob.labelArea, juce::Justification::centred); }
            paintTank (g, tankArea); paintMeters (g, meterArea);
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (38); body.reduce (12, 10);
            auto upper = body.removeFromTop (510); body.removeFromTop (10); outputCard = body;
            mechanicsCard = upper.removeFromLeft (252); upper.removeFromLeft (10);
            colourCard = upper.removeFromRight (292); upper.removeFromRight (10); tankCard = upper;
            auto mechanics = mechanicsCard.reduced (11).withTrimmedTop (24);
            modelLabel = mechanics.removeFromTop (13); modelBox.setBounds (mechanics.removeFromTop (36));
            mechanics.removeFromTop (7); layoutGrid (mechanics, { "size", "decay", "tension", "damping", "dispersion", "coupling" }, 2);
            tankArea = tankCard.reduced (12).withTrimmedTop (24);
            auto colourArea = colourCard.reduced (10).withTrimmedTop (23);
            auto button = colourArea.removeFromBottom (44); kickButton.setBounds (button.reduced (10, 4));
            layoutGrid (colourArea, { "drive", "drip", "dripTone", "predelay", "width", "tone" }, 2);
            auto output = outputCard.reduced (12).withTrimmedTop (23);
            meterArea = output.removeFromLeft (output.getWidth() - 246); output.removeFromLeft (8);
            layoutRow (output, { "mix", "output" });
        }

    private:
        struct Knob
        {
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
            juce::String label; juce::Rectangle<int> labelArea;
        };

        void addKnob (const juce::String& id, const juce::String& label, juce::LookAndFeel* look)
        {
            Knob knob; knob.label = label;
            knob.slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag,
                                                          juce::Slider::TextBoxBelow);
            knob.slider->setLookAndFeel (look); knob.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 84, 14);
            knob.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            knob.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            knob.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            knob.slider->setTooltip (label); addAndMakeVisible (*knob.slider);
            knob.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                state, id, *knob.slider); knobs.emplace (id, std::move (knob));
        }

        // Fades the dial the processor is ignoring right now: with no drip there is nothing to tune.
        void refreshActive()
        {
            pui::setActive (*knobs["dripTone"].slider, state.getRawParameterValue ("drip")->load() > 0.0005f);
        }

        void layoutGrid (juce::Rectangle<int> area, std::initializer_list<const char*> ids, int columns)
        {
            const int rows = ((int) ids.size() + columns - 1) / columns;
            const int width = area.getWidth() / columns, height = area.getHeight() / rows;
            int index = 0;
            for (auto* id : ids)
            {
                auto cell = juce::Rectangle<int> (area.getX() + index % columns * width,
                    area.getY() + index / columns * height, width, height);
                // Name, then dial, then read-out, with the row gap under the
                // read-out so it never sits against the next row's name.
                auto& knob = knobs[id]; knob.labelArea = cell.removeFromTop (pui::knobgrid::label);
                cell.removeFromBottom (pui::knobgrid::rowGap);
                knob.slider->setBounds (cell.reduced (4, 1)); ++index;
            }
        }

        void layoutRow (juce::Rectangle<int> area, std::initializer_list<const char*> ids)
        {
            const int width = area.getWidth() / (int) ids.size();
            for (auto* id : ids)
            {
                auto cell = area.removeFromLeft (width); auto& knob = knobs[id];
                knob.labelArea = cell.removeFromTop (14); knob.slider->setBounds (cell.reduced (4, 0));
            }
        }

        void heading (juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& text, juce::Colour colour)
        {
            g.setColour (colour.withAlpha (.94f)); g.setFont (juce::FontOptions (10).withStyle ("Bold"));
            g.drawText (text, bounds.getX() + 12, bounds.getY() + 7, bounds.getWidth() - 24, 12,
                        juce::Justification::centredLeft);
        }

        void paintTank (juce::Graphics& g, juce::Rectangle<int> bounds)
        {
            auto panel = bounds.toFloat(); pui::displayPanel (g, panel, 14); panel.reduce (8, 8);
            g.setGradientFill ({ juce::Colour (0xff2A3038), panel.getX(), panel.getY(),
                                 juce::Colour (0xff0B1017), panel.getRight(), panel.getBottom(), false });
            g.fillRoundedRectangle (panel, 10); g.setColour (juce::Colour (0xff667085));
            g.drawRoundedRectangle (panel, 10, 2);
            auto inner = panel.reduced (28, 34);
            g.setColour (juce::Colour (0xff161B22)); g.fillRoundedRectangle (inner, 7);
            g.setColour (juce::Colour (0xffAAB5C8).withAlpha (.5f)); g.drawRoundedRectangle (inner, 7, 1.5f);

            static const juce::Colour driver (0xffD38B4B), pickup (0xff55E6E0), ringingGold (0xffFFD166);

            // What the parts are.
            auto key = juce::Rectangle<int> ((int) inner.getX(), (int) panel.getY() + 10,
                                             (int) inner.getWidth(), 16);
            pui::legendKey (g, key, driver, "Driver: sound in");
            pui::legendKey (g, key, pickup, "Pickup: sound out");
            pui::legendKey (g, key, ringingGold, "Coil turns gold as it rings");

            // The tank always runs four springs; the chassis sets how long they
            // are. Each spring's travel time follows the same sum the sound uses.
            const int model = juce::jlimit (0, 3, proc.uiTankModel.load());
            constexpr std::array<float, 4> baseDelayMs { 29.7f, 37.1f, 43.9f, 53.3f };
            constexpr std::array<float, 4> modelScales { .72f, 1.0f, 1.28f, 1.12f };
            const float size = state.getRawParameterValue ("size")->load();
            const float tension = state.getRawParameterValue ("tension")->load();
            const float kick = juce::jlimit (0.0f, 1.0f, proc.uiKickFlash.load());

            g.saveState();
            g.reduceClipRegion (inner.toNearestInt());
            for (int spring = 0; spring < 4; ++spring)
            {
                const float energy = juce::jlimit (0.0f, 1.0f,
                    proc.uiLineEnergy[(size_t) spring].load (std::memory_order_relaxed) * 3.5f);
                // Each spring (its name 36 px above, its end balls 13 px below)
                // sits in the middle of its quarter of the box, so the space
                // above the first and below the last is the same.
                const float y = inner.getY() + inner.getHeight() * ((float) spring + 0.5f) / 4.0f + 11.5f;
                const float left = inner.getX() + 25, right = inner.getRight() - 25;
                g.setColour (driver); g.fillEllipse (left - 13, y - 13, 26, 26);
                g.setColour (pickup); g.fillEllipse (right - 13, y - 13, 26, 26);
                juce::Path coil; const int turns = 27 + spring * 3;
                for (int point = 0; point <= 240; ++point)
                {
                    const float xNorm = (float) point / 240.0f;
                    const float x = juce::jmap (xNorm, left + 10, right - 10);
                    const float envelope = std::sin (juce::MathConstants<float>::pi * xNorm);
                    const float vibration = (3.5f + energy * 6.0f + kick * 8.0f) * envelope;
                    const float yy = y + std::sin (xNorm * (float) turns * juce::MathConstants<float>::twoPi
                                                   - coilPhase[(size_t) spring]) * vibration;
                    if (point == 0) coil.startNewSubPath (x, yy); else coil.lineTo (x, yy);
                }
                g.setColour (juce::Colour (0xffCAD4E5).interpolatedWith (ringingGold, energy));
                g.strokePath (coil, juce::PathStrokeType (2.2f));

                const float travelMs = baseDelayMs[(size_t) spring] * size * modelScales[(size_t) model]
                                       * (.90f + tension * .18f);
                g.setColour (pui::dim); g.setFont (juce::FontOptions (10));
                g.drawText ("SPRING " + juce::String (spring + 1) + "    " + juce::String (travelMs, 1) + " ms end to end",
                            juce::Rectangle<int> ((int) left - 13, (int) y - 36, 220, 13),
                            juce::Justification::centredLeft);
            }
            g.restoreState();

            const std::array<juce::String, 4> names { "COMPACT TANK", "STUDIO TANK", "LONG TANK", "BROKEN TANK" };
            const float springDb = juce::Decibels::gainToDecibels (proc.uiSpringEnergy.load(), -100.0f);
            auto status = panel.toNearestInt().reduced (14, 6).removeFromBottom (22);
            g.setColour (juce::Colours::black.withAlpha (.52f)); g.fillRoundedRectangle (status.toFloat(), 7);
            g.setColour (kick > .08f ? juce::Colour (0xffFF7B72) : juce::Colour (0xffFFD166));
            g.setFont (juce::FontOptions (10).withStyle ("Bold"));
            g.drawText (names[(size_t) model] + "   |   FOUR SPRINGS   |   "
                        + (kick > .08f ? juce::String ("KICKED")
                           : springDb > -60.0f ? "SPRINGS RINGING AT " + juce::String (springDb, 1) + " dB"
                                               : juce::String ("SPRINGS AT REST")),
                        status, juce::Justification::centred);
        }

        // Two level bars of the same size on one dB scale: the sound coming in
        // and the sound going out (dry and springs together, after Mix and Output).
        void paintMeters (juce::Graphics& g, juce::Rectangle<int> bounds)
        {
            auto panel = bounds.toFloat(); pui::displayPanel (g, panel, 8);
            auto area = bounds.reduced (10, 8);
            constexpr float lowDb = -48.0f;
            constexpr int nameWidth = 64;
            auto scaleRow = area.removeFromBottom (14); area.removeFromBottom (3);
            const int rowHeight = area.getHeight() / 2;
            const float barsTop = (float) area.getY() + 5.0f;
            const std::array<float, 2> values { proc.uiInputLevel.load(), proc.uiOutputLevel.load() };
            const std::array<juce::String, 2> names { "INPUT", "OUTPUT" };
            juce::Rectangle<float> bar;
            for (int index = 0; index < 2; ++index)
            {
                auto row = area.removeFromTop (rowHeight); g.setColour (pui::dim);
                g.setFont (juce::FontOptions (10).withStyle ("Bold"));
                g.drawText (names[(size_t) index], row.removeFromLeft (nameWidth), juce::Justification::centredLeft);
                bar = row.reduced (0, 5).toFloat();
                g.setColour (juce::Colour (0xff20293A)); g.fillRoundedRectangle (bar, 3);
                const float db = juce::Decibels::gainToDecibels (values[(size_t) index], -100.0f);
                const float filled = juce::jlimit (0.0f, 1.0f, (db - lowDb) / -lowDb);
                g.setColour (index ? pui::after : pui::before);
                if (filled > 0.0f) g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * filled), 3);
            }
            // The scale under both bars.
            g.setFont (juce::FontOptions (10));
            for (int db = (int) lowDb; db <= 0; db += 12)
            {
                const float x = bar.getX() + ((float) db - lowDb) / -lowDb * bar.getWidth();
                g.setColour (pui::line.withAlpha (0.7f));
                g.drawVerticalLine ((int) juce::jmin (x, bar.getRight() - 1.0f), barsTop, (float) scaleRow.getY());
                g.setColour (pui::faint);
                const juce::String label = db == 0 ? juce::String ("0 dB") : juce::String (db);
                const auto justification = db == (int) lowDb ? juce::Justification::centredLeft
                                         : db == 0 ? juce::Justification::centredRight
                                                   : juce::Justification::centred;
                const int labelX = db == (int) lowDb ? (int) x : db == 0 ? (int) x - 40 : (int) x - 20;
                g.drawText (label, labelX, scaleRow.getY(), 40, scaleRow.getHeight(), justification);
            }
        }

        SpringTankProcessor& proc; juce::TooltipWindow tooltipWindow { this, 600 }; juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF base, gold, cyan, coral, steel;
        std::map<juce::String, Knob> knobs; juce::ComboBox modelBox; juce::TextButton kickButton;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> modelAttachment;
        juce::Rectangle<int> mechanicsCard, tankCard, colourCard, outputCard, tankArea, meterArea, modelLabel;
        std::array<float, 4> coilPhase {};   // display only: how far each coil's ripple has travelled
    };
}
