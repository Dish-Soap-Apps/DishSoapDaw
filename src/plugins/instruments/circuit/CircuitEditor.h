#pragma once

#include "Circuit.h"
#include "core/PluginUI.h"

#include <array>
#include <cmath>
#include <memory>
#include <vector>

namespace dishsoap
{
    class CircuitEditor final : public juce::AudioProcessorEditor,
                                private juce::Timer
    {
    public:
        explicit CircuitEditor (CircuitProcessor& processorToUse)
            : AudioProcessorEditor (processorToUse), circuitProcessor (processorToUse),
              state (processorToUse.apvts), scope (processorToUse)
        {
            setTitle ("Dish Soap Circuit");
            setDescription ("A circuit-bent toy keyboard and modular bend playground with eight assignable Mystery knobs");
            setLookAndFeel (&look);

            setupChoice (toyVoiceBox, "toyvoice", toyVoiceAttachment, "Toy voice engine");
            setupChoice (oscillator1, "osc1", oscillator1Attachment, "Oscillator 1 waveform");
            setupChoice (oscillator2, "osc2", oscillator2Attachment, "Oscillator 2 waveform");
            toyVoiceBox.setTooltip ("Toy keyboard sound source: Classic Dual, Kitty Meow, Toy Piano, Cheap FM, Plastic Organ, Speak & Bend, or Toy Brass.");

            addKnobs (coreKnobs, {
                { "tune", "DETUNE" }, { "oscmix", "BLEND" },
                { "cutoff", "CUTOFF" }, { "resonance", "RESONANCE" },
                { "envamount", "ENVELOPE" }, { "attack", "ATTACK" },
                { "decay", "DECAY" }, { "sustain", "SUSTAIN" },
                { "release", "RELEASE" }, { "width", "WIDTH" },
                { "level", "OUTPUT" }
            }, phosphor);

            addKnobs (bendKnobs, {
                { "sag", "VOLTAGE SAG" }, { "jitter", "CLOCK JITTER" },
                { "bits", "DATA ROT" }, { "contact", "LOOSE CONTACT" },
                { "feedback", "FEEDBACK" }, { "fold", "WAVE FOLD" },
                { "clock", "CLOCK STARVE" }, { "pinbend", "PIN SHORT" },
                { "stutter", "LOOP FREEZE" }, { "speaker", "TOY SPEAKER" },
                { "lforate", "LFO RATE" }
            }, amber);

            static const juce::Colour macroColours[] {
                juce::Colour { 0xffB34B42 }, juce::Colour { 0xffC47D2F },
                juce::Colour { 0xffB8A23D }, juce::Colour { 0xff4F8A62 },
                juce::Colour { 0xff3D8682 }, juce::Colour { 0xff526E8A },
                juce::Colour { 0xff745B79 }, juce::Colour { 0xff9B5868 }
            };
            for (int index = 0; index < 8; ++index)
            {
                macroKnobs[(size_t) index] = std::make_unique<Knob> (
                    state, "macro" + juce::String (index + 1),
                    "MYSTERY " + juce::String (index + 1), macroColours[index]);
                addAndMakeVisible (*macroKnobs[(size_t) index]);
                routes[(size_t) index] = std::make_unique<RouteRow> (
                    circuitProcessor, index, macroColours[index]);
                addAndMakeVisible (*routes[(size_t) index]);
            }

            addAndMakeVisible (scope);
            touchPad = std::make_unique<BodyContactPad> (state, [this] { return latchTouch.getToggleState(); });
            addAndMakeVisible (*touchPad);
            configureActionButton (latchTouch, "LATCH",
                "Latch: holds your finger position on the Body Contact PCB pad after releasing the mouse");
            latchTouch.setClickingTogglesState (true);
            addAndMakeVisible (latchTouch);
            configureActionButton (rewire, "REWIRE",
                "Rewire: gives all eight routes below a new random source, target and amount. The knobs are left alone");
            configureActionButton (mutate, "MUTATE",
                "Mutate: moves the knobs, the Mystery knobs and some of the routes part of the way towards random settings");
            configureActionButton (undoMutation, "UNDO",
                "Undo: puts back the settings from before the last Rewire or Mutate");
            configureActionButton (shortCircuit, "SHORT CIRCUIT",
                "Short circuit: while it is lit, all six faults (Voltage Sag, Clock Jitter, Data Rot, Loose Contact, "
                "Feedback and Wave Fold) are held high, whatever their knobs say, and the routes move faster. "
                "Click again to go back to the knobs");
            shortCircuit.setColour (juce::TextButton::buttonColourId, danger.darker (0.18f));
            shortCircuit.setColour (juce::TextButton::buttonOnColourId, danger.brighter (0.22f));
            shortCircuit.setClickingTogglesState (true);
            shortAttachment = std::make_unique<ButtonAttachment> (state, "short", shortCircuit);

            rewire.onClick = [safe = juce::Component::SafePointer<CircuitEditor> (this)]
            {
                if (safe != nullptr)
                {
                    safe->circuitProcessor.randomizePatch (1.0f, true);
                    safe->refreshRoutes();
                }
            };
            mutate.onClick = [safe = juce::Component::SafePointer<CircuitEditor> (this)]
            {
                if (safe != nullptr)
                {
                    safe->circuitProcessor.randomizePatch (0.38f, false);
                    safe->refreshRoutes();
                }
            };
            undoMutation.onClick = [safe = juce::Component::SafePointer<CircuitEditor> (this)]
            {
                if (safe != nullptr && safe->circuitProcessor.restoreBeforeRandomize())
                    safe->refreshRoutes();
            };

            addAndMakeVisible (rewire);
            addAndMakeVisible (mutate);
            addAndMakeVisible (undoMutation);
            addAndMakeVisible (shortCircuit);

            coreKnobs[1]->setTooltip ("Blend: the mix of oscillator 1 and oscillator 2; left is all oscillator 1");
            coreKnobs[0]->setTooltip ("Detune: how far oscillator 2 is tuned away from oscillator 1, in cents");
            coreKnobs[4]->setTooltip ("Envelope: how far the envelope moves the cutoff on each note (below zero it closes it)");
            coreKnobs[9]->setTooltip ("Width: how far the voices spread across left and right");
            bendKnobs[0]->setTooltip ("Voltage sag: a weak, dark, drooping supply, like a dying battery");
            bendKnobs[1]->setTooltip ("Clock jitter: the pitch wavers roughly from moment to moment");
            bendKnobs[2]->setTooltip ("Data rot: crushes the sound to fewer bits, for lo-fi grit");
            bendKnobs[3]->setTooltip ("Loose contact: the sound sputters and drops out");
            bendKnobs[4]->setTooltip ("Feedback: feeds the output back in, for grit and squeal");
            bendKnobs[5]->setTooltip ("Wave fold: folds the wave over itself, for metallic overtones");
            bendKnobs[6]->setTooltip ("Clock starve: drops the master DAC sample clock for glassy metallic aliasing chimes");
            bendKnobs[7]->setTooltip ("Pin short: cross-wires 8-bit data pins with bitwise XOR against oscillator 2");
            bendKnobs[8]->setTooltip ("Loop freeze: shorts ROM address lines to lock a live repeating glitch micro-loop");
            bendKnobs[9]->setTooltip ("Toy speaker: resonant 2-inch plastic toy speaker coloration");
            bendKnobs.back()->setTooltip ("LFO rate: how fast the LFO route source moves. Applies when a route below "
                                          "has LFO as its source, a target, and an amount away from zero");
            for (int index = 0; index < 8; ++index)
                macroKnobs[(size_t) index]->setTooltip ("Mystery " + juce::String (index + 1)
                    + ": a free knob that does nothing by itself. It moves whatever target a route below sends it to; "
                      "faded while no route uses it");
            updateActive();

            setResizable (false, false);
            setSize (1180, 806);
            startTimerHz (30);
        }

        ~CircuitEditor() override
        {
            stopTimer();
            setLookAndFeel (nullptr);
        }

        void paint (juce::Graphics& graphics) override
        {
            const auto full = getLocalBounds().toFloat();
            graphics.setGradientFill ({ caseDark, full.getX(), full.getY(),
                                        caseLight, full.getRight(), full.getBottom(), false });
            graphics.fillRect (full);
            graphics.setColour (juce::Colours::black.withAlpha (0.13f));
            for (int y = 5; y < getHeight(); y += 11)
                graphics.drawHorizontalLine (y, 0.0f, (float) getWidth());

            auto headerPlate = juce::Rectangle<float> (8.0f, 7.0f, (float) getWidth() - 16.0f, 43.0f);
            graphics.setGradientFill ({ metalHi, headerPlate.getX(), headerPlate.getY(),
                                        metal, headerPlate.getX(), headerPlate.getBottom(), false });
            graphics.fillRoundedRectangle (headerPlate, 4.0f);
            graphics.setColour (edge);
            graphics.drawRoundedRectangle (headerPlate.reduced (0.5f), 4.0f, 1.0f);

            // DIP chip badge with old gold legs.
            graphics.setColour (bakelite);
            graphics.fillRoundedRectangle (17.0f, 13.0f, 34.0f, 30.0f, 4.0f);
            graphics.setColour (brass);
            for (int pin = 0; pin < 4; ++pin)
            {
                graphics.fillRect (19 + pin * 9, 10, 4, 4);
                graphics.fillRect (19 + pin * 9, 42, 4, 4);
            }
            graphics.setColour (agedPaper);
            graphics.fillEllipse (29.0f, 16.0f, 9.0f, 9.0f);
            graphics.setColour (bakelite);
            graphics.fillEllipse (31.0f, 18.0f, 5.0f, 5.0f);

            graphics.setColour (ink);
            graphics.setFont (juce::FontOptions (20.0f).withStyle ("Bold"));
            graphics.drawText ("CIRCUIT", 61, 7, 150, 28, juce::Justification::centredLeft);
            graphics.setColour (mutedInk);
            graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            graphics.drawText ("DISH SOAP LABORATORIES  /  MODEL DS-C8  /  POLYPHONIC BEND UNIT",
                               62, 29, 430, 14, juce::Justification::centredLeft);

            // The lamp brightens with the output level (the timer repaints
            // it), so it is named for what it shows.
            const auto lamp = juce::Rectangle<float> (17.0f, 17.0f).withCentre (
                { (float) lampBounds.getCentreX(), (float) lampBounds.getY() + 10.5f });
            graphics.setColour (juce::Colours::black.withAlpha (0.35f));
            graphics.fillEllipse (lamp);
            graphics.setColour (phosphor.withAlpha (0.22f + lampLevel * 0.78f));
            graphics.fillEllipse (lamp.reduced (3.0f));
            graphics.setColour (mutedInk);
            graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            graphics.drawText ("SIGNAL", lampBounds.withTrimmedTop (20), juce::Justification::centred);

            drawCard (graphics, coreBounds, "TOY VOICE, OSCILLATORS, FILTER AND ENVELOPE", darkTeal, PanelStyle::metal);
            drawCard (graphics, bendBounds, "HARDWARE CIRCUIT BENDS AND LFO", amber.darker (0.25f), PanelStyle::metal);
            drawCard (graphics, scopeBounds, "SCOPE & BODY CONTACT", phosphor, PanelStyle::monitor);
            drawCard (graphics, macroBounds, "MYSTERY KNOBS: EACH MOVES WHAT A ROUTE BELOW SENDS IT TO",
                      mutedRed, PanelStyle::metal);
            drawCard (graphics, routeBounds, "ROUTES: SOURCE  >  TARGET,  AMOUNT",
                      brass, PanelStyle::circuitBoard);

            // While Short Circuit is lit the six fault knobs no longer say
            // what is heard, so the free cell beside them says why.
            if (shortShown)
            {
                const auto note = shortNoteBounds.toFloat().reduced (4.0f);
                graphics.setColour (danger.withAlpha (0.16f));
                graphics.fillRoundedRectangle (note, 4.0f);
                graphics.setColour (danger);
                graphics.drawRoundedRectangle (note.reduced (0.5f), 4.0f, 1.0f);
                graphics.setFont (juce::FontOptions (10.5f).withStyle ("Bold"));
                graphics.drawFittedText ("Short circuit is on: all six faults are held high",
                                         note.reduced (6.0f).toNearestInt(), juce::Justification::centred, 6, 1.0f);
            }

            // Printed-circuit traces disappear behind components and reappear
            // at the edge, like an old serviceable experimenter's board.
            graphics.setColour (brass.withAlpha (0.20f));
            const auto boardArea = routeBounds.reduced (9, 24).toFloat();
            for (int y = 0; y < 5; ++y)
            {
                juce::Path path;
                const float py = boardArea.getY() + 18.0f + (float) y * 40.0f;
                path.startNewSubPath (boardArea.getX(), py);
                path.lineTo (boardArea.getX() + 20.0f, py);
                path.lineTo (boardArea.getX() + 28.0f, py + 8.0f);
                path.lineTo (boardArea.getRight(), py + 8.0f);
                graphics.strokePath (path, juce::PathStrokeType (1.0f));
            }

            // The key to the meter on each route.
            graphics.setColour (agedPaper.withAlpha (0.78f));
            graphics.setFont (juce::FontOptions (10.0f));
            graphics.drawText ("Bar on each route: what it sends now (source x amount; right of centre is up, left is down). "
                               "LFO, velocity, random, wheel, pressure and timbre come from the newest sounding note.",
                               routeBounds.getX() + 16, routeBounds.getBottom() - 21,
                               routeBounds.getWidth() - 32, 14, juce::Justification::centredLeft);
        }

        void resized() override
        {
            auto header = getLocalBounds().removeFromTop (56);
            header.removeFromRight (10);          // inside the header plate
            shortCircuit.setBounds (header.removeFromRight (165).reduced (5, 10));
            undoMutation.setBounds (header.removeFromRight (72).reduced (5, 10));
            mutate.setBounds (header.removeFromRight (82).reduced (5, 10));
            rewire.setBounds (header.removeFromRight (82).reduced (5, 10));
            lampBounds = { rewire.getX() - 70, 11, 60, 34 };

            auto body = getLocalBounds();
            body.removeFromTop (56);
            body.reduce (12, 8);

            auto top = body.removeFromTop (258);
            coreBounds = top.removeFromLeft (430);
            top.removeFromLeft (10);
            bendBounds = top.removeFromLeft (456);
            top.removeFromLeft (10);
            scopeBounds = top;

            body.removeFromTop (10);
            macroBounds = body.removeFromTop (132);
            body.removeFromTop (10);
            routeBounds = body;

            auto core = coreBounds.reduced (11, 25);
            auto selectors = core.removeFromTop (38);
            const int selW = selectors.getWidth() / 3;
            toyVoiceBox.setBounds (selectors.removeFromLeft (selW + 14).reduced (2, 1));
            oscillator1.setBounds (selectors.removeFromLeft (selW - 7).reduced (2, 1));
            oscillator2.setBounds (selectors.reduced (2, 1));
            core.removeFromTop (4);
            layoutGrid (coreKnobs, core, 6, 2);

            auto bend = bendBounds.reduced (10, 25);
            layoutGrid (bendKnobs, bend, 6, 2);
            shortNoteBounds = { bend.getX() + 5 * (bend.getWidth() / 6), bend.getY() + bend.getHeight() / 2,
                                bend.getWidth() / 6, bend.getHeight() / 2 };

            auto monitor = scopeBounds.reduced (10, 24);
            scope.setBounds (monitor.removeFromTop (108));
            monitor.removeFromTop (6);
            auto latchArea = monitor.removeFromRight (52);
            latchTouch.setBounds (latchArea.withSizeKeepingCentre (48, pui::knobgrid::control));
            monitor.removeFromRight (4);
            touchPad->setBounds (monitor);

            auto macros = macroBounds.reduced (10, 24);
            const int macroWidth = macros.getWidth() / 8;
            for (auto& knob : macroKnobs)
                knob->setBounds (macros.removeFromLeft (macroWidth).reduced (3, 0));

            auto boardLayout = routeBounds.reduced (10, 26);
            boardLayout.removeFromBottom (18);
            const int rowHeight = boardLayout.getHeight() / 2;
            const int columnWidth = boardLayout.getWidth() / 4;
            for (int index = 0; index < 8; ++index)
            {
                const int column = index % 4;
                const int row = index / 4;
                routes[(size_t) index]->setBounds (
                    boardLayout.getX() + column * columnWidth + 3,
                    boardLayout.getY() + row * rowHeight + 3,
                    columnWidth - 6, rowHeight - 6);
            }
        }

    private:
        using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
        using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
        using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

        static inline const juce::Colour caseDark { 0xff2A2119 };
        static inline const juce::Colour caseLight { 0xff4A3927 };
        static inline const juce::Colour metal { 0xffB7AB82 };
        static inline const juce::Colour metalHi { 0xffD3C8A2 };
        static inline const juce::Colour agedPaper { 0xffE8DEB9 };
        static inline const juce::Colour ink { 0xff24231C };
        static inline const juce::Colour mutedInk { 0xff625E49 };
        static inline const juce::Colour edge { 0xff665A3E };
        static inline const juce::Colour bakelite { 0xff211C17 };
        static inline const juce::Colour board { 0xff173B2D };
        static inline const juce::Colour boardHi { 0xff24513C };
        static inline const juce::Colour darkTeal { 0xff215F5A };
        static inline const juce::Colour brass { 0xffC6A24E };
        static inline const juce::Colour amber { 0xffDE9B35 };
        static inline const juce::Colour phosphor { 0xff78EE91 };
        static inline const juce::Colour mutedRed { 0xffA94A3F };
        static inline const juce::Colour danger { 0xffA92F29 };

        enum class PanelStyle { metal, monitor, circuitBoard };

        struct VintageKnobLNF final : public juce::LookAndFeel_V4
        {
            juce::Colour marker = amber;

            void drawRotarySlider (juce::Graphics& graphics, int x, int y, int width, int height,
                                   float position, float startAngle, float endAngle,
                                   juce::Slider&) override
            {
                auto bounds = juce::Rectangle<float> ((float) x, (float) y,
                                                       (float) width, (float) height).reduced (5.0f);
                const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
                if (radius < 5.0f)
                    return;
                const auto centre = bounds.getCentre();
                const float angle = startAngle + position * (endAngle - startAngle);

                for (int tick = 0; tick <= 10; ++tick)
                {
                    const float tickAngle = startAngle + (endAngle - startAngle) * (float) tick / 10.0f;
                    const auto outer = centre + juce::Point<float> (std::sin (tickAngle),
                        -std::cos (tickAngle)) * (radius - 0.5f);
                    const auto inner = centre + juce::Point<float> (std::sin (tickAngle),
                        -std::cos (tickAngle)) * (radius - (tick % 5 == 0 ? 5.0f : 3.0f));
                    graphics.setColour (edge.withAlpha (tick <= (int) std::round (position * 10.0f)
                                                         ? 0.90f : 0.36f));
                    graphics.drawLine ({ inner, outer }, tick % 5 == 0 ? 1.4f : 0.8f);
                }

                const float knobRadius = radius - 7.0f;
                graphics.setColour (juce::Colours::black.withAlpha (0.30f));
                graphics.fillEllipse (centre.x - knobRadius + 1.5f, centre.y - knobRadius + 2.5f,
                                      knobRadius * 2.0f, knobRadius * 2.0f);
                graphics.setGradientFill ({ juce::Colour (0xff494138), centre.x - knobRadius,
                                            centre.y - knobRadius, bakelite, centre.x + knobRadius,
                                            centre.y + knobRadius, false });
                graphics.fillEllipse (centre.x - knobRadius, centre.y - knobRadius,
                                      knobRadius * 2.0f, knobRadius * 2.0f);
                graphics.setColour (juce::Colour (0xff0D0B09));
                graphics.drawEllipse (centre.x - knobRadius, centre.y - knobRadius,
                                      knobRadius * 2.0f, knobRadius * 2.0f, 1.2f);

                const auto pointerEnd = centre + juce::Point<float> (std::sin (angle),
                    -std::cos (angle)) * (knobRadius - 4.0f);
                const auto pointerStart = centre + juce::Point<float> (std::sin (angle),
                    -std::cos (angle)) * 4.0f;
                graphics.setColour (marker);
                graphics.drawLine ({ pointerStart, pointerEnd }, 2.4f);
                graphics.setColour (agedPaper.withAlpha (0.18f));
                juce::Path sheen;
                sheen.addCentredArc (centre.x, centre.y, knobRadius - 3.0f, knobRadius - 3.0f,
                                     0.0f, 4.0f, 5.15f, true);
                graphics.strokePath (sheen, juce::PathStrokeType (1.0f));
            }
        };

        class Knob final : public juce::Component
        {
        public:
            Knob (juce::AudioProcessorValueTreeState& stateToUse, const juce::String& id,
                  juce::String labelToUse, juce::Colour colour)
                : label (std::move (labelToUse))
            {
                look.marker = colour;
                slider.setLookAndFeel (&look);
                slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
                slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 68, 14);
                slider.setColour (juce::Slider::textBoxTextColourId, ink);
                slider.setColour (juce::Slider::textBoxBackgroundColourId, agedPaper.withAlpha (0.74f));
                slider.setColour (juce::Slider::textBoxOutlineColourId, edge.withAlpha (0.72f));
                slider.setTitle (label);
                slider.setDescription ("Adjust " + label.toLowerCase());
                slider.setDoubleClickReturnValue (true,
                    stateToUse.getParameter (id)->convertFrom0to1 (
                        stateToUse.getParameter (id)->getDefaultValue()));
                attachment = std::make_unique<SliderAttachment> (stateToUse, id, slider);
                showUnits (id);
                addAndMakeVisible (slider);
            }

            ~Knob() override { slider.setLookAndFeel (nullptr); }

            // Fades the dial while the current patch leaves it unused.
            void setActive (bool active) { pui::setActive (slider, active); }
            void setTooltip (const juce::String& tip) { slider.setTooltip (tip); }

            void paint (juce::Graphics& graphics) override
            {
                graphics.setColour (ink.withAlpha (0.84f));
                graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                graphics.drawText (label, 0, 0, getWidth(), 14, juce::Justification::centred);
            }

            void resized() override
            {
                // Read-outs narrower than the cell, so neighbouring ones stay apart.
                slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, juce::jmin (68, getWidth() - 8), 14);
                slider.setBounds (0, 14, getWidth(), getHeight() - 14);
            }

        private:
            // What the read-out's number is, as the voice uses it. Called
            // once the attachment exists, since that installs the plain number.
            void showUnits (const juce::String& id)
            {
                if (id == "tune")                                             pui::showUnit (slider, " ct");
                else if (id == "attack" || id == "decay" || id == "release")  pui::showUnit (slider, " s");
                else if (id == "lforate")                                     pui::showUnit (slider, " Hz");
                else if (id == "cutoff")                                      pui::showAsFrequency (slider);
                else if (id == "level")
                {
                    // The parameter is a plain gain factor; read it in decibels.
                    slider.textFromValueFunction = [] (double gain)
                    {
                        if (gain <= 0.00001) return juce::String ("-inf dB");
                        return juce::String (20.0 * std::log10 (gain), 1) + " dB";
                    };
                    slider.valueFromTextFunction = [] (const juce::String& text)
                    {
                        if (text.containsIgnoreCase ("inf")) return 0.0;
                        return std::pow (10.0, text.retainCharacters ("-0123456789.").getDoubleValue() / 20.0);
                    };
                    slider.updateText();
                }
                else
                    pui::showAsPercent (slider);
            }

            juce::String label;
            VintageKnobLNF look;
            juce::Slider slider;
            std::unique_ptr<SliderAttachment> attachment;
        };

        // One bend route. The strip above its controls is a meter of what
        // the route is sending now: its source's reading times its amount,
        // from the centre, right for up and left for down. It reads "off"
        // when the route has no source or no destination, and "no note"
        // when its source belongs to a note and none is sounding.
        class RouteRow final : public juce::Component,
                               public juce::SettableTooltipClient
        {
        public:
            RouteRow (CircuitProcessor& processorToUse, int routeIndex, juce::Colour colourToUse)
                : processor (processorToUse), index (routeIndex), colour (colourToUse)
            {
                const auto number = juce::String (index + 1);
                source.addItemList (CircuitProcessor::sourceNames(), 1);
                destination.addItemList (CircuitProcessor::destinationNames(), 1);
                styleCombo (source);
                styleCombo (destination);
                source.setTitle ("Route " + number + " source");
                destination.setTitle ("Route " + number + " destination");
                source.setTooltip ("Route " + number + " source: what moves the target");
                destination.setTooltip ("Route " + number + " target: what the source moves");
                amount.setSliderStyle (juce::Slider::LinearHorizontal);
                amount.setTextBoxStyle (juce::Slider::TextBoxRight, false, 50, 16);   // room for "-100%"
                amount.setColour (juce::Slider::trackColourId, colour);
                amount.setColour (juce::Slider::backgroundColourId, juce::Colours::black.withAlpha (0.42f));
                amount.setColour (juce::Slider::thumbColourId, brass);
                amount.setColour (juce::Slider::textBoxTextColourId, agedPaper);
                amount.setColour (juce::Slider::textBoxBackgroundColourId, board.darker (0.25f));
                amount.setColour (juce::Slider::textBoxOutlineColourId, brass.withAlpha (0.55f));
                amount.setTitle ("Route " + number + " amount");
                sourceAttachment = std::make_unique<ComboAttachment> (
                    processor.apvts, "route" + number + "src", source);
                destinationAttachment = std::make_unique<ComboAttachment> (
                    processor.apvts, "route" + number + "dst", destination);
                amountAttachment = std::make_unique<SliderAttachment> (
                    processor.apvts, "route" + number + "amt", amount);
                pui::showAsPercent (amount);
                amount.setTooltip ("Route " + number + " amount: applies when the route has both a source and a destination");
                addAndMakeVisible (source);
                addAndMakeVisible (destination);
                addAndMakeVisible (amount);
                setTitle ("Bend route " + number);
                setTooltip ("The bar shows what route " + number + " is sending now: its source times its amount. "
                            "Right of centre raises the destination, left lowers it");
            }

            void paint (juce::Graphics& graphics) override
            {
                const auto bounds = getLocalBounds().toFloat();
                graphics.setGradientFill ({ boardHi, bounds.getX(), bounds.getY(),
                                            board.darker (0.18f), bounds.getX(), bounds.getBottom(), false });
                graphics.fillRoundedRectangle (bounds, 5.0f);
                graphics.setColour (brass.withAlpha (0.50f));
                graphics.drawRoundedRectangle (bounds.reduced (0.5f), 5.0f, 1.0f);
                graphics.setColour (juce::Colours::black.withAlpha (0.28f));
                graphics.fillEllipse (6.0f, 6.0f, 10.0f, 10.0f);
                graphics.setColour (colour);
                graphics.fillEllipse (7.0f, 7.0f, 8.0f, 8.0f);
                graphics.setColour (agedPaper);
                graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                graphics.drawText (juce::String (index + 1), 18, 3, 16, 16,
                                   juce::Justification::centredLeft);

                // The meter: a track with its centre marked, the bar, a read-out.
                const bool live = shown.mode == Mode::sending;
                const float left = 40.0f, right = (float) getWidth() - 62.0f, centreY = 11.0f;
                const float centreX = (left + right) * 0.5f, reach = (right - left) * 0.5f;
                graphics.setColour (juce::Colours::black.withAlpha (live ? 0.42f : 0.22f));
                graphics.fillRoundedRectangle (left, centreY - 3.0f, right - left, 6.0f, 2.0f);
                if (live)
                {
                    const float length = juce::jlimit (-1.0f, 1.0f, shown.sent) * reach;
                    graphics.setColour (colour.brighter (0.55f));
                    graphics.fillRoundedRectangle (juce::jmin (centreX, centreX + length), centreY - 3.0f,
                                                   std::abs (length), 6.0f, 2.0f);
                }
                graphics.setColour (brass.withAlpha (live ? 0.95f : 0.45f));
                graphics.fillRect (centreX - 0.5f, centreY - 5.0f, 1.0f, 10.0f);

                graphics.setColour (agedPaper.withAlpha (live ? 0.95f : 0.6f));
                graphics.setFont (juce::FontOptions (10.0f));
                const int percent = juce::roundToInt (shown.sent * 100.0f);
                graphics.drawText (shown.mode == Mode::off ? juce::String ("off")
                                   : shown.mode == Mode::noNote ? juce::String ("no note")
                                   : (percent > 0 ? "+" : "") + juce::String (percent) + "%",
                                   getWidth() - 58, 3, 50, 16, juce::Justification::centredRight);

                // What each drop-down chooses.
                graphics.setColour (agedPaper.withAlpha (0.72f));
                graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                auto row = captions;
                graphics.drawText ("SOURCE", row.removeFromLeft (row.getWidth() / 2).withTrimmedLeft (3),
                                   juce::Justification::bottomLeft);
                graphics.drawText ("TARGET", row.withTrimmedLeft (3), juce::Justification::bottomLeft);
            }

            // Reads what the route is sending; repaints the meter if it changed.
            void pull()
            {
                const auto number = juce::String (index + 1);
                const int sourceIndex = (int) processor.apvts.getRawParameterValue ("route" + number + "src")->load();
                const int destinationIndex = (int) processor.apvts.getRawParameterValue ("route" + number + "dst")->load();
                Reading now;
                if (sourceIndex <= 0 || sourceIndex >= CircuitSourceTap::numSources || destinationIndex <= 0)
                    now.mode = Mode::off;
                else if (sourceIndex <= (int) CircuitSource::macro8)
                {
                    // A Mystery knob is a setting: it reads the same with or without a note.
                    now.mode = Mode::sending;
                    now.sent = processor.apvts.getRawParameterValue ("macro" + juce::String (sourceIndex))->load();
                }
                else if (processor.uiVoiceSounding.load (std::memory_order_relaxed))
                {
                    now.mode = Mode::sending;
                    now.sent = processor.uiSource[(size_t) sourceIndex].load (std::memory_order_relaxed);
                }
                else
                    now.mode = Mode::noNote;

                if (now.mode == Mode::sending)
                    now.sent = juce::jlimit (-1.0f, 1.0f,
                        now.sent * processor.apvts.getRawParameterValue ("route" + number + "amt")->load());

                if (now.mode != shown.mode || std::abs (now.sent - shown.sent) > 0.002f)
                {
                    shown = now;
                    repaint (0, 0, getWidth(), 22);
                }
            }

            void resized() override
            {
                auto bounds = getLocalBounds().reduced (7);
                bounds.removeFromTop (16);
                captions = bounds.removeFromTop (13);
                auto choices = bounds.removeFromTop (pui::knobgrid::control);
                source.setBounds (choices.removeFromLeft (choices.getWidth() / 2).reduced (1, 0));
                destination.setBounds (choices.reduced (1, 0));
                bounds.removeFromTop (4);
                amount.setBounds (bounds.removeFromTop (pui::knobgrid::control));
            }

            void refresh() { repaint(); }

            // A route with no source or no destination carries nothing, so
            // its amount has nothing to scale.
            void updateActive()
            {
                const auto number = juce::String (index + 1);
                const bool connected = (int) processor.apvts.getRawParameterValue ("route" + number + "src")->load() != 0
                                    && (int) processor.apvts.getRawParameterValue ("route" + number + "dst")->load() != 0;
                pui::setActive (amount, connected);
            }

        private:
            enum class Mode { off, noNote, sending };
            struct Reading { Mode mode = Mode::off; float sent = 0.0f; };
            Reading shown;

            static void styleCombo (juce::ComboBox& box)
            {
                box.setColour (juce::ComboBox::backgroundColourId, board.darker (0.28f));
                box.setColour (juce::ComboBox::outlineColourId, brass.withAlpha (0.55f));
                box.setColour (juce::ComboBox::textColourId, agedPaper);
                box.setColour (juce::ComboBox::arrowColourId, brass);
            }

            CircuitProcessor& processor;
            int index = 0;
            juce::Colour colour;
            juce::ComboBox source, destination;
            juce::Rectangle<int> captions;
            juce::Slider amount;
            std::unique_ptr<ComboAttachment> sourceAttachment, destinationAttachment;
            std::unique_ptr<SliderAttachment> amountAttachment;
        };

        // The output waveform: the last 512 samples the plug-in produced, both
        // channels averaged, oldest on the left. Lines mark full scale and
        // zero; the caption gives the time the picture spans.
        class SignalScope final : public juce::Component
        {
        public:
            explicit SignalScope (CircuitProcessor& processorToUse) : processor (processorToUse) {}

            void paint (juce::Graphics& graphics) override
            {
                auto bounds = getLocalBounds().toFloat();
                graphics.setColour (juce::Colours::black.withAlpha (0.42f));
                graphics.fillRoundedRectangle (bounds.translated (0.0f, 2.0f), 12.0f);
                graphics.setGradientFill ({ juce::Colour (0xff18251C), bounds.getX(), bounds.getY(),
                                            juce::Colour (0xff050A07), bounds.getRight(), bounds.getBottom(), true });
                graphics.fillRoundedRectangle (bounds, 12.0f);
                graphics.setColour (brass.withAlpha (0.72f));
                graphics.drawRoundedRectangle (bounds.reduced (0.5f), 12.0f, 1.5f);
                bounds.reduce (8.0f, 8.0f);

                // Caption on top, status underneath, the trace between them.
                const auto caption = bounds.removeFromTop (14.0f);
                const auto status = bounds.removeFromBottom (14.0f);
                const auto scale = bounds.removeFromRight (20.0f);
                const float fullScale = bounds.getHeight() * 0.46f;
                const auto yFor = [&bounds, fullScale] (float sample)
                {
                    return bounds.getCentreY() - juce::jlimit (-1.08f, 1.08f, sample) * fullScale;
                };

                graphics.setFont (juce::FontOptions (10.0f));
                for (int level = -1; level <= 1; ++level)
                {
                    const float y = yFor ((float) level);
                    graphics.setColour (phosphor.withAlpha (level == 0 ? 0.20f : 0.11f));
                    graphics.drawHorizontalLine ((int) y, bounds.getX(), bounds.getRight());
                    graphics.setColour (phosphor.withAlpha (0.62f));
                    graphics.drawText (level == 0 ? "0" : level > 0 ? "+1" : "-1",
                                       juce::Rectangle<float> (scale.getX(), y - 6.0f, scale.getWidth(), 12.0f),
                                       juce::Justification::centredRight);
                }

                const int write = processor.scopeWrite.load (std::memory_order_acquire);
                juce::Path waveform;
                for (int x = 0; x < (int) bounds.getWidth(); ++x)
                {
                    const int offset = x * CircuitProcessor::scopeSize
                                     / juce::jmax (1, (int) bounds.getWidth());
                    const int read = (write + offset) % CircuitProcessor::scopeSize;
                    const float sample = processor.scope[(size_t) read].load (std::memory_order_relaxed);
                    const float px = bounds.getX() + (float) x;
                    const float py = yFor (sample);
                    if (x == 0) waveform.startNewSubPath (px, py);
                    else waveform.lineTo (px, py);
                }
                const float energy = juce::jlimit (0.0f, 1.0f,
                    processor.uiEnergy.load (std::memory_order_relaxed) * 5.0f);
                graphics.saveState();
                graphics.reduceClipRegion (bounds.getSmallestIntegerContainer());
                graphics.setColour (phosphor.withAlpha (0.12f + energy * 0.42f));
                graphics.strokePath (waveform, juce::PathStrokeType (5.0f));
                graphics.setColour (phosphor);
                graphics.strokePath (waveform, juce::PathStrokeType (1.5f));
                graphics.restoreState();

                graphics.setColour (phosphor.withAlpha (0.62f));
                graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                const double sampleRate = processor.getSampleRate();
                juce::String span;
                if (sampleRate > 0.0)
                    span = ",  " + juce::String ((double) CircuitProcessor::scopeSize * 1000.0 / sampleRate, 1) + " ms ACROSS";
                graphics.drawText ("OUTPUT WAVEFORM" + span, caption, juce::Justification::centredLeft);
                graphics.drawText (energy > 0.015f ? "SIGNAL" : "NO SIGNAL", status, juce::Justification::centredLeft);
            }

        private:
            CircuitProcessor& processor;
        };

        // Interactive brass PCB finger-contact pad: drag X for Clock Starve / Formant
        // bend and Y for Pin Short (XOR) / Loop Freeze. Springs back on release unless
        // Latch is enabled.
        class BodyContactPad final : public juce::Component,
                                     public juce::SettableTooltipClient
        {
        public:
            BodyContactPad (juce::AudioProcessorValueTreeState& s, std::function<bool()> isLatched)
                : state (s), latched (std::move (isLatched))
            {
                paramX = state.getParameter ("touchx");
                paramY = state.getParameter ("touchy");
                setTooltip ("Body Contact PCB Pad: drag your finger across the brass traces to bend "
                            "Clock Starve / Formant (X) and Pin Short / Loop Freeze (Y) live.");
            }

            void paint (juce::Graphics& g) override
            {
                auto r = getLocalBounds().toFloat();
                g.setGradientFill ({ boardHi, r.getX(), r.getY(), board.darker (0.25f), r.getRight(), r.getBottom(), false });
                g.fillRoundedRectangle (r, 6.0f);
                g.setColour (brass.withAlpha (0.72f));
                g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.2f);

                // Exposed brass PCB touch-finger traces.
                auto inner = r.reduced (6.0f, 16.0f);
                g.setColour (brass.withAlpha (0.28f));
                for (int i = 0; i < 6; ++i)
                {
                    const float y = inner.getY() + inner.getHeight() * (float) i / 5.0f;
                    g.drawHorizontalLine ((int) y, inner.getX(), inner.getRight());
                    g.fillEllipse (inner.getX() - 2.0f, y - 2.0f, 4.0f, 4.0f);
                    g.fillEllipse (inner.getRight() - 2.0f, y - 2.0f, 4.0f, 4.0f);
                }

                const float vx = state.getRawParameterValue ("touchx")->load();
                const float vy = state.getRawParameterValue ("touchy")->load();
                const float px = r.getX() + 8.0f + vx * (r.getWidth() - 16.0f);
                const float py = r.getBottom() - 8.0f - vy * (r.getHeight() - 16.0f);
                const bool active = vx > 0.005f || vy > 0.005f;
                g.setColour ((active ? amber : phosphor).withAlpha (active ? 0.32f : 0.14f));
                g.fillEllipse (px - 10.0f, py - 10.0f, 20.0f, 20.0f);
                g.setColour (active ? amber : brass);
                g.fillEllipse (px - 4.0f, py - 4.0f, 8.0f, 8.0f);

                g.setColour (agedPaper.withAlpha (0.85f));
                g.setFont (juce::FontOptions (9.5f).withStyle ("Bold"));
                g.drawText ("BODY CONTACT (X:CLK  Y:PIN)", r.toNearestInt().removeFromTop (14).reduced (4, 0),
                            juce::Justification::centredLeft);
            }

            void mouseDown (const juce::MouseEvent& e) override
            {
                if (paramX != nullptr) paramX->beginChangeGesture();
                if (paramY != nullptr) paramY->beginChangeGesture();
                updateFromMouse (e);
            }
            void mouseDrag (const juce::MouseEvent& e) override { updateFromMouse (e); }
            void mouseUp (const juce::MouseEvent&) override
            {
                if (! (latched && latched()))
                {
                    if (paramX != nullptr) paramX->setValueNotifyingHost (0.0f);
                    if (paramY != nullptr) paramY->setValueNotifyingHost (0.0f);
                }
                if (paramX != nullptr) paramX->endChangeGesture();
                if (paramY != nullptr) paramY->endChangeGesture();
                repaint();
            }

        private:
            void updateFromMouse (const juce::MouseEvent& e)
            {
                const float nx = juce::jlimit (0.0f, 1.0f, e.position.x / juce::jmax (1.0f, (float) getWidth()));
                const float ny = juce::jlimit (0.0f, 1.0f, 1.0f - e.position.y / juce::jmax (1.0f, (float) getHeight()));
                if (paramX != nullptr) paramX->setValueNotifyingHost (nx);
                if (paramY != nullptr) paramY->setValueNotifyingHost (ny);
                repaint();
            }

            juce::AudioProcessorValueTreeState& state;
            std::function<bool()> latched;
            juce::RangedAudioParameter* paramX = nullptr;
            juce::RangedAudioParameter* paramY = nullptr;
        };

        void setupChoice (juce::ComboBox& box, const char* id,
                          std::unique_ptr<ComboAttachment>& attachment,
                          const juce::String& title)
        {
            if (auto* parameter = dynamic_cast<juce::AudioParameterChoice*> (state.getParameter (id)))
                box.addItemList (parameter->choices, 1);
            box.setColour (juce::ComboBox::backgroundColourId, agedPaper.withAlpha (0.82f));
            box.setColour (juce::ComboBox::outlineColourId, edge);
            box.setColour (juce::ComboBox::textColourId, ink);
            box.setColour (juce::ComboBox::arrowColourId, darkTeal);
            box.setTitle (title);
            attachment = std::make_unique<ComboAttachment> (state, id, box);
            addAndMakeVisible (box);
        }

        void addKnobs (std::vector<std::unique_ptr<Knob>>& target,
                       std::initializer_list<std::pair<const char*, const char*>> definitions,
                       juce::Colour firstColour)
        {
            int index = 0;
            for (const auto& [id, label] : definitions)
            {
                const auto colour = index % 2 == 0 ? firstColour : mutedRed;
                target.push_back (std::make_unique<Knob> (state, id, label, colour));
                addAndMakeVisible (*target.back());
                ++index;
            }
        }

        static void layoutGrid (std::vector<std::unique_ptr<Knob>>& controls,
                                juce::Rectangle<int> area, int columns, int rows)
        {
            const int cellWidth = area.getWidth() / columns;
            const int cellHeight = area.getHeight() / rows;
            for (int index = 0; index < (int) controls.size(); ++index)
                controls[(size_t) index]->setBounds (
                    area.getX() + (index % columns) * cellWidth,
                    area.getY() + (index / columns) * cellHeight,
                    cellWidth, cellHeight);
        }

        static void configureActionButton (juce::TextButton& button,
                                           const juce::String& text,
                                           const juce::String& description)
        {
            button.setButtonText (text);
            button.setTitle (text.toLowerCase().replaceCharacter ('_', ' '));
            button.setDescription (description);
            button.setTooltip (description);
            button.setColour (juce::TextButton::buttonColourId, bakelite.brighter (0.10f));
            button.setColour (juce::TextButton::buttonOnColourId, amber.darker (0.18f));
            button.setColour (juce::TextButton::textColourOffId, agedPaper);
            button.setColour (juce::TextButton::textColourOnId, agedPaper);
        }

        static void drawCard (juce::Graphics& graphics, juce::Rectangle<int> bounds,
                              const juce::String& title, juce::Colour colour, PanelStyle style)
        {
            const auto rectangle = bounds.toFloat();
            graphics.setColour (juce::Colours::black.withAlpha (0.30f));
            graphics.fillRoundedRectangle (rectangle.translated (0.0f, 2.0f), 5.0f);
            if (style == PanelStyle::metal)
                graphics.setGradientFill ({ metalHi, rectangle.getX(), rectangle.getY(),
                                            metal, rectangle.getX(), rectangle.getBottom(), false });
            else if (style == PanelStyle::circuitBoard)
                graphics.setGradientFill ({ boardHi, rectangle.getX(), rectangle.getY(),
                                            board, rectangle.getRight(), rectangle.getBottom(), false });
            else
                graphics.setGradientFill ({ juce::Colour (0xff384337), rectangle.getX(), rectangle.getY(),
                                            bakelite, rectangle.getX(), rectangle.getBottom(), false });
            graphics.fillRoundedRectangle (rectangle, 5.0f);
            graphics.setColour (style == PanelStyle::metal ? edge : brass.withAlpha (0.62f));
            graphics.drawRoundedRectangle (rectangle.reduced (0.5f), 5.0f, 1.0f);

            // Recessed slotted screws make the sections feel serviceable.
            for (const auto point : std::array<juce::Point<float>, 4> {{
                     { rectangle.getX() + 7.0f, rectangle.getY() + 7.0f },
                     { rectangle.getRight() - 7.0f, rectangle.getY() + 7.0f },
                     { rectangle.getX() + 7.0f, rectangle.getBottom() - 7.0f },
                     { rectangle.getRight() - 7.0f, rectangle.getBottom() - 7.0f } }})
            {
                graphics.setColour (style == PanelStyle::metal ? edge : brass.darker (0.30f));
                graphics.fillEllipse (point.x - 2.5f, point.y - 2.5f, 5.0f, 5.0f);
                graphics.setColour (juce::Colours::black.withAlpha (0.45f));
                graphics.drawLine (point.x - 1.7f, point.y, point.x + 1.7f, point.y, 0.8f);
            }
            graphics.setColour (colour);
            graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            graphics.drawText (title, bounds.getX() + 11, bounds.getY() + 5,
                               bounds.getWidth() - 22, 14, juce::Justification::centredLeft);
        }

        void refreshRoutes()
        {
            for (auto& route : routes)
                route->refresh();
            repaint();
        }

        void timerCallback() override
        {
            undoMutation.setEnabled (circuitProcessor.canRestoreBeforeRandomize());
            const bool shortOn = state.getRawParameterValue ("short")->load() > 0.5f;
            if (shortOn != shortShown)
            {
                shortShown = shortOn;
                repaint (shortNoteBounds);
            }

            // The scope and the lamp follow the output; with nothing coming
            // out they are left alone once the last sound has cleared.
            const float energy = circuitProcessor.uiEnergy.load (std::memory_order_relaxed);
            quietTicks = energy > 1.0e-5f ? 0 : juce::jmin (quietTicks + 1, 100);
            if (quietTicks < 8)
                scope.repaint();

            // On a dB scale, so a note at an ordinary level lights it plainly:
            // dark at -60 dB, full at -12 dB.
            const float power = juce::jlimit (0.0f, 1.0f,
                (juce::Decibels::gainToDecibels (energy, -100.0f) + 60.0f) / 48.0f);
            float nextLamp = juce::jmax (power, lampLevel * 0.85f);     // up at once, fading over a few frames
            if (nextLamp < 0.03f && power < 0.03f)
                nextLamp = 0.0f;
            if (std::abs (nextLamp - lampLevel) > 0.004f)
            {
                lampLevel = nextLamp;
                repaint (lampBounds);
            }

            for (auto& route : routes)
                route->pull();
            if (touchPad != nullptr)
                touchPad->repaint();
            updateActive();
        }

        // Fades the controls the current patch does not use. A modulation
        // source is only heard through a route that has it as its source, a
        // destination, and an amount away from zero.
        void updateActive()
        {
            std::array<bool, 15> sourceUsed {};
            for (int index = 0; index < 8; ++index)
            {
                const auto number = juce::String (index + 1);
                const int source = (int) state.getRawParameterValue ("route" + number + "src")->load();
                const int destination = (int) state.getRawParameterValue ("route" + number + "dst")->load();
                const float amount = state.getRawParameterValue ("route" + number + "amt")->load();
                if (source > 0 && source < (int) sourceUsed.size() && destination != 0 && std::abs (amount) > 0.0005f)
                    sourceUsed[(size_t) source] = true;
                routes[(size_t) index]->updateActive();
            }
            for (int macro = 0; macro < 8; ++macro)
                macroKnobs[(size_t) macro]->setActive (sourceUsed[(size_t) ((int) CircuitSource::macro1 + macro)]);
            bendKnobs.back()->setActive (sourceUsed[(size_t) CircuitSource::lfo]);     // BEND LFO rate
        }

        CircuitProcessor& circuitProcessor; juce::TooltipWindow tooltipWindow { this, 600 };
        juce::AudioProcessorValueTreeState& state;
        // Drop-down text at a size that fits the longer names ("Loose
        // Contact", "Oscillator Mix") without squeezing them.
        struct CircuitLook final : public juce::LookAndFeel_V4
        {
            juce::Font getComboBoxFont (juce::ComboBox& box) override
            {
                return juce::FontOptions (juce::jmin (14.0f, (float) box.getHeight() * 0.85f));
            }
        };
        CircuitLook look;
        juce::ComboBox toyVoiceBox, oscillator1, oscillator2;
        std::unique_ptr<ComboAttachment> toyVoiceAttachment, oscillator1Attachment, oscillator2Attachment;
        std::vector<std::unique_ptr<Knob>> coreKnobs, bendKnobs;
        std::array<std::unique_ptr<Knob>, 8> macroKnobs;
        std::array<std::unique_ptr<RouteRow>, 8> routes;
        SignalScope scope;
        std::unique_ptr<BodyContactPad> touchPad;
        juce::TextButton latchTouch;
        juce::TextButton rewire, mutate, undoMutation, shortCircuit;
        std::unique_ptr<ButtonAttachment> shortAttachment;
        juce::Rectangle<int> coreBounds, bendBounds, scopeBounds, macroBounds, routeBounds, lampBounds;
        juce::Rectangle<int> shortNoteBounds;
        bool shortShown = false;
        float lampLevel = 0.0f;
        int quietTicks = 0;
    };
}
