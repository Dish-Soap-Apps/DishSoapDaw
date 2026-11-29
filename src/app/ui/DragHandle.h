#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "theme/Tokens.h"

namespace dishsoap
{
    // A thin draggable divider that sits between two shell panels. It doesn't
    // know what it resizes — it just reports incremental pixel deltas along its
    // axis and a double-click, and the owner (MainComponent) decides what those
    // mean. A "horizontal" handle is a vertical bar you drag left/right (resizes
    // side panels); a "vertical" handle is a horizontal bar you drag up/down
    // (resizes the bottom dock).
    class DragHandle : public juce::Component
    {
    public:
        enum class Axis { horizontal, vertical };

        explicit DragHandle (Axis a) : axis (a)
        {
            setWantsKeyboardFocus (true);
            setTitle (a == Axis::horizontal ? "Panel width divider" : "Panel height divider");
            setDescription ("Use arrow keys to resize; press Return to collapse or restore.");
            setMouseCursor (a == Axis::horizontal ? juce::MouseCursor::LeftRightResizeCursor
                                                  : juce::MouseCursor::UpDownResizeCursor);
        }

        std::function<void (int)> onDrag;     // pixels since the last event (+ = right / down)
        std::function<void()>     onToggle;   // double-click — owner collapses/restores
        std::function<void()>     onRelease;  // drag ended — a good point to persist the size

        void mouseDown (const juce::MouseEvent& e) override { last = pos (e); }
        void mouseDrag (const juce::MouseEvent& e) override
        {
            const int p = pos (e);
            if (onDrag) onDrag (p - last);
            last = p;
        }
        void mouseUp (const juce::MouseEvent&) override { if (onRelease) onRelease(); }
        void mouseDoubleClick (const juce::MouseEvent&) override { if (onToggle) onToggle(); }

        void mouseEnter (const juce::MouseEvent&) override { hot = true;  repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hot = false; repaint(); }

        bool keyPressed (const juce::KeyPress& key) override
        {
            int delta = 0;
            if (axis == Axis::horizontal)
            {
                if (key == juce::KeyPress::leftKey)  delta = -8;
                if (key == juce::KeyPress::rightKey) delta =  8;
            }
            else
            {
                if (key == juce::KeyPress::upKey)   delta = -8;
                if (key == juce::KeyPress::downKey) delta =  8;
            }
            if (delta != 0)
            {
                if (onDrag) onDrag (delta);
                if (onRelease) onRelease();
                return true;
            }
            if (key == juce::KeyPress::returnKey && onToggle)
            {
                onToggle();
                return true;
            }
            return false;
        }

        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
        {
            juce::AccessibilityActions actions;
            actions.addAction (juce::AccessibilityActionType::press,
                               [this] { if (onToggle) onToggle(); });
            actions.addAction (juce::AccessibilityActionType::focus,
                               [this] { grabKeyboardFocus(); });
            return std::make_unique<juce::AccessibilityHandler> (
                *this, juce::AccessibilityRole::button, std::move (actions));
        }

        void paint (juce::Graphics& g) override
        {
            namespace c = theme::colour;
            auto b = getLocalBounds().toFloat();
            // A crisp hairline down the centre (not a faint full-width wash) so
            // panels read as distinct regions; thicker + accent on hover.
            const bool active = hot || hasKeyboardFocus (true);
            const juce::Colour col = active ? c::accent : c::text.withAlpha (0.12f);
            const float t = active ? 2.0f : 1.0f;
            if (axis == Axis::horizontal)   // vertical bar (side-panel divider)
                g.setColour (col), g.fillRect (b.getCentreX() - t * 0.5f, b.getY(), t, b.getHeight());
            else                            // horizontal bar (dock divider)
                g.setColour (col), g.fillRect (b.getX(), b.getCentreY() - t * 0.5f, b.getWidth(), t);

            // Three grip dots at the centre make the handle discoverable even
            // before hover (the classic "you can grab this" affordance).
            g.setColour (active ? c::accent : c::text.withAlpha (0.30f));
            const float d = 2.5f, gap = 5.0f;
            for (int i = -1; i <= 1; ++i)
            {
                const float off = (float) i * gap;
                if (axis == Axis::horizontal)
                    g.fillEllipse (b.getCentreX() - d * 0.5f, b.getCentreY() + off - d * 0.5f, d, d);
                else
                    g.fillEllipse (b.getCentreX() + off - d * 0.5f, b.getCentreY() - d * 0.5f, d, d);
            }
            if (hasKeyboardFocus (true))
            {
                g.setColour (c::focusRing);
                g.drawRect (b.reduced (0.5f), 1.5f);
            }
        }

        void focusGained (juce::Component::FocusChangeType) override { repaint(); }
        void focusLost   (juce::Component::FocusChangeType) override { repaint(); }

    private:
        // Track in screen space so deltas stay correct even as our own bounds move.
        int pos (const juce::MouseEvent& e) const
        {
            return axis == Axis::horizontal ? e.getScreenX() : e.getScreenY();
        }

        Axis axis;
        int  last = 0;
        bool hot = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DragHandle)
    };
}
