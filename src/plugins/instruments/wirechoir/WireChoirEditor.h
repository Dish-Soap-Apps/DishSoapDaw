#pragma once

#include "WireChoir.h"
#include "core/PluginUI.h"

#include <array>
#include <map>
#include <memory>

namespace dishsoap
{
    class WireChoirEditor final : public juce::AudioProcessorEditor,
                                  private juce::Timer
    {
    public:
        explicit WireChoirEditor (WireChoirProcessor& processorToUse)
            : AudioProcessorEditor (processorToUse), choir (processorToUse), state (processorToUse.getState())
        {
            cream.arc = juce::Colour (0xffE5D091);
            orange.arc = juce::Colour (0xffE2864F);
            green.arc = juce::Colour (0xff79C99A);
            blue.arc = juce::Colour (0xff6FBECB);
            configureChoice (circuitBox, { "AMBER", "SILVER", "VELVET" });
            configureChoice (pitchBox, { "2 ST", "12 ST", "24 ST", "48 ST" });
            circuitAttachment = std::make_unique<ComboAttachment> (state,"circuit",circuitBox);
            pitchAttachment = std::make_unique<ComboAttachment> (state,"pitchRange",pitchBox);
            addKnobs ({
                {"bass16","BASS 16'",&orange},{"cello8","CELLO 8'",&cream},
                {"viola8","VIOLA 8'",&green},{"violin4","VIOLIN 4'",&blue},
                {"brass","BRASS",&orange},{"bowNoise","BOW NOISE",&cream},
                {"attack","ATTACK",&green},{"release","RELEASE",&green},
                {"brightness","BRIGHTNESS",&cream},{"resonance","RESONANCE",&orange},
                {"drift","TUNING DRIFT",&blue},{"drive","CIRCUIT DRIVE",&orange},{"output","OUTPUT",&cream},
                {"ensembleRate","ENSEMBLE RATE",&green},{"ensembleDepth","DEPTH",&green},
                {"ensembleSpread","SPREAD",&blue},{"phaser","PHASER",&orange},
                {"room","ROOM",&cream},{"width","WIDTH",&blue}
            });
            showUnits();
            showTooltips();
            setResizable(false,false);
            setSize(1180,760);
            startTimerHz(30);
        }

        ~WireChoirEditor() override
        {
            stopTimer();
            for(auto& [id,knob]:knobs)
            {
                juce::ignoreUnused(id);
                knob.slider->setLookAndFeel(nullptr);
            }
        }

        void paint (juce::Graphics& graphics) override
        {
            paintBackground(graphics);
            paintHeader(graphics);
            paintStringWindow(graphics);
            paintCards(graphics);
        }

        void resized() override
        {
            circuitBox.setBounds(822,21,165,36);
            pitchBox.setBounds(1001,21,142,36);
            displayArea={27,81,1126,266};
            registerCard={27,363,1126,145};
            // One column width for both lower cards, so their dials match
            // and every name fits at full size.
            const int column=(1126-15-12*4)/13;
            toneCard={27,524,column*7+24,209};
            ensembleCard={toneCard.getRight()+15,524,1153-(toneCard.getRight()+15),209};
            layoutKnobs(registerCard.reduced(13).withTrimmedTop(29),
                {"bass16","cello8","viola8","violin4","brass","bowNoise"},6);
            layoutKnobs(toneCard.reduced(12).withTrimmedTop(29),
                {"attack","release","brightness","resonance","drift","drive","output"},7);
            layoutKnobs(ensembleCard.reduced(12).withTrimmedTop(29),
                {"ensembleRate","ensembleDepth","ensembleSpread","phaser","room","width"},6);
        }

    private:
        using ComboAttachment=juce::AudioProcessorValueTreeState::ComboBoxAttachment;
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
            // The ensemble's LFO turns whether or not anything plays. Its
            // markers follow it only while there is sound for the lines to
            // carry; otherwise they stay where they were.
            ensembleLive=choir.uiActiveVoices.load()>0||choir.uiOutputLevel.load()>.001f;
            if(ensembleLive)
            {
                for(size_t line=0;line<shownLineMs.size();++line)
                    shownLineMs[line]=choir.uiLineMs[line].load(std::memory_order_relaxed);
                shownDepth=choir.uiEnsembleDepthNow.load(std::memory_order_relaxed);
            }
            else
                // Depth is a setting, so it shows at rest too (mod wheel aside).
                shownDepth=state.getRawParameterValue("ensembleDepth")->load();
            repaint();
        }

        void configureChoice(juce::ComboBox& box,std::initializer_list<const char*> items)
        {
            for(auto* item:items) box.addItem(item,box.getNumItems()+1);
            box.setColour(juce::ComboBox::backgroundColourId,juce::Colour(0xff191712));
            box.setColour(juce::ComboBox::textColourId,juce::Colour(0xffEFE0B3));
            box.setColour(juce::ComboBox::outlineColourId,juce::Colour(0xff756548));
            box.setColour(juce::ComboBox::arrowColourId,juce::Colour(0xffE3A754));
            addAndMakeVisible(box);
        }

        void addKnobs(std::initializer_list<KnobSpec> specs)
        {
            for(const auto& spec:specs)
            {
                Knob knob;
                knob.label=spec.label;
                knob.slider=std::make_unique<juce::Slider>(juce::Slider::RotaryHorizontalVerticalDrag,
                                                            juce::Slider::TextBoxBelow);
                knob.slider->setLookAndFeel(spec.look);
                knob.slider->setTextBoxStyle(juce::Slider::TextBoxBelow,false,68,14);
                knob.slider->setColour(juce::Slider::textBoxTextColourId,juce::Colour(0xffD4CFBA));
                knob.slider->setColour(juce::Slider::textBoxBackgroundColourId,juce::Colours::transparentBlack);
                knob.slider->setColour(juce::Slider::textBoxOutlineColourId,juce::Colours::transparentBlack);
                addAndMakeVisible(*knob.slider);
                knob.attachment=std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
                    state,spec.id,*knob.slider);
                knobs.emplace(spec.id,std::move(knob));
            }
        }

        // Every read-out says what its number is. Called once the attachments
        // exist: they install their own text functions.
        void showUnits()
        {
            for (const auto* id : { "bass16", "cello8", "viola8", "violin4", "brass", "bowNoise",
                                    "resonance", "drift", "drive", "ensembleDepth", "ensembleSpread",
                                    "phaser", "room", "width" })
                pui::showAsPercent (*knobs.at (id).slider);
            pui::showUnit (*knobs.at ("attack").slider, " s");
            pui::showUnit (*knobs.at ("release").slider, " s");
            pui::showAsFrequency (*knobs.at ("brightness").slider);
            pui::showUnit (*knobs.at ("ensembleRate").slider, " Hz");
            pui::showUnit (*knobs.at ("output").slider, " dB");
        }

        // What each control does, in plain words.
        void showTooltips()
        {
            circuitBox.setTooltip("The voice of the whole ensemble. Amber is warm: fuller lows, rounded highs and a valve-like drive. Silver is bright: lifted highs and a lighter low end. Velvet is soft: highs rolled well off and a gentler drive. All three play at the same loudness.");
            pitchBox.setTooltip("How far the pitch-bend wheel bends, in semitones.");
            const std::pair<const char*,const char*> tips[] {
                {"bass16","Level of the bass section, an octave below the note you play (16 foot)."},
                {"cello8","Level of the cello section, at the note you play (8 foot)."},
                {"viola8","Level of the viola section, at the note you play and slightly detuned (8 foot)."},
                {"violin4","Level of the violin section, an octave above the note you play (4 foot)."},
                {"brass","Blends in a brassy edge, made by shaping the string sound."},
                {"bowNoise","Level of the breathy noise of the bow on the strings."},
                {"attack","How long a note takes to swell in."},
                {"release","How long a note takes to fade after you let go."},
                {"brightness","Where the high-cut filter sits: lower is darker."},
                {"resonance","How much the filter rings at its cut-off."},
                {"drift","How much the tuning wanders, like an old instrument's."},
                {"drive","Saturation of the output circuit."},
                {"output","The level of everything the plug-in plays."},
                {"ensembleRate","How fast the ensemble chorus sweeps."},
                {"ensembleDepth","How far the ensemble chorus sweeps: more is lusher and more detuned."},
                {"ensembleSpread","How far the ensemble's three lines spread between left and right."},
                {"phaser","Amount of phaser sweep."},
                {"room","How much room sound is added."},
                {"width","How wide the sound is between left and right."},
            };
            for(const auto& [id,tip]:tips) knobs.at(id).slider->setTooltip(tip);
        }

        static constexpr int labelHeight=15,valueHeight=14;

        void layoutKnobs(juce::Rectangle<int> area,std::initializer_list<const char*> ids,int columns)
        {
            const int cellWidth=area.getWidth()/columns;
            int index=0;
            for(auto* id:ids)
            {
                auto& knob=knobs.at(id);
                auto cell=juce::Rectangle<int>(area.getX()+index*cellWidth,area.getY(),cellWidth,area.getHeight());
                // The name, the dial and its read-out stay together in the
                // middle of the cell: no gap between a name and its dial.
                const int dial=juce::jmin(cellWidth-6,cell.getHeight()-labelHeight-valueHeight-pui::knobgrid::rowGap);
                auto stack=cell.withSizeKeepingCentre(cellWidth,labelHeight+dial+valueHeight);
                knob.labelArea=stack.removeFromTop(labelHeight);
                knob.slider->setBounds(stack.withSizeKeepingCentre(juce::jmax(dial,72),stack.getHeight()));
                ++index;
            }
        }

        void paintBackground(juce::Graphics& graphics)
        {
            auto bounds=getLocalBounds().toFloat();
            graphics.setGradientFill({juce::Colour(0xff3A2A1E),bounds.getX(),bounds.getY(),
                                      juce::Colour(0xff0F100D),bounds.getRight(),bounds.getBottom(),false});
            graphics.fillRect(bounds);
            graphics.setColour(juce::Colour(0xffD7AE6D).withAlpha(.035f));
            for(int y=5;y<getHeight();y+=6) graphics.drawHorizontalLine(y,0.0f,(float)getWidth());
            graphics.setColour(juce::Colour(0xff080806));
            graphics.fillRect(0,64,getWidth(),7);
            graphics.setColour(juce::Colour(0xffC4954E));
            graphics.fillRect(0,64,getWidth(),1);
        }

        void paintHeader(juce::Graphics& graphics)
        {
            graphics.setColour(juce::Colour(0xffF2D58E));
            graphics.setFont(juce::FontOptions(28).withStyle("Bold"));
            graphics.drawText("WIRE CHOIR",28,13,310,31,juce::Justification::centredLeft);
            graphics.setColour(juce::Colour(0xff78C796));
            graphics.setFont(juce::FontOptions(10).withStyle("Bold"));
            graphics.drawText("DIVIDE-DOWN STRING ORCHESTRA  //  THREE-LINE ENSEMBLE",
                              30,45,500,13,juce::Justification::centredLeft);
            graphics.setColour(juce::Colour(0xffABA188));
            graphics.setFont(juce::FontOptions(10).withStyle("Bold"));
            graphics.drawText("CIRCUIT",circuitBox.getX(),8,circuitBox.getWidth(),13,juce::Justification::centredLeft);
            graphics.drawText("PITCH BEND RANGE",pitchBox.getX(),8,pitchBox.getWidth(),13,juce::Justification::centredLeft);
            graphics.drawText("VOICES "+juce::String(choir.uiActiveVoices.load()),
                              683,25,116,18,juce::Justification::centredRight);
        }

        void paintStringWindow(juce::Graphics& graphics)
        {
            auto area=displayArea.toFloat();
            graphics.setColour(juce::Colours::black.withAlpha(.42f));
            graphics.fillRoundedRectangle(area.translated(0,4),10);
            graphics.setGradientFill({juce::Colour(0xff6E472A),area.getX(),area.getY(),
                                      juce::Colour(0xff251A12),area.getRight(),area.getBottom(),false});
            graphics.fillRoundedRectangle(area,10);
            graphics.setColour(juce::Colour(0xffC28D50).withAlpha(.7f));
            graphics.drawRoundedRectangle(area,10,1.5f);
            auto inside=area.reduced(17,14);
            auto ensemble=inside.removeFromRight(270);
            inside.removeFromRight(14);
            graphics.setColour(juce::Colour(0xff070B09));
            graphics.fillRoundedRectangle(inside,6);
            graphics.setColour(juce::Colour(0xff080A08));
            graphics.fillRoundedRectangle(ensemble,6);
            paintStrings(graphics,inside);
            paintEnsemble(graphics,ensemble);
        }

        // One wire for each key of a real 61-key keyboard (C1 to C6), standing
        // over its own key. A wire bows and its key lights while that note
        // sounds, by the note's own envelope; at rest nothing moves. Notes
        // beyond either end light the arrow at that end.
        void paintStrings(juce::Graphics& graphics,juce::Rectangle<float> area)
        {
            static constexpr bool isBlack[12] { false,true,false,true,false,false,true,false,true,false,true,false };
            constexpr int lowest=36,highest=96;
            const std::array<juce::Colour,3> circuitColours {{
                juce::Colour(0xffE3A151),juce::Colour(0xff92C8C4),juce::Colour(0xffB78DD4)
            }};
            const auto colour=circuitColours[(size_t)juce::jlimit(0,2,choir.uiCircuit.load())];

            // The notes that are sounding, read from the voices themselves.
            std::array<float,128> noteEnergy {};
            for(size_t voice=0;voice<(size_t)WireChoirProcessor::numVoices;++voice)
            {
                const int note=choir.uiVoiceNote[voice].load(std::memory_order_relaxed)-1;
                if(note<0||note>127) continue;
                noteEnergy[(size_t)note]=juce::jmax(noteEnergy[(size_t)note],
                    juce::jlimit(0.0f,1.0f,choir.uiVoiceEnvelope[voice].load(std::memory_order_relaxed)));
            }

            graphics.saveState();
            graphics.reduceClipRegion(area.toNearestInt());
            graphics.setColour(juce::Colour(0xffABA188));
            graphics.setFont(juce::FontOptions(10).withStyle("Bold"));
            graphics.drawText("ONE WIRE FOR EACH KEY, C1 TO C6  //  A WIRE BOWS WHILE ITS NOTE SOUNDS",
                              (int)area.getX()+14,(int)area.getY()+5,(int)area.getWidth()-28,14,
                              juce::Justification::centredLeft);

            auto keyboard=area.withTrimmedTop(area.getHeight()-39.0f).reduced(13,2);
            const auto lowArrow=keyboard.removeFromLeft(12.0f);
            const auto highArrow=keyboard.removeFromRight(12.0f);
            int whiteCount=0;
            for(int note=lowest;note<=highest;++note) if(!isBlack[note%12]) ++whiteCount;
            const float whiteWidth=keyboard.getWidth()/(float)whiteCount;

            // Where each key's wire stands: over the middle of a white key,
            // over the join for a black one.
            std::array<float,128> wireX {};
            int white=0;
            for(int note=lowest;note<=highest;++note)
            {
                if(isBlack[note%12]) wireX[(size_t)note]=keyboard.getX()+(float)white*whiteWidth;
                else { wireX[(size_t)note]=keyboard.getX()+((float)white+.5f)*whiteWidth-.5f; ++white; }
            }

            const float wireTop=area.getY()+28.0f,wireBottom=keyboard.getY()-9.0f;
            graphics.setColour(juce::Colour(0xffB27B45).withAlpha(.45f));
            graphics.fillRect(keyboard.getX(),wireTop-1.0f,keyboard.getWidth(),1.0f);
            graphics.fillRect(keyboard.getX(),wireBottom,keyboard.getWidth(),1.0f);
            for(int note=lowest;note<=highest;++note)
            {
                const float energy=noteEnergy[(size_t)note];
                // On a whole pixel, so every wire at rest is the same crisp line.
                const float x=std::floor(wireX[(size_t)note])+.5f;
                const float displacement=(note&1?1.0f:-1.0f)*energy*5.0f;
                const float height=wireBottom-wireTop;
                juce::Path wire;
                wire.startNewSubPath(x,wireTop);
                wire.cubicTo(x+displacement,wireTop+height*.33f,x-displacement,wireTop+height*.66f,x,wireBottom);
                if(energy>.01f)
                {
                    graphics.setColour(colour.withAlpha(.10f+energy*.22f));
                    graphics.strokePath(wire,juce::PathStrokeType(5.0f));
                }
                graphics.setColour(colour.withAlpha(.45f+energy*.55f));
                graphics.strokePath(wire,juce::PathStrokeType(1.0f+energy*1.4f));
                graphics.setColour(juce::Colour(0xffD5BD83).withAlpha(.55f+energy*.45f));
                graphics.fillEllipse(x-2.0f,wireTop-2.0f,4.0f,4.0f);
                graphics.fillEllipse(x-2.0f,wireBottom-2.0f,4.0f,4.0f);
            }

            // The keyboard.
            white=0;
            graphics.setFont(juce::FontOptions(10));
            for(int note=lowest;note<=highest;++note)
            {
                if(isBlack[note%12]) continue;
                const float energy=noteEnergy[(size_t)note];
                const float x=keyboard.getX()+(float)white*whiteWidth;
                auto keyArea=juce::Rectangle<float>(x,keyboard.getY()+energy*2.0f,
                                                    whiteWidth-1.0f,keyboard.getHeight()-energy*2.0f);
                graphics.setColour(juce::Colour(0xffD8D0B9).interpolatedWith(colour,energy*.8f));
                graphics.fillRoundedRectangle(keyArea,1.5f);
                if(note%12==0)
                {
                    graphics.setColour(juce::Colour(0xff3A3324));
                    graphics.drawText(juce::MidiMessage::getMidiNoteName(note,true,true,3),
                                      juce::Rectangle<float>(x-2.0f,keyboard.getBottom()-13.0f,whiteWidth+3.0f,12.0f),
                                      juce::Justification::centred);
                }
                ++white;
            }
            white=0;
            for(int note=lowest;note<=highest;++note)
            {
                if(!isBlack[note%12]) { ++white; continue; }
                const float energy=noteEnergy[(size_t)note];
                const float width=whiteWidth*.56f;
                auto keyArea=juce::Rectangle<float>(keyboard.getX()+(float)white*whiteWidth-width*.5f,
                                                    keyboard.getY(),width,keyboard.getHeight()*.58f);
                graphics.setColour(juce::Colour(0xff1B1A14).interpolatedWith(colour,energy*.85f));
                graphics.fillRoundedRectangle(keyArea,1.5f);
                graphics.setColour(juce::Colour(0xff6B6046));
                graphics.drawRoundedRectangle(keyArea,1.5f,.7f);
            }

            float below=0.0f,above=0.0f;
            for(int note=0;note<lowest;++note)        below=juce::jmax(below,noteEnergy[(size_t)note]);
            for(int note=highest+1;note<128;++note)   above=juce::jmax(above,noteEnergy[(size_t)note]);
            const auto arrow=[&](juce::Rectangle<float> box,bool pointsLeft,float energy)
            {
                const float cx=box.getCentreX()+(pointsLeft?-1.0f:1.0f),cy=box.getCentreY();
                juce::Path shape;
                if(pointsLeft) shape.addTriangle(cx+3.5f,cy-7.0f,cx+3.5f,cy+7.0f,cx-4.0f,cy);
                else           shape.addTriangle(cx-3.5f,cy-7.0f,cx-3.5f,cy+7.0f,cx+4.0f,cy);
                graphics.setColour(juce::Colour(0xff4A4130).interpolatedWith(colour,energy));
                graphics.fillPath(shape);
            };
            arrow(lowArrow,true,below);
            arrow(highArrow,false,above);
            graphics.restoreState();
        }

        // The ensemble is three delay lines whose delay time is swept by a
        // three-phase LFO (line C runs opposite ways on left and right).
        // Shown as what they are: each line's delay time right now on a
        // millisecond scale, with the stretch it sweeps over at the current
        // Depth. With nothing sounding the markers hold still and dim.
        void paintEnsemble(juce::Graphics& graphics,juce::Rectangle<float> area)
        {
            static constexpr std::array<const char*,4> names {{"A","B","C left","C right"}};
            static constexpr std::array<float,4> base {{10.5f,14.2f,18.6f,18.6f}};
            static constexpr std::array<float,4> reach {{3.1f,4.0f,4.8f,4.8f}};
            const std::array<juce::Colour,4> colours {{
                juce::Colour(0xff72D09B),juce::Colour(0xffE1B45B),juce::Colour(0xff6DBCCB),juce::Colour(0xff6DBCCB)
            }};
            static constexpr float axisLow=5.0f,axisHigh=25.0f;
            const juce::Colour caption(0xffABA188),faint(0xff8A8068);

            graphics.saveState();
            graphics.reduceClipRegion(area.toNearestInt());
            auto panel=area.toNearestInt().reduced(12,10);
            graphics.setColour(caption);
            graphics.setFont(juce::FontOptions(10).withStyle("Bold"));
            graphics.drawText("ENSEMBLE: THREE DELAY LINES",panel.removeFromTop(14),juce::Justification::centredLeft);
            graphics.setColour(faint);
            graphics.setFont(juce::FontOptions(10));
            graphics.drawText(ensembleLive?"delay time now, swept by Rate and Depth"
                                          :"nothing sounding: held still",
                              panel.removeFromTop(13),juce::Justification::centredLeft);
            panel.removeFromTop(2);

            const float alive=ensembleLive?1.0f:.4f;
            juce::Rectangle<int> track;
            for(size_t line=0;line<4;++line)
            {
                auto row=panel.removeFromTop(18);
                graphics.setColour(colours[line].withAlpha(.55f+.45f*alive));
                graphics.setFont(juce::FontOptions(10).withStyle("Bold"));
                graphics.drawText(names[line],row.removeFromLeft(48),juce::Justification::centredLeft);
                graphics.setFont(juce::FontOptions(10));
                graphics.drawText(juce::String(shownLineMs[line],1)+" ms",row.removeFromRight(52),
                                  juce::Justification::centredRight);
                track=row;
                const auto rail=row.toFloat().reduced(0.0f,7.0f);
                graphics.setColour(juce::Colour(0xff25231B));
                graphics.fillRoundedRectangle(rail,2.0f);
                const auto xOf=[&rail](float ms)
                {
                    return rail.getX()+(juce::jlimit(axisLow,axisHigh,ms)-axisLow)/(axisHigh-axisLow)*rail.getWidth();
                };
                // The stretch this line sweeps over at the depth in use.
                const float sweep=reach[line]*juce::jlimit(0.0f,1.0f,shownDepth);
                if(sweep>.01f)
                {
                    graphics.setColour(colours[line].withAlpha(.30f*alive));
                    graphics.fillRoundedRectangle(xOf(base[line]-sweep),rail.getY()-2.0f,
                                                  xOf(base[line]+sweep)-xOf(base[line]-sweep),rail.getHeight()+4.0f,2.0f);
                }
                const float x=xOf(shownLineMs[line]);
                graphics.setColour(colours[line].withAlpha(alive));
                graphics.fillRoundedRectangle(x-1.5f,(float)row.getY()+2.0f,3.0f,(float)row.getHeight()-4.0f,1.5f);
            }
            // The millisecond scale under the tracks.
            auto scale=panel.removeFromTop(12).withX(track.getX()).withWidth(track.getWidth());
            graphics.setColour(faint);
            graphics.setFont(juce::FontOptions(10));
            graphics.drawText("5",scale,juce::Justification::centredLeft);
            graphics.drawText("15",scale,juce::Justification::centred);
            graphics.drawText("25 ms",scale.withLeft(scale.getRight()-40),juce::Justification::centredRight);
            panel.removeFromTop(6);

            paintScope(graphics,panel);
            graphics.restoreState();
        }

        // The output waveform, kept inside its box. Top and bottom are -6 dB.
        void paintScope(juce::Graphics& graphics,juce::Rectangle<int> whole)
        {
            const int shownMs=juce::roundToInt(WireChoirProcessor::scopeSize*8.0
                                               /juce::jmax(8000.0,choir.getSampleRate())*1000.0);
            graphics.setColour(juce::Colour(0xffABA188));
            graphics.setFont(juce::FontOptions(10).withStyle("Bold"));
            const auto captionRow=whole.removeFromTop(14);
            graphics.drawText("OUTPUT WAVEFORM, LAST "+juce::String(shownMs)+" ms",captionRow,
                              juce::Justification::centredLeft);
            graphics.setColour(juce::Colour(0xff8A8068));
            graphics.setFont(juce::FontOptions(10));
            graphics.drawText("top = -6 dB",captionRow,juce::Justification::centredRight);
            const auto area=whole.toFloat();
            graphics.setColour(juce::Colour(0xff020503));
            graphics.fillRoundedRectangle(area,3);
            graphics.setColour(juce::Colour(0xff24301F));
            graphics.fillRect(area.getX(),area.getCentreY(),area.getWidth(),1.0f);

            graphics.saveState();
            graphics.reduceClipRegion(whole.reduced(1));
            juce::Path path;
            const int write=choir.uiScopeWrite.load();
            const float half=area.getHeight()*.5f-2.0f;
            for(int point=0;point<WireChoirProcessor::scopeSize;++point)
            {
                const int index=(write+point)%WireChoirProcessor::scopeSize;
                const float x=area.getX()+(float)point*area.getWidth()/(float)(WireChoirProcessor::scopeSize-1);
                const float y=area.getCentreY()
                             -juce::jlimit(-1.0f,1.0f,choir.uiScope[(size_t)index].load()*2.0f)*half;
                if(point==0) path.startNewSubPath(x,y); else path.lineTo(x,y);
            }
            graphics.setColour(juce::Colour(0xffA5FFCD));
            graphics.strokePath(path,juce::PathStrokeType(1.2f));
            graphics.restoreState();
        }

        void paintCards(juce::Graphics& graphics)
        {
            const std::array<std::pair<juce::Rectangle<int>,const char*>,3> cards {{
                {registerCard,"SECTION LEVELS"},{toneCard,"ENVELOPE AND TONE"},{ensembleCard,"ENSEMBLE AND SPACE"}
            }};
            for(const auto& [bounds,title]:cards)
            {
                auto area=bounds.toFloat();
                graphics.setColour(juce::Colours::black.withAlpha(.35f));
                graphics.fillRoundedRectangle(area.translated(0,3),8);
                graphics.setGradientFill({juce::Colour(0xff2B271E),area.getX(),area.getY(),
                                          juce::Colour(0xff171711),area.getX(),area.getBottom(),false});
                graphics.fillRoundedRectangle(area,8);
                graphics.setColour(juce::Colour(0xff776747));
                graphics.drawRoundedRectangle(area,8,1);
                graphics.setColour(juce::Colour(0xffE2BD68));
                graphics.setFont(juce::FontOptions(12).withStyle("Bold"));
                graphics.drawText(title,bounds.getX()+13,bounds.getY()+8,bounds.getWidth()-26,18,
                                  juce::Justification::centredLeft);
            }
            graphics.setFont(juce::FontOptions(10).withStyle("Bold"));
            for(const auto& [id,knob]:knobs)
            {
                juce::ignoreUnused(id);
                graphics.setColour(juce::Colour(0xffC8BC98));
                // Always 10 pt: every column is wide enough for its name.
                graphics.drawFittedText(knob.label,knob.labelArea.expanded(4,0),juce::Justification::centred,1,1.0f);
            }
        }

        static constexpr float twoPi=juce::MathConstants<float>::twoPi;
        WireChoirProcessor& choir;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF cream,orange,green,blue;
        juce::ComboBox circuitBox,pitchBox;
        std::unique_ptr<ComboAttachment> circuitAttachment,pitchAttachment;
        std::map<juce::String,Knob> knobs;
        juce::Rectangle<int> displayArea,registerCard,toneCard,ensembleCard;
        // What the ensemble display shows (see paintEnsemble).
        std::array<float,4> shownLineMs {{10.5f,14.2f,18.6f,18.6f}};
        float shownDepth=0.0f;
        bool ensembleLive=false;
        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(WireChoirEditor)
    };
}
