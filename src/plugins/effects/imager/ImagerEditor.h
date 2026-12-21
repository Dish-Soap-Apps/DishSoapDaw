#pragma once

#include "Imager.h"
#include "core/PluginUI.h"
#include <map>

namespace dishsoap
{
    // Visual stereo imager. Left: Low/Mid/High width, the two crossover
    // frequencies, output Gain and a Mono fold. Right: a goniometer
    // (vectorscope) showing the stereo field going in (grey) and coming out
    // (green): tall = mono, wide = stereo, leaning towards L or R = louder on
    // that side. Under it a phase-correlation meter for the output, which
    // warns when the two sides are out of phase (they cancel in mono) and
    // reads "no signal" in silence instead of sitting at 0.
    class ImagerEditor : public juce::AudioProcessorEditor,
                         private juce::Timer
    {
    public:
        explicit ImagerEditor (ImagerProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            const char* ids[6]    = { "wlo", "wmid", "whi", "xlo", "xhi", "gain" };
            const char* labels[6] = { "Low width", "Mid width", "High width", "Low/mid split", "Mid/high split", "Gain" };
            for (int i = 0; i < 6; ++i) addKnob (ids[i], labels[i]);

            // Read-outs with their units (after the attachments are made).
            // A width of 100% leaves the band as it came in; 200% doubles its sides.
            for (auto* id : { "wlo", "wmid", "whi" })
            {
                pui::showAsPercent (dial (id));
                dial (id).setTooltip ("Stereo width of this band (100% = unchanged). Used when MONO is off.");
            }
            pui::showAsFrequency (dial ("xlo"));
            pui::showAsFrequency (dial ("xhi"));
            pui::showUnit (dial ("gain"), " dB");
            dial ("xlo").setTooltip ("Crossover: the frequency where the low band ends and the mid band begins.");
            dial ("xhi").setTooltip ("Crossover: the frequency where the mid band ends and the high band begins.");
            dial ("gain").setTooltip ("Output level.");

            auto styleUtilityBtn = [this] (juce::TextButton& b, const char* label,
                                           juce::Colour onCol, const char* tip)
            {
                b.setButtonText (label);
                b.setClickingTogglesState (true);
                b.setColour (juce::TextButton::buttonColourId, pui::panelHi);
                b.setColour (juce::TextButton::buttonOnColourId, onCol);
                b.setColour (juce::TextButton::textColourOffId, pui::dim);
                b.setColour (juce::TextButton::textColourOnId, pui::bg0);
                b.setTooltip (tip);
                addAndMakeVisible (b);
            };
            styleUtilityBtn (monoButton, "MONO",  pui::warn,    "Folds the whole sound to mono, whatever the width dials say.");
            styleUtilityBtn (invLButton, "INV L", pui::accent2, "Inverts polarity of the left channel (180 degrees).");
            styleUtilityBtn (invRButton, "INV R", pui::accent2, "Inverts polarity of the right channel (180 degrees).");
            styleUtilityBtn (swapButton, "SWAP",  pui::accent,  "Swaps left and right channels before width processing.");
            monoAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "mono", monoButton);
            invLAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "invert_l", invLButton);
            invRAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "invert_r", invRButton);
            swapAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "swap_lr", swapButton);

            balanceSlider.setSliderStyle (juce::Slider::LinearHorizontal);
            balanceSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 18);
            balanceSlider.setColour (juce::Slider::textBoxTextColourId, pui::dim);
            balanceSlider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            balanceSlider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            balanceSlider.setTooltip ("Stereo output balance (L / C / R).");
            addAndMakeVisible (balanceSlider);
            balanceAttach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, "balance", balanceSlider);
            balanceSlider.textFromValueFunction = [] (double v)
            {
                const int pct = juce::roundToInt (v * 100.0);
                if (pct == 0) return juce::String ("C");
                return pct < 0 ? juce::String (-pct) + "L" : juce::String (pct) + "R";
            };
            balanceSlider.updateText();

            updateActive();
            setSize (680, 404);
            startTimerHz (30);
        }
        ~ImagerEditor() override { stopTimer(); setLookAndFeel (nullptr); }
        void timerCallback() override { updateActive(); repaint(); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Imager", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 STEREO"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, controlsCard.toFloat());
            card (g, gonioCard.toFloat());
            card (g, corrCard.toFloat());
            head (g, controlsCard, "WIDTH PER BAND, AND OUTPUT");
            head (g, gonioCard, "STEREO FIELD, BEFORE AND AFTER");
            head (g, corrCard, "CORRELATION");

            for (auto& [id, k] : knobs)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }
            g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
            g.drawText ("Balance", balanceLabelArea, juce::Justification::centredLeft);

            paintGonio (g, gonioCard.reduced (12).withTrimmedTop (14));
            paintCorr  (g, corrCard, corrCard.reduced (12).withTrimmedTop (14));
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            controlsCard = body.removeFromLeft (272); body.removeFromLeft (12);
            corrCard = body.removeFromBottom (52); body.removeFromBottom (12);
            gonioCard = body;

            auto cc = controlsCard.reduced (10); cc.removeFromTop (18);
            auto utilRow = cc.removeFromBottom (pui::knobgrid::control);
            cc.removeFromBottom (8);
            const int btnGap = 6;
            const int btnW = (utilRow.getWidth() - 3 * btnGap) / 4;
            monoButton.setBounds (utilRow.removeFromLeft (btnW)); utilRow.removeFromLeft (btnGap);
            invLButton.setBounds (utilRow.removeFromLeft (btnW)); utilRow.removeFromLeft (btnGap);
            invRButton.setBounds (utilRow.removeFromLeft (btnW)); utilRow.removeFromLeft (btnGap);
            swapButton.setBounds (utilRow);

            auto balRow = cc.removeFromBottom (24);
            cc.removeFromBottom (8);
            balanceLabelArea = balRow.removeFromLeft (48);
            balanceSlider.setBounds (balRow);

            // A 3 x 2 grid of dials: the name just above each dial and a row
            // gap under each read-out (pui::knobgrid sizes, the dials taking
            // any spare height).
            const juce::String order[6] = { "wlo", "wmid", "whi", "xlo", "xhi", "gain" };
            namespace kg = pui::knobgrid;
            const int cw = cc.getWidth() / 3;
            const int dialRoom = juce::jlimit (kg::dial, cw - 8, (cc.getHeight() + kg::rowGap) / 2 - kg::rowGap - kg::label - kg::value);
            const int pitch = kg::label + dialRoom + kg::value + kg::rowGap;
            for (int i = 0; i < 6; ++i)
            {
                juce::Rectangle<int> cell (cc.getX() + (i % 3) * cw, cc.getY() + (i / 3) * pitch, cw, kg::label + dialRoom + kg::value);
                auto& k = knobs[order[i]];
                k.labelArea = cell.removeFromTop (kg::label);
                k.slider->setBounds (cell.reduced (4, 0));
            }
        }

    private:
        juce::Slider& dial (const char* id) { return *knobs[id].slider; }

        // MONO folds every band to the middle, whatever the width dials say.
        void updateActive()
        {
            const bool stereo = state.getRawParameterValue ("mono")->load() < 0.5f;
            for (auto* id : { "wlo", "wmid", "whi" })
                pui::setActive (dial (id), stereo);
        }

        // The stereo field: each moment of sound is a point, as far up as
        // its middle (L+R) and as far across as its sides (L-R), with the left
        // channel towards the left. Sound in the left channel only lies along
        // the diagonal marked L, the right along R; mono is a vertical line.
        void paintGonio (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            // Keep it square, centred.
            const float side = (float) juce::jmin (area.getWidth(), area.getHeight());
            juce::Rectangle<float> r (0.0f, 0.0f, side, side);
            r.setCentre ((float) area.getCentreX(), (float) area.getCentreY());
            displayPanel (g, r);

            const float cx = r.getCentreX(), cy = r.getCentreY();
            const float scale = side * 0.46f;

            // Guides: middle (vertical), sides (horizontal), and the two
            // diagonals a single channel lies along. The diagonals stop short
            // of their letters.
            g.setColour (line.withAlpha (0.3f));
            g.drawVerticalLine ((int) cx, r.getY() + 1.0f, r.getBottom() - 1.0f);
            g.drawHorizontalLine ((int) cy, r.getX() + 1.0f, r.getRight() - 1.0f);
            g.setColour (line.withAlpha (0.5f));
            g.drawLine (cx - scale + 14.0f, cy - scale + 14.0f, cx + scale, cy + scale, 1.0f);   // left only
            g.drawLine (cx + scale - 14.0f, cy - scale + 14.0f, cx - scale, cy + scale, 1.0f);   // right only
            g.setColour (dim); g.setFont (juce::FontOptions (10.5f).withStyle ("Bold"));
            g.drawText ("L", (int) (cx - scale) - 2, (int) (cy - scale) - 1, 14, 12, juce::Justification::centred);
            g.drawText ("R", (int) (cx + scale) - 12, (int) (cy - scale) - 1, 14, 12, juce::Justification::centred);
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("Mid", (int) cx + 4, (int) r.getY() + 3, 30, 12, juce::Justification::centredLeft);
            g.drawText ("Side", (int) r.getRight() - 34, (int) cy - 14, 30, 12, juce::Justification::centredRight);

            // The newest few milliseconds, going in and coming out.
            const int N = ImagerProcessor::scopeN;
            const int wpos = proc.scopeWrite.load (std::memory_order_relaxed);
            juce::Path in, out;
            for (int i = 0; i < N; ++i)
            {
                const auto slot = (size_t) ((wpos + i) % N);
                const auto point = [&] (float L, float R)
                {
                    return juce::Point<float> (cx - (L - R) * 0.5f * scale, cy - (L + R) * 0.5f * scale);
                };
                const auto a = point (proc.scopeInL[slot].load (std::memory_order_relaxed),
                                      proc.scopeInR[slot].load (std::memory_order_relaxed));
                const auto b = point (proc.scopeL[slot].load (std::memory_order_relaxed),
                                      proc.scopeR[slot].load (std::memory_order_relaxed));
                if (i == 0) { in.startNewSubPath (a); out.startNewSubPath (b); }
                else        { in.lineTo (a);          out.lineTo (b); }
            }
            g.saveState();
            g.reduceClipRegion (r.reduced (1.0f).toNearestInt());
            g.setColour (before.withAlpha (0.6f)); g.strokePath (in, juce::PathStrokeType (1.0f));
            g.setColour (after.withAlpha (0.9f));  g.strokePath (out, juce::PathStrokeType (1.2f));
            g.restoreState();

            // What the colours mean, to the left of the square; how to read
            // the shape, to the right.
            const int margin = (int) r.getX() - area.getX();
            if (margin >= 64)
            {
                auto row = juce::Rectangle<int> (area.getX(), (int) r.getY() + 2, margin - 4, 16);
                legendKey (g, row, before, "Before");
                row = juce::Rectangle<int> (area.getX(), (int) r.getY() + 20, margin - 4, 16);
                legendKey (g, row, after, "After");

                g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
                const int hintX = (int) r.getRight() + 8;
                g.drawText ("Tall: mono", hintX, (int) r.getY() + 4, margin - 8, 12, juce::Justification::centredLeft);
                g.drawText ("Wide: stereo", hintX, (int) r.getY() + 20, margin - 8, 12, juce::Justification::centredLeft);
            }
        }

        // How alike the two sides of the output are: +1 the same (mono), 0
        // unrelated (wide), below 0 out of phase, which cancels when the mix is
        // played in mono. The number and what it means go in the heading row.
        void paintCorr (juce::Graphics& g, juce::Rectangle<int> cardArea, juce::Rectangle<int> area)
        {
            using namespace pui;
            const bool stereo = proc.getTotalNumOutputChannels() >= 2;
            const bool valid = stereo && proc.uiCorrValid.load (std::memory_order_relaxed);
            const float corr = juce::jlimit (-1.0f, 1.0f, proc.uiCorr.load (std::memory_order_relaxed));

            // The scale: its two ends named, a tick at each half.
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("-1", area.removeFromLeft (20), juce::Justification::centredLeft);
            g.drawText ("+1", area.removeFromRight (20), juce::Justification::centredRight);
            auto r = area.toFloat();
            displayPanel (g, r, 3.0f);
            const float cx = r.getCentreX(), half = r.getWidth() * 0.5f - 3.0f;
            for (int tick = -2; tick <= 2; ++tick)
            {
                g.setColour (line.withAlpha (tick == 0 ? 0.9f : 0.45f));
                g.drawVerticalLine ((int) (cx + (float) tick * 0.5f * half), r.getY() + 2.0f, r.getBottom() - 2.0f);
            }

            juce::String reading = stereo ? "no signal" : "mono track: nothing to compare";
            juce::Colour colour = faint;
            if (valid)
            {
                colour = corr < 0.0f ? danger : corr < 0.4f ? warn : accent2;
                const float x = cx + corr * half;
                auto fill = corr >= 0.0f ? juce::Rectangle<float> (cx, r.getCentreY() - 3.0f, x - cx, 6.0f)
                                         : juce::Rectangle<float> (x, r.getCentreY() - 3.0f, cx - x, 6.0f);
                g.setColour (colour.withAlpha (0.8f)); g.fillRoundedRectangle (fill, 2.0f);
                g.setColour (colour); g.fillRoundedRectangle (x - 1.5f, r.getY() + 2.0f, 3.0f, r.getHeight() - 4.0f, 1.5f);
                reading = (corr >= 0.0f ? "+" : "") + juce::String (corr, 2)
                        + (corr < 0.0f ? "  out of phase: cancels in mono" : corr < 0.4f ? "  wide" : "  mono-safe");
            }
            g.setColour (colour); g.setFont (juce::FontOptions (10.5f));
            g.drawText (reading, cardArea.getX() + 110, cardArea.getY() + 6, cardArea.getWidth() - 122, 13,
                        juce::Justification::centredRight);
        }

        void head (juce::Graphics& g, juce::Rectangle<int> c, const juce::String& t)
        {
            g.setColour (pui::accent.withAlpha (0.9f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (t, c.getX() + 12, c.getY() + 7, c.getWidth() - 24, 12, juce::Justification::centredLeft);
        }

        struct Knob { std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attach;
            juce::String label; juce::Rectangle<int> labelArea; };

        void addKnob (const juce::String& id, const juce::String& label)
        {
            Knob k; k.label = label;
            k.slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
            k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 72, pui::knobgrid::value);
            k.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            k.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (*k.slider);
            k.attach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *k.slider);
            knobs[id] = std::move (k);
        }

        ImagerProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        juce::TextButton monoButton, invLButton, invRButton, swapButton;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> monoAttach, invLAttach, invRAttach, swapAttach;
        juce::Slider balanceSlider;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> balanceAttach;
        juce::Rectangle<int> balanceLabelArea;
        juce::Rectangle<int> controlsCard, gonioCard, corrCard;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ImagerEditor)
    };
}
