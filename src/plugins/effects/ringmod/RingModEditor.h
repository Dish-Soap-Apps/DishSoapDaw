#pragma once

#include "RingMod.h"
#include "core/PluginUI.h"
#include "dsp/Lfo.h"
#include <map>
#include <cmath>

namespace dishsoap
{
    // Visual ring modulator / frequency shifter. Left: Mode + Carrier shape, then Frequency /
    // LFO Rate / LFO Depth / Spread / Tone / Mix. Right: 8 ms of the carrier that
    // was really applied (cyan, top lane) and, under it on the same time axis,
    // the sound going in (grey) and coming out (green), with a key, the live
    // carrier frequency and a time axis.
    class RingModEditor : public juce::AudioProcessorEditor,
                          private juce::Timer
    {
    public:
        explicit RingModEditor (RingModProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            for (auto* c : { &modeBox, &shapeBox })
            {
                c->setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
                c->setColour (juce::ComboBox::textColourId, pui::text);
                c->setColour (juce::ComboBox::outlineColourId, pui::line);
                addAndMakeVisible (*c);
            }
            modeBox.addItemList ({ "Ring", "Shift Up", "Shift Down" }, 1);
            shapeBox.addItemList ({ "Sine", "Triangle", "Saw", "Square" }, 1);
            modeAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "mode", modeBox);
            shapeAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "shape", shapeBox);

            const char* ids[6]    = { "freq", "lforate", "lfodepth", "spread", "tone", "mix" };
            const char* labels[6] = { "Frequency", "LFO Rate", "LFO Depth", "Spread", "Tone", "Mix" };
            for (int i = 0; i < 6; ++i) addKnob (ids[i], labels[i]);

            // Read-outs with their units (after the attachments are made).
            // The carrier runs from 1 Hz, where tenths of a hertz are heard
            // as the beat rate, so low values keep one decimal.
            auto& freq = dial ("freq");
            pui::showAsFrequency (freq);
            freq.textFromValueFunction = [] (double value)
            {
                if (value < 100.0)  return juce::String (value, 1) + " Hz";
                if (value < 1000.0) return juce::String (juce::roundToInt (value)) + " Hz";
                return juce::String (value / 1000.0, 2) + " kHz";
            };
            freq.updateText();

            // The wobble is off at a rate of 0 (the processor skips it).
            auto& rate = dial ("lforate");
            rate.textFromValueFunction = [] (double value)
            {
                return value <= 0.0 ? juce::String ("Off") : juce::String (value, 2) + " Hz";
            };
            rate.valueFromTextFunction = [] (const juce::String& text)
            {
                return text.trim().equalsIgnoreCase ("off")
                         ? 0.0 : text.retainCharacters ("0123456789.").getDoubleValue();
            };
            rate.updateText();

            pui::showAsPercent (dial ("lfodepth"));     // share of the carrier frequency

            // Spread turns the right channel's carrier up to half a cycle on.
            auto& spread = dial ("spread");
            spread.textFromValueFunction = [] (double value)
            {
                return juce::String (juce::roundToInt (value * 180.0)) + juce::String::fromUTF8 ("\xC2\xB0");
            };
            spread.valueFromTextFunction = [] (const juce::String& text)
            {
                return text.retainCharacters ("0123456789.").getDoubleValue() / 180.0;
            };
            spread.updateText();

            pui::showAsFrequency (dial ("tone"));
            pui::showAsPercent (dial ("mix"));

            modeBox.setTooltip ("Ring multiplies the sound by the carrier; Shift Up and Shift Down move every frequency of the sound by the carrier frequency.");
            shapeBox.setTooltip ("Carrier shape. Used in Ring mode; the Shift modes always use a sine.");
            dial ("spread").setTooltip ("Starts the right channel's carrier later in its cycle than the left's, for a wider sound.");
            dial ("tone").setTooltip ("Turns down the treble of the effected sound above this frequency.");
            dial ("lforate").setTooltip ("How fast the carrier frequency wobbles. Off at 0; needs LFO Depth above 0 to be heard.");
            dial ("lfodepth").setTooltip ("How far the carrier frequency wobbles. Used when LFO Rate is above 0.");
            updateActive();

            setSize (680, 330);
            startTimerHz (30);
        }
        ~RingModEditor() override { stopTimer(); setLookAndFeel (nullptr); }
        void timerCallback() override { updateActive(); repaint(); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Ring Mod", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 MODULATION"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, controlsCard.toFloat());
            card (g, scopeCard.toFloat());
            head (g, controlsCard, "CARRIER AND MIX");
            head (g, scopeCard, "CARRIER AND SOUND, 8 MS");

            for (auto& [id, k] : knobs)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }
            // What each drop-down chooses.
            g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
            g.drawText ("Mode", modeCaption, juce::Justification::centredLeft);
            g.drawText ("Carrier shape", shapeCaption, juce::Justification::centredLeft);

            paintScope (g, scopeCard.reduced (12).withTrimmedTop (14));
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            controlsCard = body.removeFromLeft (272); body.removeFromLeft (12);
            scopeCard = body;

            // A caption over each drop-down, then a 3 x 2 grid of dials: the
            // name just above each dial and a row gap under each read-out
            // (pui::knobgrid sizes, the dials taking any spare height).
            auto cc = controlsCard.reduced (10); cc.removeFromTop (18);
            auto captions = cc.removeFromTop (14);
            modeCaption = captions.removeFromLeft (captions.getWidth() / 2).reduced (4, 0);
            shapeCaption = captions.reduced (4, 0);
            auto row1 = cc.removeFromTop (pui::knobgrid::control); cc.removeFromTop (10);
            modeBox.setBounds (row1.removeFromLeft (row1.getWidth() / 2).reduced (2, 0));
            shapeBox.setBounds (row1.reduced (2, 0));

            const juce::String order[6] = { "freq", "lforate", "lfodepth", "spread", "tone", "mix" };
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
        float raw (const char* id) const { return state.getRawParameterValue (id)->load(); }
        juce::Slider& dial (const char* id) { return *knobs[id].slider; }

        // Fades what the processor ignores right now: the Shift modes always
        // use a sine carrier, and the wobble is skipped at a rate of 0.
        void updateActive()
        {
            pui::setActive (shapeBox, (int) raw ("mode") == 0);
            pui::setActive (dial ("lfodepth"), raw ("lforate") > 0.0f);
        }

        // ── The sound and the carrier, 8 milliseconds of each ────────────────
        // Top lane: the carrier that was really applied (cyan), so its number
        // of cycles follows Freq and its outline follows Shape. Below it, on
        // the same time axis: the sound going in (grey) and coming out (green).
        // The window starts where the carrier last rose through zero, so the
        // carrier stands still and the output can be read against it.
        void paintScope (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            const juce::Colour carrierColour = accent2;

            auto legend = area.removeFromTop (16);
            area.removeFromTop (4);
            auto footer = area.removeFromBottom (14);
            area.removeFromBottom (2);
            auto scale = area.removeFromLeft (22);
            footer.removeFromLeft (22);
            auto carrierArea = area.removeFromTop (46);
            area.removeFromTop (6);
            const auto cr = carrierArea.toFloat(), r = area.toFloat();
            displayPanel (g, cr);
            displayPanel (g, r);

            const int mode = juce::jlimit (0, 2, (int) raw ("mode"));
            const float carrierHz = proc.uiFreqInst.load (std::memory_order_relaxed);

            // Which samples to show.
            const int N = RingModProcessor::scopeN;
            double sampleRate = proc.getSampleRate();
            if (sampleRate <= 0.0) sampleRate = 48000.0;
            const int W = juce::jlimit (64, N / 2, juce::roundToInt (sampleRate * 0.008));
            const int oldest = proc.scopeWrite.load (std::memory_order_relaxed);
            const auto at = [oldest] (const std::array<std::atomic<float>, RingModProcessor::scopeN>& ring, int i)
            {
                return ring[(size_t) ((oldest + i) % RingModProcessor::scopeN)].load (std::memory_order_relaxed);
            };
            int start = N - W;                       // the newest 8 ms, unless the carrier gives a steadier place
            {
                // Stay clear of the oldest quarter: the audio thread is writing over it.
                float later = at (proc.scopeCarrier, N - W);
                for (int s = N - W; s >= N / 4; --s)
                {
                    const float earlier = at (proc.scopeCarrier, s - 1);
                    if (earlier < 0.0f && later >= 0.0f) { start = s; break; }
                    later = earlier;
                }
            }

            // Scales: full scale is 1.
            const float carrierHalf = cr.getHeight() * 0.5f - 7.0f;
            const float cy = r.getCentreY(), halfH = r.getHeight() * 0.42f;
            g.setFont (juce::FontOptions (10.0f));
            g.setColour (faint);
            const auto mark = [&] (const char* label, float atY)
            {
                g.drawText (label, scale.getX(), (int) atY - 6, scale.getWidth() - 4, 12, juce::Justification::centredRight);
            };
            mark ("+1", cr.getCentreY() - carrierHalf);
            mark ("-1", cr.getCentreY() + carrierHalf);
            mark ("+1", cy - halfH);
            mark ("0", cy);
            mark ("-1", cy + halfH);
            g.setColour (line.withAlpha (0.45f));
            g.drawHorizontalLine ((int) cr.getCentreY(), cr.getX() + 1.0f, cr.getRight() - 1.0f);
            g.drawHorizontalLine ((int) (cy - halfH), r.getX() + 1.0f, r.getRight() - 1.0f);
            g.drawHorizontalLine ((int) (cy + halfH), r.getX() + 1.0f, r.getRight() - 1.0f);
            g.setColour (line.withAlpha (0.8f));
            g.drawHorizontalLine ((int) cy, r.getX() + 1.0f, r.getRight() - 1.0f);

            const auto trace = [&] (const std::array<std::atomic<float>, RingModProcessor::scopeN>& ring,
                                    juce::Rectangle<float> box, float centreY, float half, float limit,
                                    juce::Colour colour, float thickness)
            {
                juce::Path p;
                for (int i = 0; i < W; ++i)
                {
                    const float v = juce::jlimit (-limit, limit, at (ring, start + i));
                    const float x = box.getX() + (float) i / (float) (W - 1) * box.getWidth();
                    const float y = centreY - v * half;
                    if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
                }
                g.saveState();
                g.reduceClipRegion (box.reduced (1.0f).toNearestInt());
                g.setColour (colour);
                g.strokePath (p, juce::PathStrokeType (thickness));
                g.restoreState();
            };
            trace (proc.scopeCarrier, cr, cr.getCentreY(), carrierHalf, 1.2f, carrierColour, 1.4f);
            trace (proc.scopeIn,  r, cy, halfH, 1.2f, before.withAlpha (0.75f), 1.0f);
            trace (proc.scopeOut, r, cy, halfH, 1.2f, after, 1.6f);

            // What the colours mean; the carrier's entry carries its frequency.
            const juce::String hz = (carrierHz < 100.0f ? juce::String (carrierHz, 1)
                                                        : juce::String (juce::roundToInt (carrierHz))) + " Hz";
            legend.removeFromLeft (22);
            legendKey (g, legend, before.withAlpha (0.75f), "Before");
            legendKey (g, legend, after, "After");
            legendKey (g, legend, carrierColour, "Carrier " + hz);

            // The time axis, and what the carrier does to the sound in this mode.
            g.setColour (faint);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("0", footer.removeFromLeft (30), juce::Justification::centredLeft);
            g.drawText ("8 ms", footer.removeFromRight (36), juce::Justification::centredRight);
            g.setColour (dim);
            g.drawFittedText (mode == 0 ? juce::String ("Ring: the carrier multiplies the sound")
                              : mode == 1 ? "Shift: every frequency moved up by " + hz
                                          : "Shift: every frequency moved down by " + hz,
                              footer, juce::Justification::centred, 1, 0.8f);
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

        RingModProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox modeBox, shapeBox;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> modeAttach, shapeAttach;
        juce::Rectangle<int> controlsCard, scopeCard, modeCaption, shapeCaption;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RingModEditor)
    };
}
