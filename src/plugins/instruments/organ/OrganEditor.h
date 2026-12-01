#pragma once
#include "Organ.h"
#include "core/PluginUI.h"
#include <array>
#include <map>
#include <memory>
#include <vector>

namespace dishsoap
{
class OrganEditor final:public juce::AudioProcessorEditor,private juce::Timer
{
public:
    explicit OrganEditor(OrganProcessor&owner):AudioProcessorEditor(owner),organ(owner),state(owner.getState())
    {
        amber.arc=juce::Colour(0xffE4A84B);cream.arc=juce::Colour(0xffE4D7B4);green.arc=juce::Colour(0xff77B58B);setLookAndFeel(&base);
        setTitle("Dish Soap Organ tonewheel console");setDescription("Nine-drawbar tonewheel organ with percussion, scanner chorus and dual-rotor cabinet.");
        const juce::String feet[]{"16'",juce::String::fromUTF8 ("5⅓'"),"8'","4'",juce::String::fromUTF8 ("2⅔'"),"2'",juce::String::fromUTF8 ("1⅗'"),juce::String::fromUTF8 ("1⅓'"),"1'"};
        for(int i=0;i<9;++i){auto&d=drawbars[(size_t)i];d.slider.setSliderStyle(juce::Slider::LinearVertical);d.slider.setTextBoxStyle(juce::Slider::TextBoxBelow,false,44,16);d.slider.setColour(juce::Slider::textBoxTextColourId,juce::Colour(0xffB9A98B));d.slider.setColour(juce::Slider::textBoxOutlineColourId,juce::Colours::transparentBlack);d.slider.setColour(juce::Slider::textBoxBackgroundColourId,juce::Colours::transparentBlack);d.slider.setColour(juce::Slider::trackColourId,i<2?juce::Colour(0xff9B5B45):i==2?juce::Colour(0xffE3DDD0):juce::Colour(0xff38352F));d.slider.setColour(juce::Slider::backgroundColourId,juce::Colour(0xff171714));d.label=feet[i];addAndMakeVisible(d.slider);d.attachment=std::make_unique<SliderAttachment>(state,"draw"+juce::String(i+1),d.slider);
            // Read as an organist reads a drawbar: 0 (pushed in, silent) to 8 (pulled full out).
            d.slider.textFromValueFunction=[](double v){return juce::String(v*8.0,1);};d.slider.valueFromTextFunction=[](const juce::String&t){return juce::jlimit(0.0,1.0,t.retainCharacters("0123456789.").getDoubleValue()/8.0);};d.slider.updateText();
            d.slider.setTooltip(feet[i]+" drawbar: 0 is silent, 8 is full. "+juce::String(i==0?"Sounds an octave below the note":i==1?"Sounds a fifth above the note, an octave down":i==2?"Sounds the note itself":i==3?"Sounds an octave above the note":i==4?"Sounds an octave and a fifth above":i==5?"Sounds two octaves above":i==6?"Sounds two octaves and a third above":i==7?"Sounds two octaves and a fifth above":"Sounds three octaves above"));}
        addChoice(scanner,"scanner",scannerAttachment,{"OFF","CHORUS C1","CHORUS C2","CHORUS C3","VIBRATO V1","VIBRATO V2","VIBRATO V3"});addChoice(rotary,"rotary",rotaryAttachment,{"STOP","SLOW","FAST"});addChoice(percHarm,"percHarmonic",percHarmAttachment,{"SECOND","THIRD"});addChoice(percDecay,"percDecay",percDecayAttachment,{"FAST","SLOW"});addChoice(percVolume,"percVolume",percVolumeAttachment,{"NORMAL","SOFT"});addToggle(foldback,"REAL ORGAN RANGE","foldback");
        scanner.setTooltip("Vibrato / chorus: the scanner's three chorus (C) and three vibrato (V) depths, 1 the lightest");
        foldback.setTooltip("Real organ range: on, drawbar pitches beyond the 91 wheels of a real organ stay on its highest or lowest wheel, as the real instrument does. Off, every pitch is exact");
        addKnobs({{"click","KEY CLICK"},{"leakage","LEAKAGE"},{"percussion","PERCUSSION"}},amber);addKnobs({{"expression","EXPRESSION"},{"drive","TUBE DRIVE"},{"tone","TONE"}},cream);addKnobs({{"rotaryMix","ROTARY MIX"},{"width","WIDTH"},{"output","OUTPUT"}},green);
        percHarm.setTooltip("Percussion harmonic: the percussion sounds the second harmonic (an octave up) or the third (an octave and a fifth up). Applies when Percussion is above zero");percDecay.setTooltip("Percussion decay: how fast the percussion fades. Applies when Percussion is above zero");percVolume.setTooltip("Percussion volume: normal or soft. Applies when Percussion is above zero");
        rotary.setTooltip("Rotary speed: stopped, slow (chorale) or fast (tremolo). Applies when Rotary Mix is above zero");knobs["width"].slider->setTooltip("Width: how far the cabinet spreads left and right. Applies when Rotary Mix is above zero");
        knobs["click"].slider->setTooltip("Key click: the short click of the key contacts at the start of each note");knobs["leakage"].slider->setTooltip("Leakage: a faint bleed of the neighbouring tonewheels, as in a real organ");knobs["percussion"].slider->setTooltip("Percussion: a short, decaying harmonic at the start of each note");
        knobs["expression"].slider->setTooltip("Expression: the swell pedal, the overall volume before the drive");knobs["rotaryMix"].slider->setTooltip("Rotary mix: how much of the sound goes through the rotary speaker");
        updateActive();
        setSize(1120,712);startTimerHz(30);
    }
    ~OrganEditor()override{stopTimer();setLookAndFeel(nullptr);for(auto&[id,k]:knobs){juce::ignoreUnused(id);k.slider->setLookAndFeel(nullptr);}}
    void timerCallback()override{updateActive();repaint(rotorArea);repaint(scopeArea);}
    void paint(juce::Graphics&g)override
    {
        auto f=getLocalBounds().toFloat();g.setGradientFill({juce::Colour(0xff3B2418),f.getX(),f.getY(),juce::Colour(0xff171410),f.getRight(),f.getBottom(),true});g.fillRect(f);for(int y=0;y<getHeight();y+=7){g.setColour(juce::Colours::black.withAlpha(.045f));g.drawHorizontalLine(y,0,(float)getWidth());}
        g.setColour(juce::Colour(0xffE4D7B4));g.setFont(juce::FontOptions(19).withStyle("Bold"));g.drawText("ORGAN",22,0,180,42,juce::Justification::centredLeft);g.setColour(juce::Colour(0xffA98E6B));g.setFont(juce::FontOptions(10).withStyle("Bold"));g.drawText("DISH SOAP ELECTRIC ORGAN CO.  /  NINE TONE CONTROLS  /  DUAL ROTOR",0,0,getWidth()-20,42,juce::Justification::centredRight);
        card(g,drawbarCard,"DRAWBARS",juce::Colour(0xffE4D7B4));card(g,scannerCard,"VIBRATO, PERCUSSION AND KEYS",juce::Colour(0xffE4A84B));card(g,rotaryCard,"ROTARY SPEAKER",juce::Colour(0xff77B58B));card(g,masterCard,"EXPRESSION, DRIVE AND OUTPUT",juce::Colour(0xffE4D7B4));
        paintDrawbarScale(g);
        g.setColour(juce::Colour(0xffAA9C83));g.setFont(juce::FontOptions(10).withStyle("Bold"));
        g.drawFittedText("VIBRATO / CHORUS",scannerCaption,juce::Justification::centredLeft,2,1.0f);g.drawFittedText("PERCUSSION HARMONIC",percHarmCaption,juce::Justification::centredLeft,2,1.0f);
        g.drawFittedText("PERCUSSION DECAY",percDecayCaption,juce::Justification::centredLeft,2,1.0f);g.drawFittedText("PERCUSSION VOLUME",percVolumeCaption,juce::Justification::centredLeft,2,1.0f);
        g.drawText("ROTARY SPEED",rotaryCaption,juce::Justification::bottomLeft);
        for(auto&d:drawbars){g.setColour(juce::Colour(0xffB9A98B));g.setFont(juce::FontOptions(10).withStyle("Bold"));g.drawText(d.label,d.labelArea,juce::Justification::centred);}
        for(auto&[id,k]:knobs){juce::ignoreUnused(id);g.setColour(juce::Colour(0xffAA9C83));g.setFont(juce::FontOptions(10).withStyle("Bold"));g.drawText(k.label,k.labelArea,juce::Justification::centred);}paintRotors(g);paintScope(g);
    }
    void resized()override
    {
        auto body=getLocalBounds();body.removeFromTop(42);body.reduce(12,9);auto top=body.removeFromTop(385);body.removeFromTop(10);auto bottom=body;drawbarCard=top.removeFromLeft(660);top.removeFromLeft(10);rotaryCard=top;scannerCard=bottom.removeFromLeft(560);bottom.removeFromLeft(10);masterCard=bottom;
        auto bars=drawbarCard.reduced(12).withTrimmedTop(27);drawbarScale=bars.removeFromLeft(30);int w=bars.getWidth()/9;for(auto&d:drawbars){auto cell=bars.removeFromLeft(w);d.labelArea=cell.removeFromTop(18);d.slider.setBounds(cell.reduced(8,2));}
        auto scan=scannerCard.reduced(12).withTrimmedTop(26);auto choices=scan.removeFromLeft(236);
        const auto choiceRow=[&choices](juce::Rectangle<int>&caption,juce::ComboBox&box){auto row=choices.removeFromTop(36);caption=row.removeFromLeft(88);box.setBounds(row);choices.removeFromTop(6);};
        choiceRow(scannerCaption,scanner);choiceRow(percHarmCaption,percHarm);choiceRow(percDecayCaption,percDecay);choiceRow(percVolumeCaption,percVolume);foldback.setBounds(choices.removeFromTop(36));scan.removeFromLeft(8);layoutRow(scan,{"click","leakage","percussion"},72);
        auto rotor=rotaryCard.reduced(12).withTrimmedTop(26);auto controls=rotor.removeFromBottom(135);rotor.removeFromBottom(6);
        {auto left=controls.removeFromLeft(130);auto stack=left.withSizeKeepingCentre(130,13+72+16).withY(controls.getY()+(controls.getHeight()-(13+72+16))/2);rotaryCaption=stack.removeFromTop(14);stack.removeFromTop(3);rotary.setBounds(stack.removeFromTop(36));}
        layoutRow(controls,{"rotaryMix","width"},72);rotorArea=rotor;
        auto master=masterCard.reduced(12).withTrimmedTop(26);scopeArea=master.removeFromTop(90);master.removeFromTop(5);layoutRow(master,{"expression","drive","tone","output"},64);
    }
private:
    using SliderAttachment=juce::AudioProcessorValueTreeState::SliderAttachment;using ComboAttachment=juce::AudioProcessorValueTreeState::ComboBoxAttachment;using ButtonAttachment=juce::AudioProcessorValueTreeState::ButtonAttachment;
    struct Drawbar{juce::Slider slider;std::unique_ptr<SliderAttachment>attachment;juce::String label;juce::Rectangle<int>labelArea;};struct Knob{std::unique_ptr<juce::Slider>slider;std::unique_ptr<SliderAttachment>attachment;juce::String label;juce::Rectangle<int>labelArea;};
    void addChoice(juce::ComboBox&b,const juce::String&id,std::unique_ptr<ComboAttachment>&a,std::initializer_list<const char*>items){juce::StringArray list;for(auto*i:items)list.add(i);b.addItemList(list,1);b.setColour(juce::ComboBox::backgroundColourId,juce::Colour(0xff171410));b.setColour(juce::ComboBox::textColourId,juce::Colour(0xffE4D7B4));b.setColour(juce::ComboBox::outlineColourId,juce::Colour(0xff76634D));addAndMakeVisible(b);a=std::make_unique<ComboAttachment>(state,id,b);}
    void addToggle(juce::ToggleButton&b,const juce::String&t,const juce::String&id){b.setButtonText(t);b.setColour(juce::ToggleButton::textColourId,juce::Colour(0xffB9A98B));addAndMakeVisible(b);toggleAttachment=std::make_unique<ButtonAttachment>(state,id,b);}
    void addKnobs(std::initializer_list<std::pair<const char*,const char*>>items,juce::LookAndFeel&look){for(auto&i:items){Knob k;k.label=i.second;k.slider=std::make_unique<juce::Slider>(juce::Slider::RotaryHorizontalVerticalDrag,juce::Slider::TextBoxBelow);k.slider->setLookAndFeel(&look);k.slider->setTextBoxStyle(juce::Slider::TextBoxBelow,false,62,14);k.slider->setColour(juce::Slider::textBoxTextColourId,juce::Colour(0xffB9A98B));k.slider->setColour(juce::Slider::textBoxOutlineColourId,juce::Colours::transparentBlack);addAndMakeVisible(*k.slider);k.attachment=std::make_unique<SliderAttachment>(state,i.first,*k.slider);showUnits(i.first,*k.slider);knobs.emplace(i.first,std::move(k));}}
    // What each read-out's number is, as the processor uses it. Called once
    // the attachment exists, since that installs the plain number.
    static void showUnits(const juce::String&id,juce::Slider&slider)
    {
        if(id=="output")pui::showUnit(slider," dB");
        else if(id=="tone")pui::showAsFrequency(slider);
        else if(id=="leakage")
        {
            // Runs 0 to 15%, so it keeps a decimal.
            slider.textFromValueFunction=[](double value){return juce::String(value*100.0,1)+"%";};
            slider.valueFromTextFunction=[](const juce::String&text){return text.retainCharacters("-0123456789.").getDoubleValue()/100.0;};
            slider.updateText();
        }
        else pui::showAsPercent(slider);
    }
    // Fades the controls the sound is not using right now.
    void updateActive()
    {
        auto value=[this](const char*id){return state.getRawParameterValue(id)->load();};
        // The three percussion switches shape a voice whose level is Percussion.
        const bool percussionOn=value("percussion")>0.0005f;
        pui::setActive(percHarm,percussionOn);pui::setActive(percDecay,percussionOn);pui::setActive(percVolume,percussionOn);
        // With Rotary Mix at zero the cabinet is not heard, and it is the only
        // thing that makes the two sides differ, so Width has nothing to widen.
        const bool cabinetHeard=value("rotaryMix")>0.0005f;
        pui::setActive(rotary,cabinetHeard);pui::setActive(*knobs["width"].slider,cabinetHeard);
    }
    // A row of knobs, each its name, its dial right under it and its read-out
    // right under the dial, kept together and centred in the cell.
    void layoutRow(juce::Rectangle<int>a,std::initializer_list<const char*>ids,int largestDial){int w=a.getWidth()/(int)ids.size();for(auto*id:ids){auto cell=a.removeFromLeft(w);const int dial=juce::jlimit(pui::knobgrid::dial,largestDial,juce::jmin(w-12,cell.getHeight()-13-16-pui::knobgrid::rowGap));auto stack=cell.withSizeKeepingCentre(w,13+dial+16);auto&k=knobs[id];k.labelArea=stack.removeFromTop(13);k.slider->setBounds(stack.reduced(3,0));}}
    // The drawbar scale, 0 (in, silent) to 8 (full), level with the drawbars'
    // own travel, with faint rules across at each step.
    void paintDrawbarScale(juce::Graphics&g)
    {
        const auto&first=drawbars[0].slider;const auto&last=drawbars[8].slider;
        g.setFont(juce::FontOptions(10.0f).withStyle("Bold"));
        for(int step=0;step<=8;++step)
        {
            const float y=(float)first.getY()+(float)first.getPositionOfValue(step/8.0);
            g.setColour(juce::Colour(0xffE4D7B4).withAlpha(step%4==0?0.10f:0.05f));
            g.drawHorizontalLine((int)y,(float)drawbarScale.getRight()-4.0f,(float)last.getRight());
            g.setColour(juce::Colour(0xff8E7F67));
            g.drawText(juce::String(step),drawbarScale.getX(),(int)y-6,drawbarScale.getWidth()-8,12,juce::Justification::centredRight);
        }
    }
    void card(juce::Graphics&g,juce::Rectangle<int>b,const juce::String&t,juce::Colour c){g.setColour(juce::Colour(0xff211B16));g.fillRoundedRectangle(b.toFloat(),7);g.setColour(juce::Colour(0xff5B4937));g.drawRoundedRectangle(b.toFloat(),7,1);g.setColour(c);g.fillRoundedRectangle(juce::Rectangle<float>((float)b.getX(),(float)b.getY(),(float)b.getWidth(),3),2);g.setFont(juce::FontOptions(10).withStyle("Bold"));g.drawText(t,b.getX()+10,b.getY()+7,b.getWidth()-20,12,juce::Justification::centredLeft);}
    // The cabinet's two rotors, turning as the processor turns them. The horn
    // carries the treble and the drum the bass (they cross over at 760 Hz), and
    // each makes the side it points at louder, so the pictures point there.
    void paintRotors(juce::Graphics&g)
    {
        static const juce::Colour hornColour(0xffE4A84B),drumColour(0xff77B58B),ink(0xffB9A98B);
        const auto r=rotorArea.toFloat();
        g.setColour(juce::Colour(0xff0B0D0B));g.fillRoundedRectangle(r,9);
        auto inner=rotorArea.reduced(8,6);
        const auto header=inner.removeFromTop(14);
        auto labels=inner.removeFromBottom(16);
        const bool heard=state.getRawParameterValue("rotaryMix")->load()>0.0005f;
        const float strength=heard?1.0f:0.35f;
        g.setFont(juce::FontOptions(10.0f));g.setColour(ink.withAlpha(0.85f));
        g.drawText(heard?"Each rotor points at the side it is making louder":"Rotary Mix is 0%: the cabinet is not heard",header,juce::Justification::centred);

        const float radius=juce::jmin(60.0f,(float)inner.getHeight()*0.5f-4.0f);
        const float centreY=(float)inner.getCentreY();
        const float turns[2]{organ.uiHornTurn.load(std::memory_order_relaxed),organ.uiDrumTurn.load(std::memory_order_relaxed)};
        const float speeds[2]{organ.uiHornHz.load(),organ.uiDrumHz.load()};
        g.saveState();g.reduceClipRegion(rotorArea);
        for(int i=0;i<2;++i)
        {
            const juce::Point<float> c(r.getX()+r.getWidth()*(i?0.72f:0.28f),centreY);
            const auto colour=(i?drumColour:hornColour).withMultipliedAlpha(strength);
            g.setColour(juce::Colour(0xff2A2822));g.fillEllipse(c.x-radius,c.y-radius,radius*2,radius*2);
            g.setColour(juce::Colour(0xff4B463B));g.drawEllipse(c.x-radius,c.y-radius,radius*2,radius*2,1.5f);
            // The same angles the cabinet uses: a quarter turn on is hard left.
            const float angle=turns[i]*juce::MathConstants<float>::twoPi+(i?0.7f:0.0f)+juce::MathConstants<float>::halfPi;
            juce::Path shape;
            if(i==0)
            {
                // The treble horn: one flared mouth, and the stub that balances it.
                juce::Path stub;stub.addRoundedRectangle(-radius*0.42f,-4.0f,radius*0.42f,8.0f,3.0f);
                g.setColour(colour.withMultipliedAlpha(0.45f));
                g.fillPath(stub,juce::AffineTransform::rotation(angle).translated(c.x,c.y));
                shape.startNewSubPath(0.0f,-5.0f);shape.lineTo(radius*0.9f,-18.0f);shape.lineTo(radius*0.9f,18.0f);shape.lineTo(0.0f,5.0f);shape.closeSubPath();
                g.setColour(colour);
                g.fillPath(shape,juce::AffineTransform::rotation(angle).translated(c.x,c.y));
            }
            else
            {
                // The bass drum: one opening in its side. It turns the other way.
                shape.addPieSegment(-radius*0.9f,-radius*0.9f,radius*1.8f,radius*1.8f,juce::MathConstants<float>::halfPi-0.6f,juce::MathConstants<float>::halfPi+0.6f,0.25f);
                g.setColour(colour);
                g.fillPath(shape,juce::AffineTransform::rotation(-angle).translated(c.x,c.y));
            }
            g.setColour(juce::Colour(0xffE4D7B4).withMultipliedAlpha(strength));g.fillEllipse(c.x-7,c.y-7,14,14);
            g.setFont(juce::FontOptions(10.0f).withStyle("Bold"));g.setColour(ink.withAlpha(0.7f));
            g.drawText("L",(int)(c.x-radius)-18,(int)c.y-7,14,14,juce::Justification::centredRight);
            g.drawText("R",(int)(c.x+radius)+4,(int)c.y-7,14,14,juce::Justification::centredLeft);
            g.setColour(colour.withAlpha(heard?1.0f:0.6f));
            g.drawText(juce::String(i?"DRUM (bass)  ":"HORN (treble)  ")+juce::String(speeds[i],2)+" turns/s",
                       i?labels.withTrimmedLeft(labels.getWidth()/2):labels.withTrimmedRight(labels.getWidth()/2),juce::Justification::centred);
        }
        g.restoreState();
    }
    // The sound coming out: the last few hundredths of a second of the left
    // output, newest on the right. The top and bottom edges are -6 dB.
    void paintScope(juce::Graphics&g)
    {
        static const juce::Colour trace(0xff77B58B),ink(0xffB9A98B),grid(0xff2C2A22);
        g.setColour(juce::Colour(0xff0B0D0B));g.fillRoundedRectangle(scopeArea.toFloat(),7);
        auto inner=scopeArea.reduced(8,5);
        auto header=inner.removeFromTop(14);inner.removeFromTop(3);
        auto scale=inner.removeFromLeft(38);
        const auto plot=inner.toFloat();
        pui::legendKey(g,header,trace,"Output, left channel");
        const int keys=organ.uiActiveVoices.load();
        g.setColour(ink);g.setFont(juce::FontOptions(10.0f));
        g.drawText(juce::String(keys)+(keys==1?" key sounding":" keys sounding")+"    10 ms per division",header,juce::Justification::centredRight);

        static constexpr float edgeGain=0.5f;
        const auto yOf=[&plot](float sample){return plot.getCentreY()-sample/edgeGain*plot.getHeight()*0.5f;};
        const double sampleRate=organ.getSampleRate()>0.0?organ.getSampleRate():48000.0;
        const float spanMs=(float)(OrganProcessor::scopeSize*OrganProcessor::scopeDecimation*1000.0/sampleRate);
        g.setColour(grid);
        for(float ms=10.0f;ms<spanMs;ms+=10.0f)g.drawVerticalLine((int)(plot.getRight()-ms/spanMs*plot.getWidth()),plot.getY(),plot.getBottom());
        g.setColour(grid.brighter(0.25f));g.drawHorizontalLine((int)yOf(0.0f),plot.getX(),plot.getRight());g.drawRect(plot,1.0f);
        g.setColour(ink.withAlpha(0.85f));
        g.drawText("-6 dB",scale.getX(),(int)plot.getY(),scale.getWidth()-5,12,juce::Justification::centredRight);
        g.drawText("-6 dB",scale.getX(),(int)plot.getBottom()-12,scale.getWidth()-5,12,juce::Justification::centredRight);

        juce::Path p;const int write=organ.uiScopeWrite.load();
        for(int i=0;i<OrganProcessor::scopeSize;++i)
        {
            const int n=(write+i)%OrganProcessor::scopeSize;
            const float x=plot.getX()+plot.getWidth()*(float)i/(float)(OrganProcessor::scopeSize-1);
            const float y=yOf(juce::jlimit(-1.0f,1.0f,organ.uiScope[(size_t)n].load()));
            if(i)p.lineTo(x,y);else p.startNewSubPath(x,y);
        }
        g.saveState();g.reduceClipRegion(inner.reduced(1));
        g.setColour(trace);g.strokePath(p,juce::PathStrokeType(1.7f));
        g.restoreState();
    }
    OrganProcessor&organ; juce::TooltipWindow tooltipWindow { this, 600 };juce::AudioProcessorValueTreeState&state;pui::ArcKnobLNF base,amber,cream,green;std::array<Drawbar,9>drawbars;std::map<juce::String,Knob>knobs;juce::ComboBox scanner,rotary,percHarm,percDecay,percVolume;std::unique_ptr<ComboAttachment>scannerAttachment,rotaryAttachment,percHarmAttachment,percDecayAttachment,percVolumeAttachment;juce::ToggleButton foldback;std::unique_ptr<ButtonAttachment>toggleAttachment;juce::Rectangle<int>drawbarCard,scannerCard,rotaryCard,masterCard,rotorArea,scopeArea,drawbarScale,scannerCaption,percHarmCaption,percDecayCaption,percVolumeCaption,rotaryCaption;
};
}
