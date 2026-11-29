#pragma once
#include "Rotary.h"
#include "core/PluginUI.h"
#include <cmath>
#include <map>

namespace dishsoap
{
class RotaryEditor final:public juce::AudioProcessorEditor,private juce::Timer
{
public:
    explicit RotaryEditor(RotaryProcessor&p):juce::AudioProcessorEditor(p),proc(p),state(p.getState())
    {
        lnfGold.arc=juce::Colour(0xffFFD166);lnfCyan.arc=juce::Colour(0xff55E6E0);lnfCoral.arc=juce::Colour(0xffFF7B72);lnfWood.arc=juce::Colour(0xffD99A62);setLookAndFeel(&lnf);
        setTitle("Dish Soap Rotary physical rotating speaker cabinet");setDescription("Independent horn and drum inertia, cabinet drive, Doppler shift, microphone geometry, room and brake behavior.");
        addKnob("speed","SPEED TRIM",&lnfGold);addKnob("inertia","INERTIA",&lnfGold);addKnob("crossover","CROSSOVER",&lnfGold);
        addKnob("hornLevel","HORN LEVEL",&lnfCyan);addKnob("drumLevel","DRUM LEVEL",&lnfWood);addKnob("drive","CABINET DRIVE",&lnfCoral);
        addKnob("doppler","DOPPLER",&lnfCyan);addKnob("distance","MICROPHONE DISTANCE",&lnfCyan);addKnob("angle","MICROPHONE ANGLE",&lnfCyan);addKnob("stereo","STEREO WIDTH",&lnfCyan);addKnob("room","CABINET ROOM",&lnfWood);addKnob("mix","MIX",&lnfCyan);addKnob("output","OUTPUT",&lnfCyan);
        applyUnits();
        modeBox.addItemList({"BRAKE","CHORALE","TREMOLO"},1);modeBox.setColour(juce::ComboBox::backgroundColourId,juce::Colour(0xff141A24));modeBox.setColour(juce::ComboBox::textColourId,pui::text);modeBox.setColour(juce::ComboBox::outlineColourId,juce::Colour(0xff536079));addAndMakeVisible(modeBox);modeAttachment=std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(state,"mode",modeBox);setSize(1120,720);refreshActive();startTimerHz(30);
    }
    ~RotaryEditor()override{stopTimer();setLookAndFeel(nullptr);for(auto&[id,k]:knobs){juce::ignoreUnused(id);k.slider->setLookAndFeel(nullptr);}}
    void timerCallback()override{refreshActive();repaint(cabinetArea);repaint(meterArea);}
    void paint(juce::Graphics&g)override
    {
        pui::background(g,getLocalBounds().toFloat());g.setColour(juce::Colour(0xffD99A62));g.fillEllipse(16,12,13,13);g.setColour(juce::Colour(0xffFFD166));g.fillEllipse(20,16,5,5);g.setColour(pui::text);g.setFont(juce::FontOptions(17).withStyle("Bold"));g.drawText("Rotary",38,0,250,38,juce::Justification::centredLeft);g.setColour(pui::faint);g.setFont(juce::FontOptions(10));g.drawText("DISH SOAP  |  ROTATING CABINET LAB",0,0,getWidth()-16,38,juce::Justification::centredRight);
        pui::card(g,motorCard.toFloat());pui::card(g,cabinetCard.toFloat());pui::card(g,micCard.toFloat());pui::card(g,outputCard.toFloat());heading(g,motorCard,"ROTOR SPEED & CROSSOVER",juce::Colour(0xffFFD166));heading(g,cabinetCard,"HORN & DRUM ROTORS",juce::Colour(0xffD99A62));heading(g,micCard,"MICROPHONES & CABINET",juce::Colour(0xff55E6E0));heading(g,outputCard,"LEVELS & OUTPUT",juce::Colour(0xff55E6E0));g.setColour(pui::dim);g.setFont(juce::FontOptions(10).withStyle("Bold"));g.drawText("ROTOR MODE",modeLabel,juce::Justification::centredLeft);for(auto&[id,k]:knobs){juce::ignoreUnused(id);g.drawText(k.label,k.labelArea,juce::Justification::centred);}paintCabinet(g,cabinetArea);paintMeters(g,meterArea);
    }
    void resized()override
    {
        auto body=getLocalBounds();body.removeFromTop(38);body.reduce(12,10);auto upper=body.removeFromTop(510);body.removeFromTop(10);outputCard=body;motorCard=upper.removeFromLeft(250);upper.removeFromLeft(10);micCard=upper.removeFromRight(312);upper.removeFromRight(10);cabinetCard=upper;
        auto motor=motorCard.reduced(11).withTrimmedTop(24);modeLabel=motor.removeFromTop(13);modeBox.setBounds(motor.removeFromTop(36));motor.removeFromTop(7);auto motorTop=motor.removeFromTop(motor.getHeight()/2);layoutGrid(motorTop,{"speed","inertia"},2,104);placeKnob("crossover",motor,104);cabinetArea=cabinetCard.reduced(12).withTrimmedTop(24);layoutGrid(micCard.reduced(10).withTrimmedTop(23),{"hornLevel","drumLevel","drive","doppler","distance","angle","stereo","room"},2,76);auto out=outputCard.reduced(12).withTrimmedTop(23);meterArea=out.removeFromLeft(out.getWidth()-246);out.removeFromLeft(8);layoutRow(out,{"mix","output"},64);
    }
private:
    // Read-outs say what their number is. Called once the knobs (and so their attachments) exist.
    // Mic Distance is left as a bare number: the processor uses it as a scale, not a length.
    void applyUnits()
    {
        pui::showUnit (*knobs["speed"].slider, "x");
        for (const auto* id : { "inertia", "drive", "doppler", "stereo", "room", "mix" })
            pui::showAsPercent (*knobs[id].slider);
        pui::showAsFrequency (*knobs["crossover"].slider);
        for (const auto* id : { "hornLevel", "drumLevel", "output" })
            pui::showUnit (*knobs[id].slider, " dB");
        pui::showUnit (*knobs["angle"].slider, juce::String::fromUTF8 ("\xc2\xb0"));
        knobs["speed"].slider->setTooltip ("SPEED TRIM: makes both rotors turn faster or slower. "
                                           "It applies in Chorale and Tremolo; in Brake the rotors stop.");
        knobs["angle"].slider->setTooltip ("MICROPHONE ANGLE: the angle between the two microphones. "
                                           "It applies when Stereo Width is above zero.");
    }
    // Fades the dials the processor is ignoring right now.
    void refreshActive()
    {
        const bool turning = juce::roundToInt (state.getRawParameterValue ("mode")->load()) != 0;
        const bool wide = state.getRawParameterValue ("stereo")->load() > 0.0005f;
        pui::setActive (*knobs["speed"].slider, turning);
        pui::setActive (*knobs["angle"].slider, wide);
    }
    struct Knob{std::unique_ptr<juce::Slider>slider;std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>attachment;juce::String label;juce::Rectangle<int>labelArea;};
    void addKnob(const juce::String&id,const juce::String&label,juce::LookAndFeel*look){Knob k;k.label=label;k.slider=std::make_unique<juce::Slider>(juce::Slider::RotaryHorizontalVerticalDrag,juce::Slider::TextBoxBelow);k.slider->setLookAndFeel(look);k.slider->setTextBoxStyle(juce::Slider::TextBoxBelow,false,84,14);k.slider->setColour(juce::Slider::textBoxTextColourId,pui::dim);k.slider->setColour(juce::Slider::textBoxOutlineColourId,juce::Colours::transparentBlack);k.slider->setColour(juce::Slider::textBoxBackgroundColourId,juce::Colours::transparentBlack);k.slider->setTooltip(label);addAndMakeVisible(*k.slider);k.attachment=std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(state,id,*k.slider);knobs.emplace(id,std::move(k));}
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
    void drawRotor(juce::Graphics&g,juce::Point<float>centre,float radius,float phase,juce::Colour colour,bool horn)
    {
        g.setColour(juce::Colours::black.withAlpha(.36f));g.fillEllipse(centre.x-radius-5,centre.y-radius-2,radius*2+10,radius*2+10);g.setColour(juce::Colour(0xff242A32));g.fillEllipse(centre.x-radius,centre.y-radius,radius*2,radius*2);g.setColour(colour.withAlpha(.82f));g.drawEllipse(centre.x-radius,centre.y-radius,radius*2,radius*2,2);
        juce::Path rotor;for(int blade=0;blade<(horn?2:4);++blade){float a=phase*juce::MathConstants<float>::twoPi+(float)blade*juce::MathConstants<float>::twoPi/(horn?2.0f:4.0f);auto inner=juce::Point<float>(centre.x+std::cos(a)*8,centre.y+std::sin(a)*8);auto outer=juce::Point<float>(centre.x+std::cos(a)*radius*.72f,centre.y+std::sin(a)*radius*.72f);rotor.startNewSubPath(inner);rotor.lineTo(outer);}g.strokePath(rotor,juce::PathStrokeType(horn?9.0f:13.0f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));g.setColour(pui::bg0);g.fillEllipse(centre.x-7,centre.y-7,14,14);
    }
    void paintCabinet(juce::Graphics&g,juce::Rectangle<int>bounds)
    {
        auto d=bounds.toFloat();pui::displayPanel(g,d,14);d.reduce(7,7);g.setGradientFill({juce::Colour(0xff24170F),d.getX(),d.getY(),juce::Colour(0xff0A111A),d.getRight(),d.getBottom(),true});g.fillRoundedRectangle(d,11);auto inside=d.reduced(20,14);auto status=inside.removeFromBottom(32).toNearestInt();inside.removeFromBottom(10);auto wood=inside.reduced(14,0).withTrimmedTop(12);g.setGradientFill({juce::Colour(0xff5C3824),wood.getX(),wood.getY(),juce::Colour(0xff2E1D17),wood.getRight(),wood.getBottom(),false});g.fillRoundedRectangle(wood,10);g.setColour(juce::Colour(0xffB77945).withAlpha(.65f));g.drawRoundedRectangle(wood,10,2);
        float hp=proc.uiHornPhase.load(),dp=proc.uiDrumPhase.load();auto top=wood.withHeight(wood.getHeight()*.46f).reduced(16,12),bottom=wood.withTop(wood.getY()+wood.getHeight()*.49f).reduced(16,12);g.setColour(juce::Colour(0xff111821));g.fillRoundedRectangle(top,8);g.fillRoundedRectangle(bottom,8);drawRotor(g,top.getCentre(),juce::jmin(top.getWidth(),top.getHeight())*.34f,hp,juce::Colour(0xff55E6E0),true);drawRotor(g,bottom.getCentre(),juce::jmin(bottom.getWidth(),bottom.getHeight())*.34f,dp,juce::Colour(0xffD99A62),false);
        // The strip under the cabinet: the mode, and how fast each rotor is turning (turns a second).
        std::array<juce::String,3>modes{"BRAKE ENGAGED","CHORALE / SLOW","TREMOLO / FAST"};g.setColour(pui::bg0.withAlpha(.8f));g.fillRoundedRectangle(status.toFloat(),8);g.setColour(proc.uiMode.load()==0?juce::Colour(0xffFF7B72):juce::Colour(0xffFFD166));g.setFont(juce::FontOptions(10).withStyle("Bold"));g.drawText(modes[(size_t)juce::jlimit(0,2,proc.uiMode.load())]+"   |   HORN "+juce::String(proc.uiHornSpeed.load(),2)+" Hz   DRUM "+juce::String(proc.uiDrumSpeed.load(),2)+" Hz",status,juce::Justification::centred);
    }
    void paintMeters(juce::Graphics&g,juce::Rectangle<int>bounds){auto p=bounds.toFloat();pui::displayPanel(g,p,8);p.reduce(10,8);std::array<float,2>v{proc.uiInputLevel.load(),proc.uiOutputLevel.load()};std::array<juce::String,2>n{"INPUT","OUTPUT"};const float rowHeight=p.getHeight()*.5f; /* both meters the same height */ for(int i=0;i<2;++i){auto row=p.removeFromTop(rowHeight);g.setColour(pui::dim);g.setFont(juce::FontOptions(10).withStyle("Bold"));g.drawText(n[(size_t)i],row.removeFromLeft(108).toNearestInt(),juce::Justification::centredLeft);row.reduce(4,8);g.setColour(juce::Colour(0xff20293A));g.fillRoundedRectangle(row,3);g.setColour(i?juce::Colour(0xff55E6E0):juce::Colour(0xffD99A62));g.fillRoundedRectangle(row.withWidth(row.getWidth()*juce::jlimit(0.0f,1.0f,v[(size_t)i])),3);}}
    RotaryProcessor&proc; juce::TooltipWindow tooltipWindow { this, 600 };juce::AudioProcessorValueTreeState&state;pui::ArcKnobLNF lnf,lnfGold,lnfCyan,lnfCoral,lnfWood;std::map<juce::String,Knob>knobs;juce::ComboBox modeBox;std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>modeAttachment;juce::Rectangle<int>motorCard,cabinetCard,micCard,outputCard,cabinetArea,meterArea,modeLabel;
};
}
