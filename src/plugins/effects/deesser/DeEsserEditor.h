#pragma once

#include "DeEsser.h"
#include "core/PluginUI.h"
#include "dsp/Biquad.h"
#include <map>
#include <cmath>

namespace dishsoap
{
    // Visual de-esser. Left: the controls (Frequency / Width / Threshold / Ratio
    // / Range / Attack / Release + Mode + Listen). Right: a DETECTION strip that
    // shows the sibilance band it's listening to, and a DE-ESSING graph that
    // scrolls the band level against the threshold (top) and the gain reduction
    // over time (bottom) — so you can see exactly how much de-essing is happening
    // and when. A live reduction meter sits on the far right.
    class DeEsserEditor : public juce::AudioProcessorEditor,
                          private juce::Timer
    {
    public:
        explicit DeEsserEditor (DeEsserProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            addKnob ("freq", "Frequency"); addKnob ("width", "Focus");
            addKnob ("threshold", "Threshold"); addKnob ("ratio", "Ratio");
            addKnob ("range", "Range");    addKnob ("attack", "Attack");
            addKnob ("release", "Release");

            // Read-outs with their units (after the attachments are made).
            // Focus is a Q: a plain number.
            pui::showAsFrequency (dial ("freq"));
            pui::showUnit (dial ("threshold"), " dB");
            pui::showUnit (dial ("ratio"), ":1");
            pui::showUnit (dial ("range"), " dB");
            pui::showUnit (dial ("attack"), " ms");
            pui::showUnit (dial ("release"), " ms");

            // The processor's Split and Wide, named for what each turns down.
            modeBox.addItem ("Band only", 1);
            modeBox.addItem ("Whole sound", 2);
            modeBox.setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
            modeBox.setColour (juce::ComboBox::textColourId, pui::text);
            modeBox.setColour (juce::ComboBox::outlineColourId, pui::line);
            addAndMakeVisible (modeBox);
            modeAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "mode", modeBox);

            listenButton.setButtonText ("LISTEN TO THE BAND");
            listenButton.setClickingTogglesState (true);
            listenButton.setColour (juce::TextButton::buttonColourId, pui::panelHi);
            listenButton.setColour (juce::TextButton::buttonOnColourId, pui::warn);
            listenButton.setColour (juce::TextButton::textColourOffId, pui::dim);
            listenButton.setColour (juce::TextButton::textColourOnId, pui::bg0);
            addAndMakeVisible (listenButton);
            listenAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "listen", listenButton);

            modeBox.setTooltip ("What is turned down when sibilance is found. Band only (Split) turns down just the sibilance band; "
                                "Whole sound (Wide) turns down everything for that moment. Not heard while LISTEN is on.");
            listenButton.setTooltip ("Plays only the band being listened for, so you can set Frequency and Focus on the sibilance.");
            dial ("width").setTooltip ("How narrow the band being listened for is: higher is narrower.");
            dial ("range").setTooltip ("The most the sibilance is ever turned down.");
            updateActive();

            // The window is sized from the knob grid (pui::knobgrid), so every dial
            // keeps its room however many controls the editor has.
            setSize (24 + controlsWidth + 12 + 472, 36 + 20 + 20 + 18 + pui::knobgrid::control + 6 + pui::knobgrid::height (gridRows));
            startTimerHz (30);
        }
        ~DeEsserEditor() override { stopTimer(); setLookAndFeel (nullptr); }
        void timerCallback() override { updateActive(); repaint(); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("De-esser", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 VOCAL"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, controlsCard.toFloat());
            card (g, freqCard.toFloat());
            card (g, activityCard.toFloat());
            card (g, grCard.toFloat());
            head (g, controlsCard, "DETECTION AND REDUCTION");
            head (g, freqCard, "DETECTION BAND");
            head (g, activityCard, "SIBILANCE AND REDUCTION OVER TIME");
            head (g, grCard, "REDUCTION");

            for (auto& [id, k] : knobs)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }
            g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
            g.drawText ("Turn down", modeLabel, juce::Justification::centred);

            paintFreq     (g, freqCard.reduced (12).withTrimmedTop (14));
            paintActivity (g, activityCard.reduced (12).withTrimmedTop (14));
            paintMeter    (g, grCard.reduced (8).withTrimmedTop (16));
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            controlsCard = body.removeFromLeft (controlsWidth); body.removeFromLeft (12);
            grCard = body.removeFromRight (96); body.removeFromRight (12);
            freqCard = body.removeFromTop (104); body.removeFromTop (12);
            activityCard = body;

            auto cc = controlsCard.reduced (10); cc.removeFromTop (18);
            auto listenRow = cc.removeFromBottom (pui::knobgrid::control);
            listenButton.setBounds (listenRow.reduced (2, 0));
            cc.removeFromBottom (6);

            const juce::String order[7] = { "freq", "width", "threshold", "ratio", "range", "attack", "release" };
            const int cw = cc.getWidth() / gridColumns, chh = cc.getHeight() / gridRows;
            for (int i = 0; i < 8; ++i)
            {
                juce::Rectangle<int> cell (cc.getX() + (i % gridColumns) * cw, cc.getY() + (i / gridColumns) * chh, cw, chh);
                if (i < 7)
                {
                    auto& k = knobs[order[i]];
                    k.labelArea = cell.removeFromTop (pui::knobgrid::label);
                    k.slider->setBounds (pui::knobgrid::knobArea (cell));
                }
                else
                {
                    // The drop-down takes the last two cells, so its choices read in full.
                    cell.setWidth (cc.getRight() - cell.getX());
                    modeLabel = cell.removeFromTop (pui::knobgrid::label);
                    modeBox.setBounds (pui::knobgrid::knobArea (cell).withSizeKeepingCentre (cell.getWidth() - 12, pui::knobgrid::control));
                }
            }
        }

    private:
        float raw (const char* id) const { return state.getRawParameterValue (id)->load(); }
        juce::Slider& dial (const char* id) { return *knobs[id].slider; }

        // LISTEN plays the detection band alone, so Split or Wide is not heard.
        void updateActive()
        {
            pui::setActive (modeBox, raw ("listen") < 0.5f);
        }

        void paintFreq (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto r = area.toFloat();
            displayPanel (g, r);

            const float freq = raw ("freq"), width = raw ("width");
            const double drawSr = 48000.0;
            dsp::Biquad bp; bp.makeBandpass (drawSr, freq, width);

            const float logLo = std::log (1500.0f), logHi = std::log (16000.0f);
            auto X = [&] (float f) { return r.getX() + (std::log (f) - logLo) / (logHi - logLo) * r.getWidth(); };
            const float topY = r.getY() + 4.0f, botY = r.getBottom() - 14.0f, h = botY - topY;

            // Frequency grid + labels (16 kHz is the right edge, so it has a line only).
            g.setFont (juce::FontOptions (10.0f));
            for (float f : { 2000.0f, 4000.0f, 8000.0f, 16000.0f })
            {
                const float x = X (f);
                g.setColour (line.withAlpha (0.35f)); g.drawVerticalLine ((int) x, topY, botY);
                if (f > 10000.0f) continue;
                g.setColour (faint);
                g.drawText (juce::String (juce::roundToInt (f / 1000.0f)) + " kHz",
                            (int) x - 24, (int) botY + 1, 48, 12, juce::Justification::centred);
            }

            // The detection bell (band-pass magnitude, peak = 1).
            juce::Path curve; bool started = false;
            for (float x = r.getX(); x <= r.getRight(); x += 2.0f)
            {
                const float t = (x - r.getX()) / r.getWidth();
                const float f = std::exp (logLo + t * (logHi - logLo));
                const float mag = (float) bp.magnitude ((double) f, drawSr);   // 0..1
                const float y = botY - juce::jlimit (0.0f, 1.0f, mag) * h * 0.82f;
                if (! started) { curve.startNewSubPath (x, y); started = true; }
                else curve.lineTo (x, y);
            }
            auto fillP = curve;
            fillP.lineTo (r.getRight(), botY); fillP.lineTo (r.getX(), botY); fillP.closeSubPath();
            g.setColour (accent.withAlpha (0.16f)); g.fillPath (fillP);
            g.setColour (accent); g.strokePath (curve, juce::PathStrokeType (1.6f));

            // Centre-frequency marker, its value on a dark tab beside the line,
            // on whichever side has room.
            const float xc = X (freq);
            g.setColour (accent2.withAlpha (0.8f));
            g.drawVerticalLine ((int) xc, topY, botY);
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            const int tabW = 60;
            const int tabX = xc + 4.0f + (float) tabW < r.getRight() - 3.0f ? (int) xc + 4 : (int) xc - 4 - tabW;
            const juce::Rectangle<int> tab (tabX, (int) topY, tabW, 14);
            g.setColour (bg0.withAlpha (0.85f));
            g.fillRoundedRectangle (tab.toFloat(), 3.0f);
            g.setColour (accent2);
            g.drawText (juce::String (freq / 1000.0f, 2) + " kHz", tab, juce::Justification::centred);
        }

        void paintActivity (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto r = area.toFloat();
            displayPanel (g, r);

            const int   N    = DeEsserProcessor::scopeN;
            const int   wpos = proc.scopeWrite.load (std::memory_order_relaxed);
            const float thresh = raw ("threshold");
            const float range  = juce::jmax (6.0f, raw ("range"));

            const float bandH  = r.getHeight() * 0.40f;
            auto bandArea = r.withHeight (bandH);
            auto redArea  = r.withTrimmedTop (bandH + 4.0f);

            // ---- sibilance level vs threshold (top lane) ----
            auto bandDbToY = [&] (float db)
            { return bandArea.getBottom() - juce::jlimit (0.0f, 1.0f, (db + 72.0f) / 72.0f) * bandArea.getHeight(); };

            for (int i = 0; i < N; ++i)
            {
                const int idx = (wpos + i) % N;
                const float db = juce::jlimit (-72.0f, 0.0f, proc.bandHist[(size_t) idx].load (std::memory_order_relaxed));
                const float x  = r.getX() + (float) i / (float) (N - 1) * r.getWidth();
                g.setColour (dim.withAlpha (0.5f));
                g.drawVerticalLine ((int) x, bandDbToY (db), bandArea.getBottom());
            }
            // Threshold line — band peaks crossing this is what gets ducked.
            const float thY = bandDbToY (thresh);
            g.setColour (warn.withAlpha (0.85f));
            g.drawHorizontalLine ((int) thY, r.getX(), r.getRight());
            // Names on dark tabs, so they read over the level bars.
            g.setFont (juce::FontOptions (10.0f));
            const auto tabText = [&g] (const juce::String& t, juce::Rectangle<int> box, juce::Colour colour)
            {
                g.setColour (bg0.withAlpha (0.85f));
                g.fillRoundedRectangle (box.toFloat(), 3.0f);
                g.setColour (colour);
                g.drawText (t, box, juce::Justification::centred);
            };
            tabText ("Threshold " + juce::String (thresh, 0) + " dB",
                     { (int) r.getX() + 3, (int) juce::jmax (r.getY() + 1.0f, thY - 15.0f), 100, 14 }, warn);
            tabText ("Sibilance level", { (int) r.getRight() - 89, (int) bandArea.getY() + 2, 86, 14 }, dim);

            // ---- gain reduction over time (bottom lane) ----
            g.setColour (line.withAlpha (0.3f));
            g.drawHorizontalLine ((int) redArea.getY(), r.getX(), r.getRight());
            for (int i = 0; i < N; ++i)
            {
                const int idx = (wpos + i) % N;
                const float gr = juce::jlimit (0.0f, range, proc.grHist[(size_t) idx].load (std::memory_order_relaxed));
                const float x  = r.getX() + (float) i / (float) (N - 1) * r.getWidth();
                const float hh = gr / range * redArea.getHeight();
                g.setColour (accent.withAlpha (0.9f));
                g.drawVerticalLine ((int) x, redArea.getBottom() - hh, redArea.getBottom());
            }
            tabText ("Reduction", { (int) r.getX() + 3, (int) redArea.getY() + 2, 62, 14 }, faint.brighter (0.2f));

            // Live reduction readout.
            const float grNow = proc.uiGrDb.load (std::memory_order_relaxed);
            g.setColour (grNow > 0.5f ? accent2 : faint);
            g.setFont (juce::FontOptions (13.0f).withStyle ("Bold"));
            g.drawText (grNow < 0.05f ? juce::String ("0.0 dB") : "-" + juce::String (grNow, 1) + " dB",
                        (int) r.getRight() - 90, (int) redArea.getY() + 2, 86, 16, juce::Justification::right);
        }

        // How far the sound is being turned down right now: the bar rises
        // from 0 dB at the bottom to the Range at the top, with the number
        // under it.
        void paintMeter (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto readout = area.removeFromBottom (14).expanded (6, 0);
            area.removeFromBottom (2);
            auto scale = area.removeFromLeft (30);
            auto r = area.toFloat();
            displayPanel (g, r, 3.0f);
            const float range = juce::jmax (6.0f, raw ("range"));
            const float gr    = juce::jlimit (0.0f, range, proc.uiGrDb.load (std::memory_order_relaxed));
            const float frac  = gr / range;
            auto fill = r.withTop (r.getY() + (1.0f - frac) * r.getHeight());
            g.setColour (frac > 0.75f ? danger : frac > 0.4f ? warn : accent2);
            g.fillRoundedRectangle (fill.reduced (2.0f), 3.0f);

            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("-" + juce::String (juce::roundToInt (range)), scale.getX(), (int) r.getY(),
                        scale.getWidth() - 4, 12, juce::Justification::centredRight);
            g.drawText ("0", scale.getX(), (int) r.getBottom() - 12, scale.getWidth() - 4, 12,
                        juce::Justification::centredRight);
            g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
            g.drawText (gr < 0.05f ? juce::String ("0.0 dB") : "-" + juce::String (gr, 1) + " dB",
                        readout, juce::Justification::centred);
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
            k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, pui::knobgrid::value);
            k.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            k.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (*k.slider);
            k.attach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *k.slider);
            knobs[id] = std::move (k);
        }

        DeEsserProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox modeBox;
        juce::TextButton listenButton;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> modeAttach;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>   listenAttach;
        juce::Rectangle<int> controlsCard, freqCard, activityCard, grCard, modeLabel;

        // The knob grid, and the width of the card that holds it.
        static constexpr int gridColumns = 3, gridRows = 3;
        static constexpr int controlsWidth = 20 + pui::knobgrid::width (gridColumns);

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DeEsserEditor)
    };
}
