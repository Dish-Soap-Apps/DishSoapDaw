#pragma once
#include "Looper.h"
#include "core/PluginUI.h"
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <vector>

namespace dishsoap
{
class LooperEditor final:public juce::AudioProcessorEditor,private juce::Timer
{
public:
    explicit LooperEditor(LooperProcessor&owner):juce::AudioProcessorEditor(owner),proc(owner),state(owner.getState())
    {
        gold.arc=juce::Colour(0xffFFD166);cyan.arc=juce::Colour(0xff55E6E0);coral.arc=juce::Colour(0xffFF7B72);setLookAndFeel(&base);
        setTitle("Dish Soap Looper tempo-aware performance tape loop");setDescription("Quantized capture, overdub and undo with reverse, half speed, decay and nondestructive mutation.");
        addKnob("input","RECORD INPUT",&gold);addKnob("overdub","OVERDUB LEVEL",&coral);addKnob("decay","LOOP DECAY",&coral);addKnob("mutation","MUTATION",&cyan);addKnob("wow","TAPE WOW",&gold);addKnob("tone","LOOP TONE",&gold);addKnob("drive","TAPE DRIVE",&coral);addKnob("mix","LOOP LEVEL",&cyan);addKnob("output","OUTPUT",&cyan);
        applyUnits();
        barsBox.addItemList({"1 BAR","2 BARS","4 BARS","8 BARS"},1);styleBox(barsBox);addAndMakeVisible(barsBox);barsAttachment=std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(state,"bars",barsBox);
        addToggle(quantize,"QUANTIZE","quantize");addToggle(follow,"FOLLOW TEMPO","followTempo");addToggle(reverse,"REVERSE","reverse");addToggle(half,"HALF SPEED","halfSpeed");
        addAction(record,"RECORD",[this]{proc.requestRecord();},juce::Colour(0xff8B3440));addAction(play,"PLAY / STOP",[this]{proc.requestPlay();},juce::Colour(0xff245C5B));addAction(overdubButton,"OVERDUB",[this]{proc.requestOverdub();},juce::Colour(0xff7A4B2B));addAction(clear,"CLEAR",[this]{proc.requestClear();},juce::Colour(0xff3D4657));undo.setTooltip("Takes back the last overdub, or puts it back. It is ready once an overdub has gone once round the loop.");clear.setTooltip("Erases the loop. This cannot be undone.");mutate.setTooltip("Picks a new variation for Mutation. It only changes the sound when Mutation is above zero.");addAction(undo,"UNDO / REDO",[this]{proc.requestUndo();},juce::Colour(0xff3D4657));addAction(mutate,"NEW VARIATION",[this]{proc.requestMutate();},juce::Colour(0xff315D72));
        addAction (exportButton, "EXPORT LOOP AS WAV", [this] { chooseExport(); }, juce::Colour (0xff315D72));
        play.setTooltip ("Starts or stops the loop. It works once a loop has been recorded.");
        overdubButton.setTooltip ("Records on top of the loop as it plays. It works once a loop has been recorded.");
        exportButton.setTooltip ("Save the recorded/overdubbed loop as a portable 32-bit float WAV. Tape effects, reverse and tempo changes are not baked in.");
        saveStatus.setColour (juce::Label::textColourId, pui::dim);
        saveStatus.setFont (juce::FontOptions (10));
        saveStatus.setMinimumHorizontalScale (1.0f);
        saveStatus.setJustificationType (juce::Justification::centred);
        saveStatus.setTooltip ("The loop's audio is kept inside the project. \"Loop copied to project\" means the host has taken the latest loop; it is only on disk once you save the project.");
        addAndMakeVisible (saveStatus);
        setSize(1120,720);timerCallback();startTimerHz(30);
    }
    ~LooperEditor()override{stopTimer();setLookAndFeel(nullptr);for(auto&[id,k]:knobs){juce::ignoreUnused(id);k.slider->setLookAndFeel(nullptr);}}
    void timerCallback()override
    {
        // Buttons the processor would ignore right now are disabled and faded.
        // uiState: 0 empty, 1 waiting for the beat, 2 recording, 3 playing, 4 overdubbing, 5 stopped.
        const int loopState = proc.uiState.load();
        const bool recorded = proc.uiRecordedSeconds.load() > 0;
        const bool hasLoop = loopState >= 3 || (loopState == 1 && recorded);
        pui::setActive (play, hasLoop);
        pui::setActive (overdubButton, hasLoop);
        pui::setActive (clear, loopState != 0);
        pui::setActive (undo, proc.uiUndoAvailable.load());
        pui::setActive (mutate, state.getRawParameterValue ("mutation")->load() > 0.0005f);
        pui::setActive (exportButton, recorded);
        saveStatus.setText (proc.hasUnsavedLoopChanges() ? "LOOP CHANGED - SAVE PROJECT"
            : proc.uiRecordedSeconds.load() > 0 ? "LOOP COPIED TO PROJECT" : "LOOP AUDIO SAVES WITH PROJECT",
            juce::dontSendNotification);
        repaint(deckArea);repaint(meterArea);
    }
    void paint(juce::Graphics&g)override
    {
        pui::background(g,getLocalBounds().toFloat());g.setColour(juce::Colour(0xffFF7B72));g.fillEllipse(16,12,13,13);g.setColour(pui::bg0);g.fillEllipse(20,16,5,5);g.setColour(pui::text);g.setFont(juce::FontOptions(17).withStyle("Bold"));g.drawText("Looper",38,0,250,38,juce::Justification::centredLeft);g.setColour(pui::faint);g.setFont(juce::FontOptions(10));g.drawText("DISH SOAP  |  NONDESTRUCTIVE LOOP WORKBENCH",0,0,getWidth()-16,38,juce::Justification::centredRight);
        pui::card(g,transportCard.toFloat());pui::card(g,deckCard.toFloat());pui::card(g,characterCard.toFloat());pui::card(g,outputCard.toFloat());heading(g,transportCard,"RECORD AND PLAY",juce::Colour(0xffFF7B72));heading(g,deckCard,"THE LOOP AND ITS PLAY POSITION",juce::Colour(0xffFFD166));heading(g,characterCard,"OVERDUB AND TAPE SOUND",juce::Colour(0xff55E6E0));heading(g,outputCard,"LEVELS AND OUTPUT",juce::Colour(0xff55E6E0));
        g.setColour(pui::dim);g.setFont(juce::FontOptions(10).withStyle("Bold"));g.drawText("LOOP LENGTH",barsLabel,juce::Justification::centredLeft);for(auto&[id,k]:knobs){juce::ignoreUnused(id);g.drawText(k.label,k.labelArea,juce::Justification::centred);}paintDeck(g,deckArea);paintMeters(g,meterArea);
    }
    void resized()override
    {
        auto body=getLocalBounds();body.removeFromTop(38);body.reduce(12,10);auto upper=body.removeFromTop(510);body.removeFromTop(10);outputCard=body;transportCard=upper.removeFromLeft(252);upper.removeFromLeft(10);characterCard=upper.removeFromRight(292);upper.removeFromRight(10);deckCard=upper;
        auto t=transportCard.reduced(11).withTrimmedTop(24);barsLabel=t.removeFromTop(13);barsBox.setBounds(t.removeFromTop(36));t.removeFromTop(8);int rowH=44;record.setBounds(t.removeFromTop(rowH).reduced(2));play.setBounds(t.removeFromTop(rowH).reduced(2));overdubButton.setBounds(t.removeFromTop(rowH).reduced(2));t.removeFromTop(4);auto pair=t.removeFromTop(rowH);clear.setBounds(pair.removeFromLeft(pair.getWidth()/2).reduced(2));undo.setBounds(pair.reduced(2));mutate.setBounds(t.removeFromTop(rowH).reduced(2));t.removeFromTop(8);auto toggles=t.removeFromTop(80).expanded(5,0);layoutToggles(toggles);t.removeFromTop(6);exportButton.setBounds(t.removeFromTop(44).reduced(2));saveStatus.setBounds(t.removeFromTop(28));
        deckArea=deckCard.reduced(12).withTrimmedTop(24);layoutGrid(characterCard.reduced(10).withTrimmedTop(23),{"input","overdub","decay","mutation","wow","tone","drive"},2);auto out=outputCard.reduced(12).withTrimmedTop(23);meterArea=out.removeFromLeft(out.getWidth()-246);out.removeFromLeft(8);layoutRow(out,{"mix","output"});
    }
private:
    void chooseExport()
    {
        chooser = std::make_unique<juce::FileChooser> ("Export raw loop",
            juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Recorded Loop.wav"), "*.wav");
        const juce::Component::SafePointer<LooperEditor> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
            | juce::FileBrowserComponent::warnAboutOverwriting, [safe] (const juce::FileChooser& fileChooser)
        {
            if (safe == nullptr || fileChooser.getResult() == juce::File()) return;
            // Use exactly the path whose overwrite was confirmed by the dialog.
            const auto result = safe->proc.exportLoop (fileChooser.getResult());
            if (result.failed())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                    "Loop export", result.getErrorMessage());
        });
    }
    juce::TextButton exportButton;
    juce::Label saveStatus;
    std::unique_ptr<juce::FileChooser> chooser;
    // Read-outs say what their number is. Called once the knobs (and so their attachments) exist.
    void applyUnits()
    {
        for (const auto* id : { "input", "output" })
            pui::showUnit (*knobs[id].slider, " dB");
        for (const auto* id : { "overdub", "mutation", "wow", "drive", "mix" })
            pui::showAsPercent (*knobs[id].slider);
        pui::showAsFrequency (*knobs["tone"].slider);
        // Loop Decay is the gain the loop keeps each time round: 1 is none, 0.5 is 6 dB a pass.
        auto& decay = *knobs["decay"].slider;
        decay.textFromValueFunction = [] (double value)
        {
            return value >= 0.9995 ? juce::String ("No decay")
                                   : juce::String (juce::Decibels::gainToDecibels (value), 2) + " dB";
        };
        decay.valueFromTextFunction = [] (const juce::String& text)
        {
            if (! text.containsAnyOf ("0123456789")) return 1.0;
            return juce::Decibels::decibelsToGain (-std::abs (text.retainCharacters ("-0123456789.").getDoubleValue()));
        };
        decay.setTextValueSuffix ({});
        decay.updateText();
        decay.setTooltip ("LOOP DECAY: how much quieter the loop gets each time round.");
    }
    struct Knob{std::unique_ptr<juce::Slider>slider;std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>attachment;juce::String label;juce::Rectangle<int>labelArea;};
    void styleBox(juce::ComboBox&b){b.setColour(juce::ComboBox::backgroundColourId,juce::Colour(0xff141A24));b.setColour(juce::ComboBox::textColourId,pui::text);b.setColour(juce::ComboBox::outlineColourId,juce::Colour(0xff536079));}
    void addAction(juce::TextButton&b,const juce::String&text,std::function<void()>fn,juce::Colour colour){b.setButtonText(text);b.setColour(juce::TextButton::buttonColourId,colour);b.setColour(juce::TextButton::textColourOffId,pui::text);b.onClick=std::move(fn);addAndMakeVisible(b);}
    void addToggle(juce::ToggleButton&b,const juce::String&text,const juce::String&id){b.setButtonText(text);b.setColour(juce::ToggleButton::textColourId,pui::dim);addAndMakeVisible(b);toggleAttachments.push_back(std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(state,id,b));}
    // Two rows of two ticks. The right column gets the room its longer name
    // needs (FOLLOW TEMPO), so no name is squeezed; both rows share one split.
    void layoutToggles(juce::Rectangle<int>a)
    {
        const juce::Font font(juce::FontOptions(15.0f));
        auto need=[&font](const juce::ToggleButton&b){return juce::GlyphArrangement::getStringWidthInt(font,b.getButtonText())+34;};
        const int left=juce::jmax(juce::jmax(need(quantize),need(reverse)),a.getWidth()-juce::jmax(need(follow),need(half)));
        auto top=a.removeFromTop(a.getHeight()/2);quantize.setBounds(top.removeFromLeft(left));follow.setBounds(top);
        reverse.setBounds(a.removeFromLeft(left));half.setBounds(a);
    }
    void addKnob(const juce::String&id,const juce::String&label,juce::LookAndFeel*look){Knob k;k.label=label;k.slider=std::make_unique<juce::Slider>(juce::Slider::RotaryHorizontalVerticalDrag,juce::Slider::TextBoxBelow);k.slider->setLookAndFeel(look);k.slider->setTextBoxStyle(juce::Slider::TextBoxBelow,false,84,14);k.slider->setColour(juce::Slider::textBoxTextColourId,pui::dim);k.slider->setColour(juce::Slider::textBoxOutlineColourId,juce::Colours::transparentBlack);k.slider->setColour(juce::Slider::textBoxBackgroundColourId,juce::Colours::transparentBlack);k.slider->setTooltip(label);addAndMakeVisible(*k.slider);k.attachment=std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(state,id,*k.slider);knobs.emplace(id,std::move(k));}
    void layoutGrid(juce::Rectangle<int>a,std::initializer_list<const char*>ids,int columns){int rows=((int)ids.size()+columns-1)/columns,w=a.getWidth()/columns,h=a.getHeight()/rows,index=0;for(auto*id:ids){auto cell=juce::Rectangle<int>(a.getX()+index%columns*w,a.getY()+index/columns*h,w,h);auto&k=knobs[id];k.labelArea=cell.removeFromTop(pui::knobgrid::label);cell.removeFromBottom(pui::knobgrid::rowGap);k.slider->setBounds(cell.reduced(4,1));++index;}}
    void layoutRow(juce::Rectangle<int>a,std::initializer_list<const char*>ids){int w=a.getWidth()/(int)ids.size();for(auto*id:ids){auto cell=a.removeFromLeft(w);auto&k=knobs[id];k.labelArea=cell.removeFromTop(14);k.slider->setBounds(cell.reduced(4,0));}}
    void heading(juce::Graphics&g,juce::Rectangle<int>b,const juce::String&t,juce::Colour c){g.setColour(c.withAlpha(.94f));g.setFont(juce::FontOptions(10).withStyle("Bold"));g.drawText(t,b.getX()+12,b.getY()+7,b.getWidth()-24,12,juce::Justification::centredLeft);}
    void paintReel(juce::Graphics&g,juce::Point<float>centre,float radius,float phase)
    {g.setColour(juce::Colours::black.withAlpha(.4f));g.fillEllipse(centre.x-radius-4.0f,centre.y-radius+1.0f,radius*2.0f+8.0f,radius*2.0f+8.0f);g.setColour(juce::Colour(0xffC6CEDC));g.fillEllipse(centre.x-radius,centre.y-radius,radius*2.0f,radius*2.0f);g.setColour(juce::Colour(0xff343C49));g.fillEllipse(centre.x-radius*.78f,centre.y-radius*.78f,radius*1.56f,radius*1.56f);for(int spoke=0;spoke<3;++spoke){float a=phase+static_cast<float>(spoke)*juce::MathConstants<float>::twoPi/3.0f;g.setColour(juce::Colour(0xffC6CEDC));g.fillEllipse(centre.x+std::cos(a)*radius*.45f-radius*.18f,centre.y+std::sin(a)*radius*.45f-radius*.18f,radius*.36f,radius*.36f);}g.setColour(juce::Colour(0xffFFD166));g.fillEllipse(centre.x-8.0f,centre.y-8.0f,16.0f,16.0f);}
    void paintDeck(juce::Graphics&g,juce::Rectangle<int>bounds)
    {
        auto p=bounds.toFloat();pui::displayPanel(g,p,14);p.reduce(8.0f,8.0f);g.setGradientFill({juce::Colour(0xff3A3028),p.getX(),p.getY(),juce::Colour(0xff101720),p.getRight(),p.getBottom(),true});g.fillRoundedRectangle(p,10);float pos=proc.uiPosition.load(),phase=pos*juce::MathConstants<float>::twoPi*4.0f;auto left=juce::Point<float>(p.getX()+p.getWidth()*.25f,p.getY()+105.0f),right=juce::Point<float>(p.getX()+p.getWidth()*.75f,p.getY()+105.0f);paintReel(g,left,60.0f,phase);paintReel(g,right,60.0f,-phase);
        juce::Path tape;tape.startNewSubPath(left.x,left.y+61.0f);tape.cubicTo(left.x+35.0f,p.getY()+205.0f,right.x-35.0f,p.getY()+205.0f,right.x,right.y+61.0f);g.setColour(juce::Colour(0xffA86C3C));g.strokePath(tape,juce::PathStrokeType(5));auto display=juce::Rectangle<float>(p.getX()+24.0f,p.getY()+225.0f,p.getWidth()-48.0f,150.0f);g.setColour(juce::Colour(0xff0A111A));g.fillRoundedRectangle(display,8);g.setColour(juce::Colour(0xff303A4C));for(int i=1;i<8;++i)g.drawVerticalLine(static_cast<int>(display.getX()+display.getWidth()*static_cast<float>(i)/8.0f),display.getY(),display.getBottom());juce::Path wave;for(int i=0;i<LooperProcessor::waveformPoints;++i){float x=display.getX()+display.getWidth()*static_cast<float>(i)/static_cast<float>(LooperProcessor::waveformPoints-1);float v=proc.uiWaveform[(size_t)i].load();float polarity=(i&1)!=0?1.0f:-1.0f;float y=display.getCentreY()-juce::jlimit(0.0f,1.0f,v*3.0f)*display.getHeight()*.42f*polarity;if(i==0)wave.startNewSubPath(x,y);else wave.lineTo(x,y);}g.setColour(juce::Colour(0xff55E6E0));g.strokePath(wave,juce::PathStrokeType(2));g.setColour(juce::Colour(0xffFF7B72));float playX=display.getX()+display.getWidth()*pos;g.drawVerticalLine((int)playX,display.getY(),display.getBottom());
        std::array<juce::String,6>states{"EMPTY","WAITING FOR BEAT","RECORDING","PLAYING","OVERDUBBING","STOPPED"};int stateValue=juce::jlimit(0,5,proc.uiState.load());auto status=p.toNearestInt().reduced(18).removeFromBottom(28);g.setColour(juce::Colours::black.withAlpha(.55f));g.fillRoundedRectangle(status.toFloat(),7);g.setColour(stateValue==2?juce::Colour(0xffFF7B72):stateValue==4?juce::Colour(0xffFFD166):juce::Colour(0xff55E6E0));g.setFont(juce::FontOptions(10).withStyle("Bold"));g.drawText(states[(size_t)stateValue]+"   "+juce::String(proc.uiRecordedSeconds.load(),2)+" s LONG   "+juce::String(proc.uiBpm.load(),1)+" BPM   "+(state.getRawParameterValue("mutation")->load()>0.001f?"VARIATION "+juce::String(proc.uiMutationSeed.load()%100+1):juce::String("MUTATION OFF")),status,juce::Justification::centred);
    }
    // Two level bars of the same size on one dB scale: the sound coming in
    // and the sound going out (what you play and the loop together, after Loop Level and Output).
    void paintMeters(juce::Graphics&g,juce::Rectangle<int>bounds)
    {
        auto panel=bounds.toFloat();pui::displayPanel(g,panel,8);
        auto area=bounds.reduced(10,8);constexpr float lowDb=-48.0f;constexpr int nameWidth=64;
        auto scaleRow=area.removeFromBottom(14);area.removeFromBottom(3);
        const int rowHeight=area.getHeight()/2;const float barsTop=(float)area.getY()+5.0f;
        const std::array<float,2>values{proc.uiInputLevel.load(),proc.uiOutputLevel.load()};
        const std::array<juce::String,2>names{"INPUT","OUTPUT"};
        juce::Rectangle<float>bar;
        for(int index=0;index<2;++index)
        {
            auto row=area.removeFromTop(rowHeight);g.setColour(pui::dim);g.setFont(juce::FontOptions(10).withStyle("Bold"));
            g.drawText(names[(size_t)index],row.removeFromLeft(nameWidth),juce::Justification::centredLeft);
            bar=row.reduced(0,5).toFloat();g.setColour(juce::Colour(0xff20293A));g.fillRoundedRectangle(bar,3);
            const float db=juce::Decibels::gainToDecibels(values[(size_t)index],-100.0f);
            const float filled=juce::jlimit(0.0f,1.0f,(db-lowDb)/-lowDb);
            g.setColour(index?pui::after:pui::before);
            if(filled>0.0f)g.fillRoundedRectangle(bar.withWidth(bar.getWidth()*filled),3);
        }
        g.setFont(juce::FontOptions(10));   // the scale under both bars
        for(int db=(int)lowDb;db<=0;db+=12)
        {
            const float x=bar.getX()+((float)db-lowDb)/-lowDb*bar.getWidth();
            g.setColour(pui::line.withAlpha(0.7f));g.drawVerticalLine((int)juce::jmin(x,bar.getRight()-1.0f),barsTop,(float)scaleRow.getY());
            g.setColour(pui::faint);const juce::String label=db==0?juce::String("0 dB"):juce::String(db);
            const auto justification=db==(int)lowDb?juce::Justification::centredLeft:db==0?juce::Justification::centredRight:juce::Justification::centred;
            const int labelX=db==(int)lowDb?(int)x:db==0?(int)x-40:(int)x-20;
            g.drawText(label,labelX,scaleRow.getY(),40,scaleRow.getHeight(),justification);
        }
    }
    LooperProcessor&proc; juce::TooltipWindow tooltipWindow { this, 600 };juce::AudioProcessorValueTreeState&state;pui::ArcKnobLNF base,gold,cyan,coral;std::map<juce::String,Knob>knobs;juce::ComboBox barsBox;std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>barsAttachment;juce::ToggleButton quantize,follow,reverse,half;std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>>toggleAttachments;juce::TextButton record,play,overdubButton,clear,undo,mutate;juce::Rectangle<int>transportCard,deckCard,characterCard,outputCard,deckArea,meterArea,barsLabel;
};
}
