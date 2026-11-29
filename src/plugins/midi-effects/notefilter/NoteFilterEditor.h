#pragma once

#include "NoteFilter.h"
#include "core/PluginUI.h"
#include "dsp/MidiNoteRules.h"

#include <array>
#include <memory>

namespace dishsoap
{
    class NoteFilterEditor : public juce::AudioProcessorEditor,
                             private juce::Timer
    {
    public:
        explicit NoteFilterEditor (NoteFilterProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            configureCombo (channel, { "Any", "1", "2", "3", "4", "5", "6", "7", "8", "9",
                                       "10", "11", "12", "13", "14", "15", "16" }, "channel", channelAttachment);
            configureCombo (root, { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" },
                            "root", rootAttachment);
            configureCombo (scale, { "Chromatic", "Major", "Minor", "Major Pentatonic", "Minor Pentatonic", "Blues" },
                            "scale", scaleAttachment);
            configureCombo (policy, { "Block", "Nearest", "Down", "Up" }, "policy", policyAttachment);
            std::array<juce::Slider*, 5> controls { &low, &high, &minVelocity, &maxVelocity, &transpose };
            constexpr const char* ids[] { "low", "high", "minvel", "maxvel", "transpose" };
            for (size_t i = 0; i < controls.size(); ++i) configureSlider (*controls[i], ids[i], sliderAttachments[i]);

            // What each number is. The range ends are MIDI notes, shown by
            // name; Transpose is in semitones. The velocity range ends are MIDI
            // velocities (1 to 127), which have no unit.
            pui::showAsNote (low);
            pui::showAsNote (high);
            pui::showUnit (transpose, " st");

            // Chromatic lets every note through as it is, so the scale's root
            // and what to do with a note outside it are not used.
            scaleParam = state.getRawParameterValue ("scale");
            root.setTooltip ("The scale's root note. Not used while Scale is Chromatic.");
            policy.setTooltip ("What happens to a note outside the scale. Not used while Scale is Chromatic.");
            updateActiveControls();
            setSize (860, 480);
            startTimerHz (30);
        }

        ~NoteFilterEditor() override { stopTimer(); setLookAndFeel (nullptr); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (accent2); g.fillEllipse (20.0f, 16.0f, 5.0f, 5.0f);
            g.setColour (text); g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Note Filter", 38, 0, 280, 36, juce::Justification::centredLeft);
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 MIDI"), 0, 0,
                        getWidth() - 16, 36, juce::Justification::centredRight);
            card (g, rulesCard.toFloat()); card (g, mapCard.toFloat());
            heading (g, rulesCard, "WHICH NOTES PASS, AND THE SCALE"); heading (g, mapCard, "WHICH KEYS PASS, AND THE NOTES HELD NOW");

            constexpr const char* knobNames[] { "Lowest note", "Highest note", "Lowest velocity", "Highest velocity", "Transpose" };
            g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
            for (size_t i = 0; i < sliderLabels.size(); ++i)
                g.drawText (knobNames[i], sliderLabels[i], juce::Justification::centred);
            constexpr const char* comboNames[] { "Channel", "Scale root", "Scale", "Notes outside the scale" };
            for (size_t i = 0; i < comboLabels.size(); ++i)
                g.drawText (comboNames[i], comboLabels[i], juce::Justification::centredLeft);
            drawKeyboard (g, mapArea);
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            rulesCard = body.removeFromLeft (420); body.removeFromLeft (12); mapCard = body;
            auto r = rulesCard.reduced (12); r.removeFromTop (25);
            std::array<juce::Slider*, 5> sliders { &low, &high, &minVelocity, &maxVelocity, &transpose };
            // Each cell: the name, the dial straight under it, its read-out
            // straight under that.
            const int knobW = r.getWidth() / 5;
            auto knobRow = r.removeFromTop (124);
            for (size_t i = 0; i < sliders.size(); ++i)
            {
                auto cell = knobRow.removeFromLeft (knobW);
                sliderLabels[i] = cell.removeFromTop (15);
                sliders[i]->setBounds (cell.removeFromTop (knobW - 6 + 15).reduced (3, 0));
            }
            r.removeFromTop (10);
            std::array<juce::ComboBox*, 4> combos { &channel, &root, &scale, &policy };
            for (size_t i = 0; i < combos.size(); ++i)
            {
                auto row = r.removeFromTop (56);
                comboLabels[i] = row.removeFromTop (13);
                combos[i]->setBounds (row.removeFromTop (36));
            }
            auto m = mapCard.reduced (12); m.removeFromTop (25); mapArea = m;
        }

    private:
        using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
        using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

        void configureSlider (juce::Slider& slider, const juce::String& id,
                              std::unique_ptr<SliderAttachment>& attachment)
        {
            slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 58, 15);
            slider.setColour (juce::Slider::textBoxTextColourId, pui::dim);
            slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (slider);
            attachment = std::make_unique<SliderAttachment> (state, id, slider);
        }

        void configureCombo (juce::ComboBox& box, const juce::StringArray& items,
                             const juce::String& id, std::unique_ptr<ComboAttachment>& attachment)
        {
            box.addItemList (items, 1);
            box.setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
            box.setColour (juce::ComboBox::textColourId, pui::text);
            box.setColour (juce::ComboBox::outlineColourId, pui::line);
            addAndMakeVisible (box);
            attachment = std::make_unique<ComboAttachment> (state, id, box);
        }

        static void heading (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& text)
        {
            g.setColour (pui::accent.withAlpha (0.9f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (text, area.getX() + 12, area.getY() + 7, area.getWidth() - 24, 12,
                        juce::Justification::centredLeft);
        }

        // ── The display ──────────────────────────────────────────────────────
        // The whole MIDI range as three rows of keyboard, each key coloured by
        // what the rules do to a note played on it, worked out with the same
        // rule the processor uses. Over each row a dot marks a key held now
        // (as played); under it a dot marks a note being sent.
        static bool isBlackKey (int note) noexcept
        {
            const int pitchClass = note % 12;
            return pitchClass == 1 || pitchClass == 3 || pitchClass == 6 || pitchClass == 8 || pitchClass == 10;
        }

        static bool keyHeld (const std::array<std::uint64_t, 2>& keys, int note) noexcept
        {
            return (keys[(size_t) (note >> 6)] >> (note & 63) & 1u) != 0;
        }

        static juce::String noteName (int note) { return juce::MidiMessage::getMidiNoteName (note, true, true, 3); }

        // The rules as they stand, read once for a whole picture. Low and
        // high are put in order as processBlock does.
        struct Rules
        {
            int low = 0, high = 127, minVelocity = 1, maxVelocity = 127, channel = 0;
            int transpose = 0, root = 0, scale = 0, policy = 0;
        };

        Rules currentRules() const
        {
            const auto value = [this] (const char* id) { return (int) state.getRawParameterValue (id)->load(); };
            Rules rules;
            rules.low = juce::jmin (value ("low"), value ("high"));
            rules.high = juce::jmax (value ("low"), value ("high"));
            rules.minVelocity = juce::jmin (value ("minvel"), value ("maxvel"));
            rules.maxVelocity = juce::jmax (value ("minvel"), value ("maxvel"));
            rules.channel = juce::jlimit (0, 16, value ("channel"));
            rules.transpose = juce::jlimit (-24, 24, value ("transpose"));
            rules.root = juce::jlimit (0, 11, value ("root"));
            rules.scale = juce::jlimit (0, 5, value ("scale"));
            rules.policy = juce::jlimit (0, 3, value ("policy"));
            return rules;
        }

        // The note a key sends, or -1 if it is stopped: the note range, then
        // Transpose, then the scale, exactly as processBlock applies them.
        // (Velocity and channel are not a matter of which key.)
        static int noteSentFor (int key, const Rules& rules) noexcept
        {
            if (key < rules.low || key > rules.high) return -1;
            return dsp::conformToScale (juce::jlimit (0, 127, key + rules.transpose), rules.root,
                                        (dsp::Scale) rules.scale, (dsp::ScalePolicy) rules.policy);
        }

        void drawKeyboard (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            displayPanel (g, area.toFloat(), 6.0f);
            g.saveState();
            g.reduceClipRegion (area);
            auto inner = area.reduced (10, 8);
            const auto rules = currentRules();

            const juce::Colour whitePasses (0xffD6DBE8), blackPasses (0xff07090E);
            const auto whiteMoved = whitePasses.interpolatedWith (setPoint, 0.62f);
            const auto blackMoved = blackPasses.interpolatedWith (setPoint, 0.55f);
            const auto whiteStopped = bg1.interpolatedWith (takenOff, 0.30f);
            const auto blackStopped = blackPasses.interpolatedWith (takenOff, 0.50f);

            // The key: what a key's colour means, then what the dots mean.
            auto ruleKey = inner.removeFromTop (16);
            legendKey (g, ruleKey, whitePasses, "Passes");
            legendKey (g, ruleKey, setPoint, "Passes as another note");
            legendKey (g, ruleKey, takenOff, "Stopped");
            auto liveKey = inner.removeFromTop (16);
            legendKey (g, liveKey, before, "Played (above)");
            legendKey (g, liveKey, after, "Sent (below)");
            legendKey (g, liveKey, takenOff, "Played, stopped");
            inner.removeFromTop (6);

            // The two lines of words at the bottom.
            auto lastNoteLine = inner.removeFromBottom (16);
            auto rulesLine = inner.removeFromBottom (15);

            const std::array<std::uint64_t, 2> played { proc.uiPlayedKeys[0].load (std::memory_order_relaxed),
                                                        proc.uiPlayedKeys[1].load (std::memory_order_relaxed) };
            const std::array<std::uint64_t, 2> sent { proc.uiSentKeys[0].load (std::memory_order_relaxed),
                                                      proc.uiSentKeys[1].load (std::memory_order_relaxed) };
            const std::array<std::uint64_t, 2> stopped { proc.uiStoppedKeys[0].load (std::memory_order_relaxed),
                                                         proc.uiStoppedKeys[1].load (std::memory_order_relaxed) };

            // Three rows of four octaves: notes 0-47, 48-95 and 96-127.
            const float whiteWidth = (float) inner.getWidth() / 28.0f;
            const int rowHeight = inner.getHeight() / 3;   // the three rows share the height evenly
            static constexpr float inOctave[] { 0.5f, 1.0f, 1.5f, 2.0f, 2.5f, 3.5f, 4.0f, 4.5f, 5.0f, 5.5f, 6.0f, 6.5f };
            for (int row = 0; row < 3; ++row)
            {
                auto rowArea = inner.removeFromTop (rowHeight);
                const int first = row * 48, last = juce::jmin (127, first + 47);
                auto playedLane = rowArea.removeFromTop (12);
                auto names = rowArea.removeFromBottom (juce::jmax (0, rowArea.getHeight() - 44 - 12)).removeFromTop (13);
                auto sentLane = rowArea.removeFromBottom (12);
                const auto keys = rowArea.toFloat();
                const auto xOf = [&] (int note)
                {
                    const int offset = note - first;
                    return keys.getX() + ((float) (offset / 12 * 7) + inOctave[offset % 12]) * whiteWidth;
                };

                for (int note = first; note <= last; ++note)
                {
                    if (isBlackKey (note)) continue;
                    const int out = noteSentFor (note, rules);
                    g.setColour (out < 0 ? whiteStopped : out != note ? whiteMoved : whitePasses);
                    g.fillRoundedRectangle ({ xOf (note) - whiteWidth * 0.5f, keys.getY(), whiteWidth - 1.0f, keys.getHeight() }, 1.5f);
                }
                for (int note = first; note <= last; ++note)
                {
                    if (! isBlackKey (note)) continue;
                    const int out = noteSentFor (note, rules);
                    const juce::Rectangle<float> key (xOf (note) - whiteWidth * 0.3f, keys.getY(),
                                                      whiteWidth * 0.6f, keys.getHeight() * 0.6f);
                    g.setColour (out < 0 ? blackStopped : out != note ? blackMoved : blackPasses);
                    g.fillRoundedRectangle (key, 1.5f);
                    g.setColour (blackPasses);
                    g.drawRoundedRectangle (key, 1.5f, 1.0f);
                }

                // The notes held now: as played over the keys, as sent under them.
                for (int note = first; note <= last; ++note)
                {
                    if (keyHeld (played, note))
                    {
                        g.setColour (keyHeld (stopped, note) ? takenOff : before);
                        g.fillEllipse (xOf (note) - 4.5f, (float) playedLane.getCentreY() - 4.5f, 9.0f, 9.0f);
                    }
                    if (keyHeld (sent, note))
                    {
                        g.setColour (after);
                        g.fillEllipse (xOf (note) - 4.5f, (float) sentLane.getCentreY() - 4.5f, 9.0f, 9.0f);
                    }
                }

                // Which octave each C is.
                g.setColour (dim); g.setFont (juce::FontOptions (10.0f));
                for (int note = first; note <= last; note += 12)
                    g.drawText (noteName (note), (int) (xOf (note) - whiteWidth * 0.5f), names.getY(), 36, 12,
                                juce::Justification::centredLeft, false);
            }

            // The rules that are not about which key: velocity and channel.
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
                g.drawText ("Notes " + noteName (rules.low) + " to " + noteName (rules.high)
                                + ",  velocity " + juce::String (rules.minVelocity) + " to " + juce::String (rules.maxVelocity)
                                + ",  " + (rules.channel == 0 ? juce::String ("any channel")
                                                              : "channel " + juce::String (rules.channel)),
                            rulesLine, juce::Justification::centredLeft, true);
            }

            // The last note played, and what became of it.
            const int in = proc.uiInputNote.load (std::memory_order_relaxed);
            g.setFont (juce::FontOptions (11.0f).withStyle ("Bold"));
            if (in < 0)
            {
                g.setColour (faint);
                g.drawText ("Play notes to see them on the keys", lastNoteLine, juce::Justification::centredLeft, true);
            }
            else if (proc.uiPassed.load (std::memory_order_relaxed))
            {
                const int out = proc.uiOutputNote.load (std::memory_order_relaxed);
                g.setColour (after);
                g.drawText ("Last note: " + noteName (in) + (out == in ? juce::String (" sent as played")
                                                                       : " sent as " + noteName (out)),
                            lastNoteLine, juce::Justification::centredLeft, true);
            }
            else
            {
                static const char* reasons[] { "", " (its channel)", " (outside the note range)",
                                               " (outside the velocity range)", " (outside the scale)" };
                g.setColour (takenOff);
                g.drawText ("Last note: " + noteName (in) + " stopped"
                                + reasons[juce::jlimit (0, 4, proc.uiLastReason.load (std::memory_order_relaxed))],
                            lastNoteLine, juce::Justification::centredLeft, true);
            }
            g.restoreState();
        }

        void timerCallback() override { updateActiveControls(); repaint (mapArea); }

        void updateActiveControls()
        {
            const bool hasScale = scaleParam != nullptr && (int) scaleParam->load() != 0;
            pui::setActive (root, hasScale);
            pui::setActive (policy, hasScale);
        }

        NoteFilterProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        juce::Slider low, high, minVelocity, maxVelocity, transpose;
        juce::ComboBox channel, root, scale, policy;
        std::array<std::unique_ptr<SliderAttachment>, 5> sliderAttachments;
        std::unique_ptr<ComboAttachment> channelAttachment, rootAttachment, scaleAttachment, policyAttachment;
        std::atomic<float>* scaleParam = nullptr;
        juce::Rectangle<int> rulesCard, mapCard, mapArea;
        std::array<juce::Rectangle<int>, 5> sliderLabels {};
        std::array<juce::Rectangle<int>, 4> comboLabels {};

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NoteFilterEditor)
    };
}
