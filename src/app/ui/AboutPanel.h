#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "theme/Tokens.h"
#include "theme/BrandArt.h"
#include "ActionButton.h"

#ifndef JUCE_APPLICATION_VERSION_STRING
 #define JUCE_APPLICATION_VERSION_STRING "0.1.0"   // fallback if the app define is absent
#endif

namespace dishsoap
{
    // The About window: credits, the dependencies we build
    // on with their licenses, our own licence, and the usage terms — the
    // attributions an AGPL release must surface.
    class AboutPanel : public juce::Component
    {
    public:
        AboutPanel()
        {
            namespace c = theme::colour;

            logo = brand::icon();

            addAndMakeVisible (title);
            title.setText ("Dish Soap DAW", juce::dontSendNotification);
            title.setFont (theme::type::ui (22.0f, true));
            title.setColour (juce::Label::textColourId, c::text);

            addAndMakeVisible (version);
            version.setText ("Version " JUCE_APPLICATION_VERSION_STRING "  -  development build",
                             juce::dontSendNotification);
            version.setFont (theme::type::mono (12.0f));
            version.setColour (juce::Label::textColourId, c::dim);

            addAndMakeVisible (body);
            body.setMultiLine (true);
            body.setReadOnly (true);
            body.setCaretVisible (false);
            body.setScrollbarsShown (true);
            body.setFont (theme::type::ui (13.0f));
            body.setColour (juce::TextEditor::backgroundColourId, c::surface2);
            body.setColour (juce::TextEditor::textColourId, c::text);
            body.setColour (juce::TextEditor::outlineColourId, c::line);
            body.setText (bodyText(), false);

            addAndMakeVisible (repoButton);
            repoButton.setButtonText ("Visit repository");
            repoButton.onClick = []
                { juce::URL ("https://github.com/Dish-Soap-Apps/DishSoapDaw").launchInDefaultBrowser(); };

            setSize (520, 460);
        }

        void paint (juce::Graphics& g) override
        {
            namespace c = theme::colour;
            theme::chrome::studioBed (g, getLocalBounds().toFloat());

            auto header = getLocalBounds().reduced (theme::space::lg)
                                           .removeFromTop (56).expanded (8, 5).toFloat();
            g.setGradientFill ({ c::surface3.brighter (0.04f), header.getX(), header.getY(),
                                 c::surface2, header.getRight(), header.getY(), false });
            g.fillRoundedRectangle (header, theme::radius::md);
            g.setColour (c::line);
            g.drawRoundedRectangle (header, theme::radius::md, 1.0f);
            g.setGradientFill ({ c::accent2.withAlpha (0.65f), header.getX(), header.getBottom(),
                                 c::accent.withAlpha (0.65f), header.getRight(), header.getBottom(), false });
            g.fillRoundedRectangle (header.getX() + 1.0f, header.getBottom() - 2.0f,
                                    header.getWidth() - 2.0f, 2.0f, 1.0f);
            if (logo != nullptr)
                logo->drawWithin (g, iconBounds, juce::RectanglePlacement::centred, 1.0f);
        }

        void resized() override
        {
            namespace sp = theme::space;
            auto r = getLocalBounds().reduced (sp::lg);

            // Header: the brand mark to the left of the title + version.
            auto header = r.removeFromTop (56);
            iconBounds = header.removeFromLeft (56).toFloat();
            header.removeFromLeft (sp::md);
            header.removeFromTop (sp::xs);
            title.setBounds (header.removeFromTop (30));
            version.setBounds (header.removeFromTop (18));

            r.removeFromTop (sp::md);
            auto bottom = r.removeFromBottom (30);
            repoButton.setBounds (bottom.removeFromLeft (140));
            r.removeFromBottom (sp::sm);
            body.setBounds (r);
        }

    private:
        static juce::String bodyText()
        {
            return
                "An open-source, cross-platform Digital Audio Workstation - multitrack "
                "audio + MIDI, mixing, plugin hosting, and a bundled instrument/effect "
                "suite. Built with C++ and JUCE.\n"
                "\n"
                "COPYRIGHT AND LICENCE\n"
                "Copyright (C) 2026 EpicureofCrayons and contributors.\n"
                "Dish Soap DAW is free software: you may redistribute it and/or modify it "
                "under the GNU Affero General Public License, version 3. This program comes "
                "with no warranty, to the extent permitted by applicable law. See the "
                "bundled LICENSE file, including sections 15-17, for the complete terms.\n"
                "\n"
                "OPEN-SOURCE COMPONENTS\n"
                "  - JUCE 8.0.13  (c) Raw Material Software Limited.\n"
                "      Used under the AGPLv3 (JUCE is dual-licensed AGPLv3 / commercial).\n"
                "  - CLAP 1.2.10  (c) 2021 Alexandre Bique.\n"
                "      MIT License; used by the plugin host and helper processes.\n"
                "  - Ableton Link 4.0  (c) 2016 Ableton AG.\n"
                "      GPLv2 or later; includes standalone Asio under Boost 1.0.\n"
                "  - Signalsmith Stretch and Linear  (c) Signalsmith Audio.\n"
                "      MIT License; used for time-stretch and pitch-shift processing.\n"
                "  - Inter  (c) 2016 The Inter Project Authors, and\n"
                "      Space Mono  (c) 2016 The Space Mono Project Authors.\n"
                "      Embedded UI typefaces under the SIL Open Font License 1.1.\n"
                "  - JUCE includes VST3, FLAC, Ogg/Vorbis, JPEG, PNG, zlib, HarfBuzz,\n"
                "      and SheenBidi code under their respective open-source licenses.\n"
                "  - The bundled plugins (SubSynth, Sampler, DrumMachine, EQ, Spectrogram,\n"
                "      Arp, Chord, Note Filter, Humanize, and the effect suite) are part of\n"
                "      Dish Soap DAW (AGPLv3).\n"
                "\n"
                // Prose paragraphs carry no line breaks of their own: the
                // panel wraps them to its width.
                "Complete versions, copyright notices, and license texts are in the bundled "
                "THIRD_PARTY_NOTICES.md and licenses folder. Source code and build instructions "
                "for each official build are provided with its matching GitHub Release; the "
                "button below opens the public source repository.\n"
                "\n"
                "TRADEMARKS\n"
                "VST is a registered trademark of Steinberg Media Technologies GmbH. Ableton "
                "and Ableton Link are trademarks of Ableton AG. Audio Units and macOS are "
                "trademarks of Apple Inc. Linux is the registered trademark of Linus Torvalds. "
                "Windows is a trademark of the Microsoft group of companies. Dish Soap is not "
                "affiliated with or endorsed by these companies.\n"
                "\n"
                "Made with care for music makers, beginner to pro.";
        }

        std::unique_ptr<juce::Drawable> logo;   // the brand mark, painted in the header
        juce::Rectangle<float> iconBounds;
        juce::Label      title, version;
        juce::TextEditor body;
        ActionButton repoButton { {}, ActionRole::secondary };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AboutPanel)
    };
}
