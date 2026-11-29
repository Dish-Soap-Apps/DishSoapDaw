#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "dsp/Lfo.h"
#include "PluginUI.h"
#include <array>
#include <functional>

namespace dishsoap
{
    // Shared visual editor for the two-LFO/four-route matrix used by both synths.
    // The scopes are intentionally display-only: DSP phases remain per voice.
    class ModMatrixPanel : public juce::Component,
                           private juce::Timer
    {
    public:
        ModMatrixPanel (juce::AudioProcessorValueTreeState& state,
                        const juce::String& lfo1ShapeId,
                        const juce::String& lfo1RateId,
                        const juce::String& lfo2ShapeId,
                        const juce::String& lfo2RateId)
            : apvts (state)
        {
            setupLfo (0, lfo1ShapeId, lfo1RateId);
            setupLfo (1, lfo2ShapeId, lfo2RateId);

            for (int i = 0; i < 4; ++i)
            {
                const auto n = juce::String (i + 1);
                setupChoice (routes[(size_t) i].source, "mod" + n + "src",
                             routes[(size_t) i].sourceAttach);
                setupChoice (routes[(size_t) i].destination, "mod" + n + "dst",
                             routes[(size_t) i].destinationAttach);

                auto& amount = routes[(size_t) i].amount;
                amount.setSliderStyle (juce::Slider::LinearHorizontal);
                amount.setTextBoxStyle (juce::Slider::TextBoxRight, false, 48, 16);
                amount.setColour (juce::Slider::trackColourId, accent);
                amount.setColour (juce::Slider::backgroundColourId, line);
                amount.setColour (juce::Slider::thumbColourId, accent2);
                amount.setColour (juce::Slider::textBoxTextColourId, dim);
                amount.setDoubleClickReturnValue (true, 0.0);
                amount.setTooltip ("Bipolar modulation depth; double-click to reset. "
                                   "Not used while the route's source is Off.");
                addAndMakeVisible (amount);
                routes[(size_t) i].amountAttach = std::make_unique<Attachment> (
                    apvts, "mod" + n + "amt", amount);
                routes[(size_t) i].amountValue = apvts.getRawParameterValue ("mod" + n + "amt");
                // The amount is a share of the destination's full range,
                // either way: -100% to 100%.
                pui::showAsPercent (amount);
                routes[(size_t) i].destination.setTooltip (
                    "What this route moves. Not used while the route's source is Off.");
            }
            updateActiveControls();
            startTimerHz (30);
        }

        // An LFO whose output goes nowhere does nothing, so its shape and rate
        // can be faded. Only the owning editor knows whether its synth also
        // uses an LFO outside these four routes (a quick LFO depth, say), so
        // the fading is off until the editor asks for it. `usedElsewhere` is
        // given the LFO (0 or 1) and says whether the synth is using it apart
        // from the matrix right now; pass nothing if it never does.
        void fadeUnroutedLfos (std::function<bool (int)> usedElsewhere = {})
        {
            lfoUsedElsewhere = std::move (usedElsewhere);
            fadeLfos = true;
            for (int i = 0; i < 2; ++i)
            {
                const auto when = "Only used while a route has LFO " + juce::String (i + 1) + " as its source.";
                lfos[(size_t) i].shape.setTooltip ("LFO " + juce::String (i + 1) + " shape. " + when);
                lfos[(size_t) i].rate.setTooltip ("LFO " + juce::String (i + 1) + " rate. " + when);
            }
            updateActiveControls();
        }

        ~ModMatrixPanel() override { stopTimer(); }

        // Every drop-down and slider here is pui::knobgrid::control tall, so
        // the panel has a height of its own: four route rows, or two LFOs of
        // two lines each (shape and scope, then rate), whichever is taller.
        static constexpr int rowHeight = pui::knobgrid::control;
        static constexpr int firstRow = 42, routePitch = rowHeight + 6, lfoPitch = 2 * rowHeight + 12;
        static constexpr int preferredHeight = firstRow + 3 * routePitch + rowHeight + 12;

        void paint (juce::Graphics& g) override
        {
            auto bounds = getLocalBounds().toFloat();
            g.setColour (juce::Colours::black.withAlpha (0.30f));
            g.fillRoundedRectangle (bounds.translated (0.0f, 2.0f), 6.0f);
            g.setGradientFill ({ panelHi, bounds.getX(), bounds.getY(), panel,
                                 bounds.getX(), bounds.getBottom(), false });
            g.fillRoundedRectangle (bounds, 6.0f);
            g.setColour (line); g.drawRoundedRectangle (bounds.reduced (0.5f), 6.0f, 1.0f);
            g.setGradientFill ({ accent2.withAlpha (0.70f), bounds.getX(), bounds.getY(),
                                 accent.withAlpha (0.24f), bounds.getRight(), bounds.getY(), false });
            g.fillRoundedRectangle (bounds.withHeight (2.0f).reduced (5.0f, 0.0f), 1.0f);

            const juce::String title ("MODULATION: TWO LFOs AND FOUR ROUTES");
            const juce::Font titleFont (juce::FontOptions (10.5f).withStyle ("Bold"));
            const int titleWidth = juce::GlyphArrangement::getStringWidthInt (titleFont, title);
            g.setColour (accent2); g.setFont (titleFont);
            g.drawText (title, 12, 7, titleWidth + 4, 14, juce::Justification::left);
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("each voice runs its own", 12 + titleWidth + 12, 7, 200, 14,
                        juce::Justification::left);

            const int leftWidth = juce::jlimit (310, 360, getWidth() * 34 / 100);
            g.setColour (line); g.fillRect (leftWidth, 28, 1, getHeight() - 38);

            // Each LFO's two lines are captioned on the left: its name over
            // "Shape" beside the shape drop-down, then "Rate" beside its rate.
            for (int i = 0; i < 2; ++i)
            {
                const int y = firstRow + i * lfoPitch;
                g.setColour (i == 0 ? accent : accent2);
                g.setFont (juce::FontOptions (10.5f).withStyle ("Bold"));
                g.drawText ("LFO " + juce::String (i + 1), 12, y + 3, 42, 14,
                            juce::Justification::centredLeft);
                g.setColour (dim);
                g.setFont (juce::FontOptions (10.0f));
                g.drawText ("Shape", 12, y + 18, 42, 14, juce::Justification::centredLeft);
                g.drawText ("Rate", 12, y + rowHeight + 4, 42, rowHeight,
                            juce::Justification::centredLeft);
                drawScope (g, i, lfoScopes[(size_t) i].toFloat());
            }

            const int routeX = leftWidth + 12;
            g.setColour (dim); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText ("Source", routeX + 24, 25, 112, 13, juce::Justification::centred);
            g.drawText ("Destination", routeX + 154, 25, 122, 13, juce::Justification::centred);
            g.drawText ("Amount", routeX + 286, 25, getWidth() - routeX - 294, 13,
                        juce::Justification::centred);

            for (int i = 0; i < 4; ++i)
            {
                const auto row = routeRows[(size_t) i];
                const float amount = routes[(size_t) i].amountValue != nullptr
                    ? routes[(size_t) i].amountValue->load() : 0.0f;
                const bool active = routes[(size_t) i].source.getSelectedItemIndex() > 0
                                 && std::abs (amount) > 0.0005f;
                g.setGradientFill ({ active ? accent2.withAlpha (0.12f) : panelHi.withAlpha (0.46f),
                                     (float) row.getX(), (float) row.getY(),
                                     active ? accent.withAlpha (0.05f) : panel.withAlpha (0.62f),
                                     (float) row.getRight(), (float) row.getY(), false });
                g.fillRoundedRectangle (row.toFloat(), 4.0f);
                g.setColour (active ? accent.withAlpha (0.85f) : faint);
                g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText (juce::String (i + 1), row.getX() + 5, row.getY(), 15,
                            row.getHeight(), juce::Justification::centred);
                g.setColour ((amount >= 0.0f ? accent2 : pui::warn)
                                .withAlpha (active ? 0.9f : 0.22f));
                g.drawLine ((float) row.getX() + 137.0f, (float) row.getCentreY(),
                            (float) row.getX() + 151.0f, (float) row.getCentreY(),
                            active ? 2.0f : 1.0f);
            }
        }

        void resized() override
        {
            const int leftWidth = juce::jlimit (310, 360, getWidth() * 34 / 100);
            for (int i = 0; i < 2; ++i)
            {
                // Line one: the shape and its scope. Line two: the rate,
                // with the whole width for its track.
                const int y = firstRow + i * lfoPitch;
                lfos[(size_t) i].shape.setBounds (54, y, 112, rowHeight);
                lfoScopes[(size_t) i] = { 174, y + 2, leftWidth - 184, rowHeight - 4 };
                lfos[(size_t) i].rate.setBounds (54, y + rowHeight + 4, leftWidth - 64, rowHeight);
            }

            const int routeX = leftWidth + 12;
            const int amountWidth = juce::jmax (120, getWidth() - routeX - 294);
            for (int i = 0; i < 4; ++i)
            {
                const int y = firstRow + i * routePitch;
                routeRows[(size_t) i] = { routeX, y - 2, getWidth() - routeX - 10, rowHeight + 4 };
                routes[(size_t) i].source.setBounds (routeX + 24, y, 112, rowHeight);
                routes[(size_t) i].destination.setBounds (routeX + 154, y, 122, rowHeight);
                routes[(size_t) i].amount.setBounds (routeX + 286, y, amountWidth, rowHeight);
            }
        }

    private:
        using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
        using Attachment = juce::AudioProcessorValueTreeState::SliderAttachment;

        struct LfoControls
        {
            juce::ComboBox shape;
            juce::Slider rate;
            std::unique_ptr<ComboAttachment> shapeAttach;
            std::unique_ptr<Attachment> rateAttach;
            std::atomic<float>* shapeValue = nullptr;
            std::atomic<float>* rateValue = nullptr;
        };

        struct RouteControls
        {
            juce::ComboBox source, destination;
            juce::Slider amount;
            std::unique_ptr<ComboAttachment> sourceAttach, destinationAttach;
            std::unique_ptr<Attachment> amountAttach;
            std::atomic<float>* amountValue = nullptr;
        };

        void setupChoice (juce::ComboBox& box, const juce::String& id,
                          std::unique_ptr<ComboAttachment>& attachment)
        {
            box.setColour (juce::ComboBox::backgroundColourId, panelHi);
            box.setColour (juce::ComboBox::textColourId, text);
            box.setColour (juce::ComboBox::outlineColourId, line);
            if (auto* parameter = dynamic_cast<juce::AudioParameterChoice*> (apvts.getParameter (id)))
                box.addItemList (parameter->choices, 1);
            addAndMakeVisible (box);
            attachment = std::make_unique<ComboAttachment> (apvts, id, box);
        }

        void setupLfo (int index, const juce::String& shapeId, const juce::String& rateId)
        {
            auto& lfo = lfos[(size_t) index];
            setupChoice (lfo.shape, shapeId, lfo.shapeAttach);
            lfo.rate.setSliderStyle (juce::Slider::LinearHorizontal);
            lfo.rate.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 14);
            lfo.rate.setTextValueSuffix (" Hz");
            lfo.rate.setColour (juce::Slider::trackColourId, index == 0 ? accent : accent2);
            lfo.rate.setColour (juce::Slider::backgroundColourId, line);
            lfo.rate.setColour (juce::Slider::thumbColourId, index == 0 ? accent : accent2);
            lfo.rate.setColour (juce::Slider::textBoxTextColourId, dim);
            addAndMakeVisible (lfo.rate);
            lfo.rateAttach = std::make_unique<Attachment> (apvts, rateId, lfo.rate);
            lfo.shapeValue = apvts.getRawParameterValue (shapeId);
            lfo.rateValue = apvts.getRawParameterValue (rateId);
        }

        void timerCallback() override
        {
            for (int i = 0; i < 2; ++i)
            {
                const float rate = lfos[(size_t) i].rateValue != nullptr
                    ? lfos[(size_t) i].rateValue->load() : 0.0f;
                phases[(size_t) i] += (double) rate / 30.0;
            }
            updateActiveControls();
            repaint();
        }

        // A route with its source Off adds nothing, wherever it points and
        // whatever its amount (dsp/ModMatrix.h), so those two are disabled
        // and faded; so is an LFO no route reads, once the editor has asked.
        void updateActiveControls()
        {
            std::array<bool, 2> lfoRouted { false, false };
            for (auto& route : routes)
            {
                const int source = route.source.getSelectedItemIndex();   // 0 Off, 1 LFO 1, 2 LFO 2
                if (source == 1 || source == 2) lfoRouted[(size_t) (source - 1)] = true;
                pui::setActive (route.destination, source > 0);
                pui::setActive (route.amount, source > 0);
            }
            if (! fadeLfos) return;
            for (int i = 0; i < 2; ++i)
            {
                const bool used = lfoRouted[(size_t) i]
                               || (lfoUsedElsewhere != nullptr && lfoUsedElsewhere (i));
                pui::setActive (lfos[(size_t) i].shape, used);
                pui::setActive (lfos[(size_t) i].rate, used);
            }
        }

        void drawScope (juce::Graphics& g, int index, juce::Rectangle<float> r)
        {
            g.setColour (pui::bg0); g.fillRoundedRectangle (r, 3.0f);
            g.setColour (line); g.drawRoundedRectangle (r, 3.0f, 1.0f);
            g.setColour (line.withAlpha (0.42f));
            g.drawHorizontalLine ((int) r.getCentreY(), r.getX(), r.getRight());
            const int shapeIndex = lfos[(size_t) index].shapeValue != nullptr
                ? (int) lfos[(size_t) index].shapeValue->load() : 0;
            const auto shape = (dsp::LfoShape) juce::jlimit (0, 4, shapeIndex);
            juce::Path path;
            constexpr int points = 48;
            for (int p = 0; p <= points; ++p)
            {
                const double cycle = phases[(size_t) index] + (double) p / points;
                const float x = r.getX() + r.getWidth() * (float) p / points;
                const float y = r.getCentreY()
                    - dsp::lfoValueBipolar (shape, cycle) * r.getHeight() * 0.36f;
                if (p == 0) path.startNewSubPath (x, y); else path.lineTo (x, y);
            }
            const auto trace = index == 0 ? accent : accent2;
            g.setColour (trace.withAlpha (0.18f));
            g.strokePath (path, juce::PathStrokeType (3.4f));
            g.setColour (trace);
            g.strokePath (path, juce::PathStrokeType (1.4f));
        }

        juce::AudioProcessorValueTreeState& apvts;
        std::array<LfoControls, 2> lfos;
        std::array<RouteControls, 4> routes;
        std::array<double, 2> phases {};
        std::array<juce::Rectangle<int>, 2> lfoScopes;
        std::array<juce::Rectangle<int>, 4> routeRows;
        std::function<bool (int)> lfoUsedElsewhere;
        bool fadeLfos = false;

        const juce::Colour panel { pui::panel }, panelHi { pui::panelHi }, line { pui::line };
        const juce::Colour text { pui::text }, dim { pui::dim }, faint { pui::faint };
        const juce::Colour accent { pui::accent }, accent2 { pui::accent2 };
    };
}
