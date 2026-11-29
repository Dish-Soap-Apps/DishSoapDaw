#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "ui/ChainSpine.h"
#include "ui/theme/DishSoapLookAndFeel.h"
#include "ui/theme/Tokens.h"

namespace
{
    // A Devices panel section heading, as PluginChainPanel sets one up, across
    // a column of the given width (the panel insets its contents by 8 px).
    void makeHeading (juce::Label& label, const juce::String& text, int columnWidth, int y)
    {
        label.setText (text, juce::dontSendNotification);
        label.setFont (dishsoap::theme::type::ui (11.0f, true));
        label.setColour (juce::Label::textColourId, juce::Colours::white);
        label.setBounds (8, y, columnWidth - 16, 18);
    }

    // The box around every pixel the label paints.
    juce::Rectangle<int> paintedBounds (juce::Label& label)
    {
        juce::Image image (juce::Image::ARGB, label.getWidth(), label.getHeight(), true);
        {
            juce::Graphics g (image);
            label.paintEntireComponent (g, false);
        }
        juce::Rectangle<int> painted;
        for (int y = 0; y < image.getHeight(); ++y)
            for (int x = 0; x < image.getWidth(); ++x)
                if (image.getPixelAt (x, y).getAlpha() > 0)
                    painted = painted.isEmpty() ? juce::Rectangle<int> (x, y, 1, 1)
                                                : painted.getUnion ({ x, y, 1, 1 });
        return painted + label.getPosition();
    }
}

TEST_CASE ("The Devices spine knows where a heading's text is drawn", "[chain-spine]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DishSoapLookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    {
        juce::Label heading;
        for (auto* text : { "MIDI effects", "Instrument \xC2\xB7 one per track",
                            "Audio effects \xC2\xB7 drag to reorder" })
        {
            makeHeading (heading, juce::String::fromUTF8 (text), 200, 40);
            const auto measured = dishsoap::chain_spine::labelTextBounds (heading);
            const auto painted = paintedBounds (heading);
            INFO (heading.getText() << ": painted " << painted.toString()
                  << ", measured " << measured.toString());
            REQUIRE_FALSE (painted.isEmpty());
            CHECK (measured.expanded (1.0f).contains (painted.toFloat()));
        }
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("The Devices spine breaks around heading text and buttons it would cross", "[chain-spine]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DishSoapLookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    {
        constexpr float halfWidth = 0.75f, clearance = 3.0f;
        const juce::Range<float> span { 40.0f, 600.0f };

        for (int columnWidth : { 160, 200, 260, 320 })
        {
            INFO ("column width " << columnWidth);
            const float x = columnWidth * 0.5f;   // the spine runs down the middle

            juce::Label midi, instrument, audio;
            makeHeading (midi, "MIDI effects", columnWidth, 80);
            makeHeading (instrument, juce::String::fromUTF8 ("Instrument \xC2\xB7 one per track"), columnWidth, 160);
            makeHeading (audio, juce::String::fromUTF8 ("Audio effects \xC2\xB7 drag to reorder"), columnWidth, 240);

            std::vector<juce::Rectangle<float>> boxes;
            for (auto* label : { &midi, &instrument, &audio })
                boxes.push_back (dishsoap::chain_spine::labelTextBounds (*label));
            // A disabled "+ Instrument" button, see-through, between two headings.
            const juce::Rectangle<float> button { 8.0f, 182.0f, columnWidth - 16.0f, 26.0f };

            std::vector<juce::Rectangle<float>> keepClear { button };
            for (const auto& box : boxes)
                keepClear.push_back (box.expanded (clearance));
            const auto pieces = dishsoap::chain_spine::segments (span, x, halfWidth, keepClear);

            // The pieces run top to bottom without overlapping, inside the span.
            REQUIRE_FALSE (pieces.empty());
            for (size_t i = 0; i < pieces.size(); ++i)
            {
                CHECK (pieces[i].getLength() > 0.0f);
                CHECK (span.contains (pieces[i]));
                if (i > 0)
                    CHECK (pieces[i].getStart() >= pieces[i - 1].getEnd());
            }

            // No piece of the line touches text it passes behind, or the
            // button; text that ends short of the line leaves it whole.
            float covered = 0.0f;
            for (const auto& piece : pieces)
            {
                covered += piece.getLength();
                CHECK_FALSE (juce::Rectangle<float> (x - halfWidth, piece.getStart(), 2.0f * halfWidth,
                                                     piece.getLength()).intersects (button.reduced (0.0f, 0.5f)));
            }
            float gaps = button.getHeight();
            for (const auto& box : boxes)
            {
                const auto line = juce::Rectangle<float> (x - halfWidth, span.getStart(),
                                                          2.0f * halfWidth, span.getLength());
                const bool crosses = box.expanded (clearance).intersects (line);
                INFO ("text " << box.toString() << (crosses ? " crosses" : " misses") << " the line");
                for (const auto& piece : pieces)
                {
                    const auto drawn = juce::Rectangle<float> (x - halfWidth, piece.getStart(),
                                                               2.0f * halfWidth, piece.getLength());
                    CHECK_FALSE (drawn.intersects (box.expanded (clearance - 0.5f)));
                }
                if (crosses)
                    gaps += box.expanded (clearance).getHeight();
            }
            CHECK (covered == Catch::Approx (span.getLength() - gaps));
        }

        // In the default 200 px column the instrument heading reaches the line
        // and MIDI effects stops short of it.
        juce::Label midi, instrument;
        makeHeading (midi, "MIDI effects", 200, 80);
        makeHeading (instrument, juce::String::fromUTF8 ("Instrument \xC2\xB7 one per track"), 200, 160);
        CHECK (dishsoap::chain_spine::labelTextBounds (midi).getRight() < 100.0f - 3.0f);
        CHECK (dishsoap::chain_spine::labelTextBounds (instrument).getRight() > 100.0f + 3.0f);
        CHECK (dishsoap::chain_spine::segments (span, 100.0f, halfWidth,
                   { dishsoap::chain_spine::labelTextBounds (midi).expanded (clearance) }).size() == 1);
        CHECK (dishsoap::chain_spine::segments (span, 100.0f, halfWidth,
                   { dishsoap::chain_spine::labelTextBounds (instrument).expanded (clearance) }).size() == 2);
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
