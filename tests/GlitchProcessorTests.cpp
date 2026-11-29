#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "effects/glitch/Glitch.h"
#include "effects/glitch/GlitchEditor.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <cmath>
#include <vector>

using namespace dishsoap;
using Catch::Approx;

namespace
{
    constexpr double rate = 48000.0;
    constexpr int stepSamples = 6000;           // a sixteenth at 120 bpm

    struct Transport final : juce::AudioPlayHead
    {
        double ppq = 0.0, bpm = 120.0;
        bool playing = true;
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo position;
            position.setPpqPosition (ppq);
            position.setBpm (bpm);
            position.setIsPlaying (playing);
            return position;
        }
    };

    float signal (int n)
    {
        return 0.35f * std::sin ((float) n * 0.013f) + 0.25f * std::sin ((float) n * 0.00071f + 1.0f);
    }

    void set (GlitchProcessor& p, const juce::String& id, float value)
    {
        auto* parameter = p.apvts.getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    struct Render { std::vector<float> in, out; };

    // Plays `steps` sixteenths through the plug-in from the top of the song.
    Render render (GlitchProcessor& p, int steps, int block = 480, int heldLane = -1, int heldStep = -1)
    {
        Transport transport;
        p.setPlayHead (&transport);
        p.prepareToPlay (rate, block);
        Render result;
        juce::MidiBuffer midi;
        for (int offset = 0; offset < steps * stepSamples; offset += block)
        {
            transport.ppq = (double) offset / rate * 2.0;      // 120 bpm: two beats a second
            if (heldLane >= 0)
                p.setHeld (heldLane, offset / stepSamples == heldStep);
            juce::AudioBuffer<float> audio (2, block);
            for (int i = 0; i < block; ++i)
            {
                audio.setSample (0, i, signal (offset + i));
                audio.setSample (1, i, -signal (offset + i));
                result.in.push_back (signal (offset + i));
            }
            p.processBlock (audio, midi);
            for (int i = 0; i < block; ++i)
            {
                REQUIRE (std::isfinite (audio.getSample (0, i)));
                REQUIRE (std::isfinite (audio.getSample (1, i)));
                result.out.push_back (audio.getSample (0, i));
            }
        }
        p.setPlayHead (nullptr);
        return result;
    }

    // How much a step's output differs from its input, on average.
    double changeInStep (const Render& r, int step)
    {
        double sum = 0.0;
        for (int i = step * stepSamples; i < (step + 1) * stepSamples; ++i)
            sum += std::abs (r.out[(size_t) i] - r.in[(size_t) i]);
        return sum / (double) stepSamples;
    }

    std::unique_ptr<juce::XmlElement> oldState (std::initializer_list<std::pair<const char*, double>> values)
    {
        auto xml = std::make_unique<juce::XmlElement> ("PARAMS");
        for (const auto& [id, value] : values)
        {
            auto* child = xml->createNewChildElement ("PARAM");
            child->setAttribute ("id", id);
            child->setAttribute ("value", value);
        }
        return xml;
    }

    double valueOf (const juce::XmlElement& xml, const juce::String& id);
    int wholeValueOf (const juce::XmlElement& xml, const juce::String& id)
    {
        return (int) std::lround (valueOf (xml, id));
    }

    double valueOf (const juce::XmlElement& xml, const juce::String& id)
    {
        for (const auto* child : xml.getChildIterator())
            if (child->getStringAttribute ("id") == id)
                return child->getDoubleAttribute ("value");
        FAIL ("missing " << id);
        return 0.0;
    }
}

TEST_CASE ("Glitch: a new one glitches straight away, on the steps its starter pattern shows", "[glitch]")
{
    GlitchProcessor p;
    // Stutter on 7 and 8, reverse on 12, gate on 15 and 16 (counted from 1).
    CHECK (GlitchProcessor::stepsToText (p.laneSteps (dsp::glitch::stutter)) == "------xx--------");
    CHECK (GlitchProcessor::stepsToText (p.laneSteps (dsp::glitch::reverse)) == "-----------x----");
    CHECK (GlitchProcessor::stepsToText (p.laneSteps (dsp::glitch::gate))    == "--------------xx");

    const auto r = render (p, 32);
    for (const int step : { 6, 7, 11, 14, 15, 22, 23, 27, 30, 31 })
    {
        INFO ("step " << step + 1);
        CHECK (changeInStep (r, step) > 0.002);
    }
    for (const int step : { 0, 1, 2, 3, 4, 5, 9, 10, 13, 17, 18, 19, 20, 25 })
    {
        INFO ("step " << step + 1);
        CHECK (changeInStep (r, step) < 1.0e-6);       // the live sound, untouched
    }

    SECTION ("the same song gives the same result every time, whatever the block size")
    {
        GlitchProcessor other;
        const auto again = render (other, 32, 96);
        REQUIRE (again.out.size() == r.out.size());
        double worst = 0.0;
        for (size_t i = 0; i < r.out.size(); ++i)
            worst = std::max (worst, (double) std::abs (again.out[i] - r.out[i]));
        CHECK (worst < 1.0e-4);
    }

    SECTION ("Mix at zero is the dry sound")
    {
        GlitchProcessor dry;
        set (dry, "mix", 0.0f);
        const auto d = render (dry, 16);
        for (int step = 0; step < 16; ++step)
            CHECK (changeInStep (d, step) < 1.0e-6);
    }
}

TEST_CASE ("Glitch: a lane's steps read and write as text", "[glitch]")
{
    CHECK (GlitchProcessor::stepsToText (0) == "----------------");
    CHECK (GlitchProcessor::stepsToText (0b1001) == "x--x------------");
    CHECK (GlitchProcessor::textToSteps ("x--x------------") == 0b1001);
    CHECK (GlitchProcessor::textToSteps ("x--- x--- x--- x---") == 0x1111);
    CHECK (GlitchProcessor::textToSteps ("X.#.") == 0b0101);
    CHECK (GlitchProcessor::textToSteps ("4369") == 4369);
    CHECK (GlitchProcessor::textToSteps ("") == 0);

    GlitchProcessor p;
    auto* steps = p.apvts.getParameter ("crushSteps");
    REQUIRE (steps != nullptr);
    steps->setValueNotifyingHost (steps->getValueForText ("x---x---x---x---"));
    CHECK (p.laneSteps (dsp::glitch::crush) == 0x1111);
    CHECK (steps->getCurrentValueAsText() == "x---x---x---x---");
    for (const int mask : { 0, 1, 0x8000, 0xffff, 0x5a5a, 12345 })
    {
        p.setLaneSteps (dsp::glitch::freeze, mask);
        CHECK (p.laneSteps (dsp::glitch::freeze) == mask);     // survives the 0-1 round trip
    }
    p.setStep (dsp::glitch::shuffle, 3, true);
    CHECK (p.stepIsOn (dsp::glitch::shuffle, 3));
    p.setStep (dsp::glitch::shuffle, 3, false);
    CHECK_FALSE (p.stepIsOn (dsp::glitch::shuffle, 3));
}

TEST_CASE ("Glitch: every program loads, is valid, and does something within four bars", "[glitch]")
{
    GlitchProcessor p;
    REQUIRE (p.validateFactoryProgramValues().wasOk());
    REQUIRE (p.getNumPrograms() >= 19);
    CHECK (p.getProgramName (0) == "Starter");
    CHECK (p.getProgramName (1) == "Empty");
    int vinylStop = -1;
    for (int program = 0; program < p.getNumPrograms(); ++program)
    {
        INFO (p.getProgramName (program));
        if (p.getProgramName (program) == "Vinyl Stop") vinylStop = program;
        p.setCurrentProgram (program);
        const auto r = render (p, 64);
        double changed = 0.0;
        for (int step = 0; step < 64; ++step)
            changed += changeInStep (r, step);
        if (p.getProgramName (program) == "Empty")
            CHECK (changed < 1.0e-6);       // the blank grid passes the sound through
        else
            CHECK (changed > 0.01);
    }

    // A program starts from an empty pattern, not from the starter one.
    REQUIRE (vinylStop >= 0);
    p.setCurrentProgram (vinylStop);    // only the tape lane
    CHECK (p.laneSteps (dsp::glitch::stutter) == 0);
    CHECK (GlitchProcessor::stepsToText (p.laneSteps (dsp::glitch::tapeStop)) == "------------xxxx");
}

TEST_CASE ("Glitch: a session saved by the first Glitch is translated", "[glitch]")
{
    SECTION ("the step matrix becomes lanes")
    {
        const auto old = oldState ({ { "matrix", 1 }, { "matrixRate", 2 }, { "matrixLength", 1 },
                                     { "matrixStep01", 1 }, { "matrixStep03", 2 }, { "matrixStep04", 6 },
                                     { "matrixStep06", 4 }, { "matrixStep08", 5 }, { "matrixStep05", 3 },
                                     { "density", 0.4 }, { "mix", 0.9 }, { "output", -3.0 } });
        REQUIRE (GlitchProcessor::isLegacyState (*old));
        const auto now = GlitchProcessor::upgradeLegacyState (*old);
        REQUIRE (now != nullptr);
        CHECK (wholeValueOf (*now, "playMode") == 0);
        CHECK (wholeValueOf (*now, "stepRate") == 3);        // 1/32
        CHECK (wholeValueOf (*now, "length") == 8);
        CHECK (wholeValueOf (*now, "stutterSteps") == 1);
        CHECK (wholeValueOf (*now, "reverseSteps") == 4);
        CHECK (wholeValueOf (*now, "chaosSteps") == 8);
        CHECK (wholeValueOf (*now, "scatterSteps") == 16);
        CHECK (wholeValueOf (*now, "tapeSteps") == 32);
        CHECK (wholeValueOf (*now, "gateSteps") == 128);
        CHECK (wholeValueOf (*now, "crushSteps") == 0);
        CHECK (valueOf (*now, "mix") == Approx (0.9));
        CHECK (valueOf (*now, "output") == Approx (-3.0));

        // Through the plug-in's own loading, as a host does it.
        juce::MemoryBlock saved;
        juce::AudioProcessor::copyXmlToBinary (*old, saved);
        GlitchProcessor p;
        p.setStateInformation (saved.getData(), (int) saved.getSize());
        CHECK (p.patternLength() == 8);
        CHECK_FALSE (p.rollsItsPattern());
        CHECK (GlitchProcessor::stepsToText (p.laneSteps (dsp::glitch::stutter)) == "x---------------");
        CHECK (GlitchProcessor::stepsToText (p.laneSteps (dsp::glitch::gate)) == "-------x--------");
        CHECK (p.laneSteps (dsp::glitch::freeze) == 0);
    }

    SECTION ("random edits become Random, with the mode's effect as the one picked")
    {
        const auto old = oldState ({ { "mode", 2 }, { "density", 0.5 }, { "division", 2 }, { "sync", 1 },
                                     { "matrix", 0 }, { "mix", 0.75 } });
        REQUIRE (GlitchProcessor::isLegacyState (*old));
        const auto now = GlitchProcessor::upgradeLegacyState (*old);
        CHECK (wholeValueOf (*now, "playMode") == 1);
        CHECK (wholeValueOf (*now, "stepRate") == 1);        // 1/8
        CHECK (valueOf (*now, "amount") == Approx (0.6));
        CHECK (wholeValueOf (*now, "reverseChance") == 1);
        CHECK (wholeValueOf (*now, "stutterChance") == 0);
        CHECK (wholeValueOf (*now, "stutterSteps") == 0);    // not the starter pattern
    }

    SECTION ("a session from this Glitch is left alone and round-trips")
    {
        GlitchProcessor p;
        p.setCurrentProgram (10);
        set (p, "pitchSemis", -7.0f);
        p.setLaneSteps (dsp::glitch::freeze, 0x0f0f);
        juce::MemoryBlock saved;
        p.getStateInformation (saved);
        const auto xml = juce::AudioProcessor::getXmlFromBinary (saved.getData(), (int) saved.getSize());
        REQUIRE (xml != nullptr);
        CHECK_FALSE (GlitchProcessor::isLegacyState (*xml));

        GlitchProcessor other;
        other.setStateInformation (saved.getData(), (int) saved.getSize());
        for (int lane = 0; lane < GlitchProcessor::numLanes; ++lane)
            CHECK (other.laneSteps (lane) == p.laneSteps (lane));
        CHECK (other.settingsNow().pitchSemitones == Approx (-7.0f));
    }
}

TEST_CASE ("Glitch: the pad plays an effect while it is held and never sticks", "[glitch]")
{
    GlitchProcessor p;
    for (int lane = 0; lane < GlitchProcessor::numLanes; ++lane)
        p.setLaneSteps (lane, 0);
    const auto r = render (p, 12, 480, dsp::glitch::gate, 4);
    for (int step = 0; step < 4; ++step)
        CHECK (changeInStep (r, step) < 1.0e-6);
    CHECK (changeInStep (r, 4) > 0.01);
    for (int step = 6; step < 12; ++step)
        CHECK (changeInStep (r, step) < 1.0e-6);
    CHECK_FALSE (p.isHeld (dsp::glitch::gate));

    // A held pad is not part of what gets saved.
    p.setHeld (dsp::glitch::freeze, true);
    juce::MemoryBlock saved;
    p.getStateInformation (saved);
    GlitchProcessor other;
    other.setStateInformation (saved.getData(), (int) saved.getSize());
    CHECK (other.settingsNow().held == 0u);
}

TEST_CASE ("Glitch editor: every step and control is full size, and each effect shows its own controls", "[glitch][touch]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    GlitchProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> owned (p.createEditor());
    auto* editor = dynamic_cast<GlitchEditor*> (owned.get());
    REQUIRE (editor != nullptr);

    // The grid is drawn and hit-tested by the editor: check its cells here.
    for (int lane = 0; lane < GlitchProcessor::numLanes; ++lane)
        for (int step = 0; step < GlitchProcessor::maxSteps; ++step)
        {
            const auto cell = editor->cellBounds (lane, step);
            REQUIRE (cell.getWidth() >= 36);
            REQUIRE (cell.getHeight() >= 36);
            REQUIRE (editor->getLocalBounds().contains (cell));
        }

    // Buttons and drop-downs are 36 px or more; dials have 44 px of room.
    int buttons = 0, dials = 0;
    const std::function<void (juce::Component&)> walk = [&] (juce::Component& parent)
    {
        for (auto* child : parent.getChildren())
        {
            if (! child->isVisible()) continue;
            if (dynamic_cast<juce::Button*> (child) != nullptr || dynamic_cast<juce::ComboBox*> (child) != nullptr)
            {
                INFO (child->getName() << " " << child->getBounds().toString());
                CHECK (child->getHeight() >= 36);
                CHECK (child->getWidth() >= 36);
                ++buttons;
            }
            else if (auto* slider = dynamic_cast<juce::Slider*> (child))
            {
                INFO (slider->getTitle() << " " << slider->getBounds().toString());
                CHECK (slider->getHeight() >= 44 + 16);
                CHECK (slider->getWidth() >= 44);
                ++dials;
            }
        }
    };
    walk (*editor);
    CHECK (buttons >= 5 + 2 + GlitchProcessor::numLanes);     // toolbar, drop-downs, lanes
    CHECK (editor->pad().getHeight() >= 44);

    // Picking a lane shows that effect's controls and only those.
    const auto titles = [&]
    {
        juce::StringArray names;
        for (auto* child : editor->getChildren())
            if (auto* slider = dynamic_cast<juce::Slider*> (child))
                if (slider->isVisible())
                    names.add (slider->getTitle());
        return names;
    };
    editor->laneButton (dsp::glitch::tapeStop).triggerClick();
    editor->selectLane (dsp::glitch::tapeStop);
    CHECK (editor->selectedLane() == dsp::glitch::tapeStop);
    auto shown = titles();
    CHECK (shown.contains ("Tape Stop Stop time"));
    CHECK (shown.contains ("Tape Stop Spin back"));
    CHECK (shown.contains ("Tape Stop Chance"));
    CHECK_FALSE (shown.contains ("Stutter Repeats"));
    CHECK (shown.contains ("Mix"));
    CHECK (shown.size() == 3 + 3);

    editor->selectLane (dsp::glitch::stutter);
    shown = titles();
    CHECK (shown.contains ("Stutter Repeats"));
    CHECK (shown.contains ("Stutter Pitch slide"));
    CHECK_FALSE (shown.contains ("Tape Stop Stop time"));
    CHECK (shown.size() == 4 + 3);

    // The keyboard reaches every step: move, then Space turns it on.
    auto& grid = editor->stepGrid();
    p.setLaneSteps (dsp::glitch::reverse, 0);
    grid.keyPressed (juce::KeyPress (juce::KeyPress::downKey));
    grid.keyPressed (juce::KeyPress (juce::KeyPress::rightKey));
    grid.keyPressed (juce::KeyPress (juce::KeyPress::rightKey));
    grid.keyPressed (juce::KeyPress (juce::KeyPress::spaceKey));
    CHECK (GlitchProcessor::stepsToText (p.laneSteps (dsp::glitch::reverse)) == "--x-------------");
    CHECK (editor->selectedLane() == dsp::glitch::reverse);
    grid.keyPressed (juce::KeyPress (juce::KeyPress::deleteKey));
    CHECK (p.laneSteps (dsp::glitch::reverse) == 0);

    // Closing the editor lets go of a held pad.
    p.setHeld (dsp::glitch::crush, true);
    owned.reset();
    CHECK (p.settingsNow().held == 0u);
}
