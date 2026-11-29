#pragma once

#include "Flanger.h"
#include "core/PluginUI.h"

#include <cmath>
#include <map>

namespace dishsoap
{
    class FlangerEditor final : public juce::AudioProcessorEditor, private juce::Timer
    {
    public:
        explicit FlangerEditor (FlangerProcessor& processorToUse)
            : juce::AudioProcessorEditor (processorToUse), proc (processorToUse), state (processorToUse.getState())
        {
            lnfCyan.arc=juce::Colour(0xff55E6E0);lnfGold.arc=juce::Colour(0xffFFD166);
            lnfCoral.arc=juce::Colour(0xffFF718A);lnfViolet.arc=juce::Colour(0xffB47AFF);
            setLookAndFeel(&lnf);setTitle("Dish Soap Flanger dual-path phase machine");
            setDescription("Vintage BBD, tape, jet and genuine through-zero flanging with cubic delay, "
                           "bipolar filtered feedback, stereo phase and model-specific colour.");
            addKnob("rate","RATE",&lnfGold);addKnob("depth","DEPTH",&lnfGold);addKnob("manual","MANUAL",&lnfGold);
            addKnob("feedback","FEEDBACK",&lnfCoral);addKnob("tone","FEEDBACK TONE",&lnfCoral);
            addKnob("drive","PATH DRIVE",&lnfCoral);addKnob("stereo","STEREO PHASE",&lnfViolet);
            addKnob("mix","MIX",&lnfCyan);addKnob("output","OUTPUT",&lnfCyan);
            applyUnits();
            configureCombo(modelBox,{"VINTAGE BBD","TAPE","JET","THROUGH ZERO"});
            configureCombo(shapeBox,{"SINE","TRIANGLE","PARABOLIC"});
            configureCombo(polarityBox,{"POSITIVE COMB","NEGATIVE COMB"});
            modelAttachment=std::make_unique<ComboAttachment>(state,"model",modelBox);
            shapeAttachment=std::make_unique<ComboAttachment>(state,"shape",shapeBox);
            polarityAttachment=std::make_unique<ComboAttachment>(state,"polarity",polarityBox);
            shapeBox.setTooltip("SWEEP SHAPE: the shape of the sweep. It applies when Depth is above zero.");
            setSize(1120,720);refreshActive();startTimerHz(30);
        }
        ~FlangerEditor() override{stopTimer();setLookAndFeel(nullptr);for(auto&[id,k]:knobs){juce::ignoreUnused(id);k.slider->setLookAndFeel(nullptr);}}
        void timerCallback() override{refreshActive();repaint(pathArea);repaint(meterArea);}
        void paint(juce::Graphics&g) override
        {
            pui::background(g,getLocalBounds().toFloat());g.setColour(juce::Colour(0xffFFD166));g.fillEllipse(16,12,13,13);
            g.setColour(pui::bg0);g.fillEllipse(20,16,5,5);g.setColour(pui::text);g.setFont(juce::FontOptions(17).withStyle("Bold"));
            g.drawText("Flanger",38,0,250,38,juce::Justification::centredLeft);g.setColour(pui::faint);g.setFont(juce::FontOptions(10));
            g.drawText("DISH SOAP  |  DUAL-PATH PHASE MACHINE",0,0,getWidth()-16,38,juce::Justification::centredRight);
            pui::card(g,controlCard.toFloat());pui::card(g,pathCard.toFloat());pui::card(g,feedbackCard.toFloat());pui::card(g,outputCard.toFloat());
            heading(g,controlCard,"MACHINE & SWEEP",juce::Colour(0xffFFD166));heading(g,pathCard,"DELAY SWEEP, LAST 4 SECONDS",juce::Colour(0xff55E6E0));
            heading(g,feedbackCard,"FEEDBACK, DRIVE & STEREO",juce::Colour(0xffFF718A));heading(g,outputCard,"LEVELS & OUTPUT",juce::Colour(0xff55E6E0));
            g.setColour(pui::dim);g.setFont(juce::FontOptions(10).withStyle("Bold"));
            g.drawText("MACHINE",modelLabel,juce::Justification::centredLeft);g.drawText("SWEEP SHAPE",shapeLabel,juce::Justification::centredLeft);
            g.drawText("COMB POLARITY",polarityLabel,juce::Justification::centredLeft);
            for(auto&[id,k]:knobs){juce::ignoreUnused(id);g.drawText(k.label,k.labelArea,juce::Justification::centred);}
            paintPaths(g,pathArea);paintMeters(g,meterArea);
        }
        void resized() override
        {
            auto body=getLocalBounds();body.removeFromTop(38);body.reduce(12,10);auto upper=body.removeFromTop(510);body.removeFromTop(10);outputCard=body;
            controlCard=upper.removeFromLeft(256);upper.removeFromLeft(10);feedbackCard=upper.removeFromRight(280);upper.removeFromRight(10);pathCard=upper;
            auto controls=controlCard.reduced(11).withTrimmedTop(23);modelLabel=controls.removeFromTop(13);modelBox.setBounds(controls.removeFromTop(36));controls.removeFromTop(5);
            shapeLabel=controls.removeFromTop(13);shapeBox.setBounds(controls.removeFromTop(36));controls.removeFromTop(5);polarityLabel=controls.removeFromTop(13);polarityBox.setBounds(controls.removeFromTop(36));controls.removeFromTop(6);
            auto sweepTop=controls.removeFromTop(controls.getHeight()/2);layoutGrid(sweepTop,{"rate","depth"},2,96);placeKnob("manual",controls,96);pathArea=pathCard.reduced(12).withTrimmedTop(24);
            layoutGrid(feedbackCard.reduced(10).withTrimmedTop(23),{"feedback","tone","drive","stereo"},2,112);
            auto output=outputCard.reduced(12).withTrimmedTop(23);meterArea=output.removeFromLeft(output.getWidth()-246);output.removeFromLeft(8);layoutRow(output,{"mix","output"},64);
        }
    private:
        using ComboAttachment=juce::AudioProcessorValueTreeState::ComboBoxAttachment;
        // Read-outs say what their number is. Called once the knobs (and so their attachments) exist.
        void applyUnits()
        {
            pui::showUnit (*knobs["rate"].slider, " Hz");
            for (const auto* id : { "depth", "manual", "feedback", "drive", "mix" })
                pui::showAsPercent (*knobs[id].slider);
            pui::showAsFrequency (*knobs["tone"].slider);
            pui::showUnit (*knobs["output"].slider, " dB");
            // Stereo Phase is how far the right channel's sweep runs ahead: up to half a cycle.
            auto& stereo = *knobs["stereo"].slider;
            stereo.textFromValueFunction = [] (double value)
            {
                return juce::String (juce::roundToInt (value * 180.0)) + juce::String::fromUTF8 ("\xc2\xb0");
            };
            stereo.valueFromTextFunction = [] (const juce::String& text)
            {
                return text.retainCharacters ("-0123456789.").getDoubleValue() / 180.0;
            };
            stereo.setTextValueSuffix ({});
            stereo.updateText();
            knobs["rate"].slider->setTooltip ("RATE: how fast the delay sweeps. It applies when Depth is above zero.");
            knobs["stereo"].slider->setTooltip ("STEREO PHASE: how far the right channel's sweep runs ahead of the left. "
                                                "It applies on a stereo track when Depth is above zero.");
            knobs["tone"].slider->setTooltip ("FEEDBACK TONE: darkens what is fed back. In Tape, Jet and Through Zero "
                                              "it applies when Feedback is not zero.");
        }
        // Fades the controls the processor is ignoring right now.
        void refreshActive()
        {
            const bool sweeping = state.getRawParameterValue ("depth")->load() > 0.0005f;
            const bool regenerating = std::abs (state.getRawParameterValue ("feedback")->load()) > 0.0005f;
            const bool bbd = juce::roundToInt (state.getRawParameterValue ("model")->load()) == 0;
            pui::setActive (*knobs["rate"].slider, sweeping);
            pui::setActive (shapeBox, sweeping);
            pui::setActive (*knobs["stereo"].slider, sweeping && proc.getMainBusNumOutputChannels() >= 2);
            pui::setActive (*knobs["tone"].slider, bbd || regenerating);   // the BBD's clock follows Tone too
        }
        struct Knob{std::unique_ptr<juce::Slider>slider;std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>attachment;juce::String label;juce::Rectangle<int>labelArea;};
        void addKnob(const juce::String&id,const juce::String&label,juce::LookAndFeel*look)
        {Knob k;k.label=label;k.slider=std::make_unique<juce::Slider>(juce::Slider::RotaryHorizontalVerticalDrag,juce::Slider::TextBoxBelow);k.slider->setLookAndFeel(look);k.slider->setTextBoxStyle(juce::Slider::TextBoxBelow,false,84,14);k.slider->setColour(juce::Slider::textBoxTextColourId,pui::dim);k.slider->setColour(juce::Slider::textBoxOutlineColourId,juce::Colours::transparentBlack);k.slider->setColour(juce::Slider::textBoxBackgroundColourId,juce::Colours::transparentBlack);k.slider->setTooltip(label);addAndMakeVisible(*k.slider);k.attachment=std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(state,id,*k.slider);knobs.emplace(id,std::move(k));}
        void configureCombo(juce::ComboBox&box,const juce::StringArray&items){box.addItemList(items,1);box.setColour(juce::ComboBox::backgroundColourId,juce::Colour(0xff111827));box.setColour(juce::ComboBox::textColourId,pui::text);box.setColour(juce::ComboBox::outlineColourId,juce::Colour(0xff46536B));addAndMakeVisible(box);}
        // The read-out under each dial (its text box).
        static constexpr int valueHeight=14;
        // A knob's name, dial and read-out stacked tight and centred in its cell: the name just above
        // the dial and the value just under it, the spare height above and below. The dial grows with
        // the cell up to `largestDial` and never below the knob grid's room for one.
        void placeKnob(const char*id,juce::Rectangle<int>cell,int largestDial)
        {
            auto&k=knobs[id];
            const int dial=juce::jlimit(pui::knobgrid::dial,juce::jmax(pui::knobgrid::dial,largestDial),juce::jmin(cell.getWidth()-8,cell.getHeight()-pui::knobgrid::label-valueHeight));
            auto block=cell.withSizeKeepingCentre(cell.getWidth(),pui::knobgrid::label+dial+valueHeight);
            k.labelArea=block.removeFromTop(pui::knobgrid::label);
            k.slider->setBounds(block.reduced(4,0));
        }
        void layoutGrid(juce::Rectangle<int>a,std::initializer_list<const char*>ids,int columns,int largestDial){int rows=((int)ids.size()+columns-1)/columns,w=a.getWidth()/columns,h=a.getHeight()/rows,index=0;for(auto*id:ids){placeKnob(id,juce::Rectangle<int>(a.getX()+index%columns*w,a.getY()+index/columns*h,w,h),largestDial);++index;}}
        void layoutRow(juce::Rectangle<int>a,std::initializer_list<const char*>ids,int largestDial){int w=a.getWidth()/(int)ids.size();for(auto*id:ids)placeKnob(id,a.removeFromLeft(w),largestDial);}
        void heading(juce::Graphics&g,juce::Rectangle<int>b,const juce::String&t,juce::Colour c){g.setColour(c.withAlpha(.94f));g.setFont(juce::FontOptions(10).withStyle("Bold"));g.drawText(t,b.getX()+12,b.getY()+7,b.getWidth()-24,12,juce::Justification::centredLeft);}
        // The delay each channel's swept path really has, relative to the
        // direct sound, drawn against time from the processor's own record.
        void paintPaths (juce::Graphics& g, juce::Rectangle<int> bounds)
        {
            pui::displayPanel (g, bounds.toFloat(), 14);
            auto area = bounds.reduced (12, 10);
            static const juce::Colour leftColour (0xffB47AFF), rightColour (0xff55E6E0), crossingColour (0xffFF718A);
            constexpr int scaleWidth = 38;

            const int model = juce::jlimit (0, 3, proc.uiModel.load());
            const bool twoChannels = proc.getMainBusNumOutputChannels() >= 2;
            const bool crossing = proc.uiCrossing.load();
            const bool soundPassing = juce::jmax (proc.uiInputLevel.load(), proc.uiOutputLevel.load()) > 0.0005f;

            // The key, with the unit of the scale above the scale.
            auto legend = area.removeFromTop (16);
            g.setColour (pui::faint); g.setFont (juce::FontOptions (10));
            g.drawText ("ms", legend.removeFromLeft (scaleWidth).withTrimmedRight (5), juce::Justification::centredRight);
            pui::legendKey (g, legend, leftColour, twoChannels ? "Left delay" : "Delay");
            if (twoChannels) pui::legendKey (g, legend, rightColour, "Right delay");
            pui::legendKey (g, legend, pui::setPoint, "0 ms: in step with the direct sound");
            area.removeFromTop (4);

            auto footer = area.removeFromBottom (38);
            area.removeFromBottom (4);
            auto timeRow = area.removeFromBottom (14);
            auto scale = area.removeFromLeft (scaleWidth);
            timeRow.removeFromLeft (scaleWidth);
            const auto r = area.toFloat();
            pui::displayPanel (g, r);

            // Each machine sweeps over its own range, so each has its own scale.
            struct Range { float low, high, step; };
            constexpr std::array<Range, 4> ranges { Range { -2.0f, 5.0f, 1.0f }, Range { -5.0f, 11.0f, 2.0f },
                                                    Range { -1.0f, 2.5f, 0.5f }, Range { -4.5f, 4.5f, 1.0f } };
            const auto range = ranges[(size_t) model];
            const auto y = [&r, range] (float ms)
            {
                return r.getBottom() - (juce::jlimit (range.low, range.high, ms) - range.low)
                                           / (range.high - range.low) * r.getHeight();
            };

            g.setFont (juce::FontOptions (10));
            for (float ms = std::ceil (range.low / range.step) * range.step; ms <= range.high + 0.001f; ms += range.step)
            {
                const bool zero = std::abs (ms) < 0.001f;
                if (! zero)
                {
                    g.setColour (pui::line.withAlpha (0.45f));
                    g.drawHorizontalLine ((int) y (ms), r.getX() + 1.0f, r.getRight() - 1.0f);
                }
                g.setColour (zero ? pui::setPoint : pui::faint);
                g.drawText (zero ? juce::String ("0") : juce::String (ms, range.step < 1.0f ? 1 : 0),
                            scale.getX(), (int) y (ms) - 6, scale.getWidth() - 5, 12, juce::Justification::centredRight);
            }
            // Time runs left to right: the right edge is now.
            const int seconds = (int) FlangerProcessor::scopeSeconds;
            for (int ago = 0; ago <= seconds; ++ago)
            {
                const float x = r.getRight() - (float) ago / (float) seconds * r.getWidth();
                if (ago > 0 && ago < seconds)
                {
                    g.setColour (pui::line.withAlpha (0.45f));
                    g.drawVerticalLine ((int) x, r.getY() + 1.0f, r.getBottom() - 1.0f);
                }
                g.setColour (pui::faint);
                if (ago == 0)            g.drawText ("now", (int) x - 60, timeRow.getY(), 60, timeRow.getHeight(), juce::Justification::centredRight);
                else if (ago == seconds) g.drawText (juce::String (ago) + " s ago", (int) x, timeRow.getY(), 60, timeRow.getHeight(), juce::Justification::centredLeft);
                else                     g.drawText (juce::String (ago) + " s", (int) x - 30, timeRow.getY(), 60, timeRow.getHeight(), juce::Justification::centred);
            }

            const int N = FlangerProcessor::scopeN;
            const int oldest = proc.scopeWrite.load (std::memory_order_relaxed);
            // Only the slots that hold a reading are drawn: until four seconds
            // have run, the trace starts part-way across instead of at a false 0.
            const int filled = juce::jlimit (0, N, proc.scopeFilled.load (std::memory_order_relaxed));
            const int first = N - filled;
            juce::Path leftPath, rightPath;
            float lowest = 1000.0f, highest = -1000.0f, newestLeft = 0.0f, newestRight = 0.0f;
            for (int i = first; i < N; ++i)
            {
                const auto slot = (size_t) ((oldest + i) % N);
                const float x = r.getX() + (float) i / (float) (N - 1) * r.getWidth();
                const float leftMs = proc.scopeLeftMs[slot].load (std::memory_order_relaxed);
                const float rightMs = proc.scopeRightMs[slot].load (std::memory_order_relaxed);
                lowest = juce::jmin (lowest, leftMs, rightMs); highest = juce::jmax (highest, leftMs, rightMs);
                newestLeft = leftMs; newestRight = rightMs;
                if (i == first) { leftPath.startNewSubPath (x, y (leftMs)); rightPath.startNewSubPath (x, y (rightMs)); }
                else        { leftPath.lineTo (x, y (leftMs));          rightPath.lineTo (x, y (rightMs)); }
            }

            g.saveState();
            g.reduceClipRegion (area.reduced (1));
            // Zero: the swept path lines up with the direct sound. Through Zero passes it.
            const float zeroY = y (0.0f);
            g.setColour (pui::setPoint.withAlpha (0.9f));
            const float dashes[] { 6.0f, 4.0f };
            g.drawDashedLine ({ r.getX() + 1.0f, zeroY, r.getRight() - 1.0f, zeroY }, dashes, 2, 1.2f);
            // With no sound passing the sweep still runs, but there is nothing to hear: drawn faint.
            const float strength = soundPassing ? 1.0f : 0.35f;
            if (twoChannels && filled > 1)
            {
                g.setColour (rightColour.withAlpha (strength));
                g.strokePath (rightPath, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved));
            }
            g.setColour (leftColour.withAlpha (strength));
            if (filled > 1) g.strokePath (leftPath, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved));
            g.restoreState();

            // What it is doing, in words and numbers.
            const std::array<juce::String, 4> names { "VINTAGE BBD", "TAPE FLANGE", "JET FLANGE", "THROUGH ZERO" };
            const float span = highest - lowest;
            const juce::String sweep = filled < 2 ? juce::String ("NOT RUNNING")
                                     : span < 0.01f ? juce::String ("NOT SWEEPING")
                                                    : "SWEEPING OVER " + juce::String (span, 2) + " ms";
            // At rest the line is quiet and says so first; the sweep itself keeps running.
            const juce::String doing = ! soundPassing ? "NO SOUND PASSING  (" + sweep.toLowerCase() + ")"
                                     : crossing ? juce::String ("PASSING THROUGH ZERO") : sweep;
            g.setColour (! soundPassing ? pui::faint : crossing ? crossingColour : pui::text);
            g.setFont (juce::FontOptions (12).withStyle ("Bold"));
            g.drawText (names[(size_t) model] + ":  " + doing, footer.removeFromTop (20), juce::Justification::centred);
            const auto signedMs = [] (float ms) { return (ms >= 0.0f ? "+" : "") + juce::String (ms, 2) + " ms"; };
            g.setColour (pui::dim); g.setFont (juce::FontOptions (10));
            g.drawText ((twoChannels ? "LEFT " + signedMs (newestLeft) + "     RIGHT " + signedMs (newestRight)
                                     : "DELAY " + signedMs (newestLeft))
                        + "     (+ is later than the direct sound, - is earlier)", footer, juce::Justification::centred);
        }

        // Two level bars of the same size on one dB scale: the sound coming in
        // and the sound going out (after Mix and Output).
        void paintMeters (juce::Graphics& g, juce::Rectangle<int> bounds)
        {
            pui::displayPanel (g, bounds.toFloat(), 8);
            auto area = bounds.reduced (10, 8);
            constexpr float lowDb = -48.0f;
            auto scaleRow = area.removeFromBottom (14); area.removeFromBottom (3);
            const int rowHeight = area.getHeight() / 2;
            const float barsTop = (float) area.getY() + 5.0f;
            const std::array<float, 2> values { proc.uiInputLevel.load(), proc.uiOutputLevel.load() };
            const std::array<juce::String, 2> names { "INPUT", "OUTPUT" };
            juce::Rectangle<float> bar;
            for (int index = 0; index < 2; ++index)
            {
                auto row = area.removeFromTop (rowHeight);
                g.setColour (pui::dim); g.setFont (juce::FontOptions (10).withStyle ("Bold"));
                g.drawText (names[(size_t) index], row.removeFromLeft (64), juce::Justification::centredLeft);
                bar = row.reduced (0, 5).toFloat();
                g.setColour (juce::Colour (0xff20293A)); g.fillRoundedRectangle (bar, 3);
                const float db = juce::Decibels::gainToDecibels (values[(size_t) index], -100.0f);
                const float filled = juce::jlimit (0.0f, 1.0f, (db - lowDb) / -lowDb);
                g.setColour (index ? pui::after : pui::before);
                if (filled > 0.0f) g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * filled), 3);
            }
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
        FlangerProcessor&proc; juce::TooltipWindow tooltipWindow { this, 600 };juce::AudioProcessorValueTreeState&state;pui::ArcKnobLNF lnf,lnfCyan,lnfGold,lnfCoral,lnfViolet;std::map<juce::String,Knob>knobs;juce::ComboBox modelBox,shapeBox,polarityBox;std::unique_ptr<ComboAttachment>modelAttachment,shapeAttachment,polarityAttachment;juce::Rectangle<int>controlCard,pathCard,feedbackCard,outputCard,pathArea,meterArea,modelLabel,shapeLabel,polarityLabel;
    };
}
