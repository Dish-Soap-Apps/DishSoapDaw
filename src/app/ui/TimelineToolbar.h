#pragma once

#include <functional>
#include <juce_gui_basics/juce_gui_basics.h>

#include "SegmentedControl.h"
#include "ShellButton.h"
#include "theme/Tokens.h"

namespace dishsoap
{
    // The bar above the timeline: the edit tools, snap, follow and zoom. These
    // act on the timeline, so they sit with it rather than in the top bar, and
    // every one is a full-size press target.
    //
    // The snap and follow controls are the timeline's own (their state and
    // menus live there); this bar only gives them a place to sit.
    class TimelineToolbar : public juce::Component
    {
    public:
        std::function<void (int)> onToolChange;   // 0 Select, 1 Cut, 2 Pen, 3 Erase, 4 Mute
        std::function<void()>     onZoomIn, onZoomOut;
        std::function<void()>     onMore;         // the timeline's More menu

        TimelineToolbar (juce::Component& snapControl, juce::Component& followControl)
            : snap (snapControl), follow (followControl)
        {
            setTitle ("Timeline tools");

            addAndMakeVisible (tools);
            tools.setTitle ("Tool");
            tools.setSegmentsSizedToLabels (true);   // "Cut" needs far less room than "Select"
            tools.setSegmentTooltips (
                { "Select (1) - the normal timeline: drag, trim, fade, marquee",
                  "Cut (2) - click a clip to split it at the pointer",
                  "Pen (3) - press an empty MIDI lane to draw a one-bar clip, or an automation lane to add a point",
                  "Erase (4) - press a clip to delete it, or an automation point to remove it",
                  "Mute (5) - click a clip to mute or unmute it" });
            tools.onChange = [this] (int i) { if (onToolChange) onToolChange (i); };

            addAndMakeVisible (snap);
            addAndMakeVisible (follow);

            addAndMakeVisible (more);
            more.setIcon (juce::Drawable::parseSVGPath ("M5 12h.01M12 12h.01M19 12h.01"));
            more.setTitle ("More timeline options");
            more.setTooltip ("What dragging does on the ruler and on a clip, follow mode, "
                             "markers and tempo, and adding a chord");
            more.onClick = [this] { if (onMore) onMore(); };

            addAndMakeVisible (zoomOut);
            zoomOut.setIcon (juce::Drawable::parseSVGPath ("M5 12h14"));
            zoomOut.setTitle ("Zoom out");
            zoomOut.setTooltip ("Zoom out");
            zoomOut.onClick = [this] { if (onZoomOut) onZoomOut(); };

            addAndMakeVisible (zoomIn);
            zoomIn.setIcon (juce::Drawable::parseSVGPath ("M12 5v14M5 12h14"));
            zoomIn.setTitle ("Zoom in");
            zoomIn.setTooltip ("Zoom in");
            zoomIn.onClick = [this] { if (onZoomIn) onZoomIn(); };
        }

        void setToolIndex (int index)   { tools.setSelected (index, false); }

        // The More button names any drag mode that is not the usual one and
        // lights up, so a drag that behaves differently says why.
        void setModeSummary (const juce::String& summary)
        {
            more.setButtonText (summary);
            more.setToggleState (summary.isNotEmpty(), juce::dontSendNotification);
            resized();
        }
        juce::Component& moreAnchor() noexcept   { return more; }

        void paint (juce::Graphics& g) override
        {
            namespace c = theme::colour;
            g.fillAll (c::surface);
            g.setColour (c::line);
            g.fillRect (0, getHeight() - 1, getWidth(), 1);
        }

        void resized() override
        {
            namespace m = theme::metrics;
            namespace s = theme::space;
            auto r = getLocalBounds().reduced (s::sm, 0)
                         .withSizeKeepingCentre (juce::jmax (0, getWidth() - 2 * s::sm), m::control);

            // Zoom keeps the right edge; the rest fills in from the left.
            zoomIn.setBounds (r.removeFromRight (m::control));
            r.removeFromRight (s::xs);
            zoomOut.setBounds (r.removeFromRight (m::control));
            r.removeFromRight (s::sm);

            tools.setBounds (r.removeFromLeft (juce::jmin (r.getWidth(), tools.fittedWidth (m::control))));
            r.removeFromLeft (s::sm);
            snap.setBounds (r.removeFromLeft (juce::jmin (r.getWidth(), snapWidth)));
            r.removeFromLeft (s::sm);
            follow.setBounds (r.removeFromLeft (juce::jmin (r.getWidth(), followWidth)));
            r.removeFromLeft (s::sm);
            more.setBounds (r.removeFromLeft (juce::jmin (r.getWidth(), more.preferredWidth())));
        }

    private:
        // Fixed, so the bar does not shuffle when the follow mode's name changes.
        static constexpr int snapWidth = 96, followWidth = 104;

        SegmentedControl tools { { "Select", "Cut", "Pen", "Erase", "Mute" } };
        juce::Component& snap;
        juce::Component& follow;
        ShellTextButton zoomOut, zoomIn, more;
    };
}
