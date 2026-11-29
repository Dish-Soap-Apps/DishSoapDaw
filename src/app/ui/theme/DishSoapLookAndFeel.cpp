#include "DishSoapLookAndFeel.h"
#include "Tokens.h"
#include <cmath>

namespace dishsoap
{
    using namespace juce;

    DishSoapLookAndFeel::DishSoapLookAndFeel()
    {
        refreshColours();
    }

    void DishSoapLookAndFeel::refreshColours()
    {
        namespace c = theme::colour;

        // Map our (live) tokens onto JUCE's standard colour IDs. Anything we
        // don't draw ourselves still picks up the palette through these.
        setColour (ResizableWindow::backgroundColourId, c::bg);
        setColour (DocumentWindow::textColourId,        c::text);

        setColour (TextButton::buttonColourId,   c::surface3);
        setColour (TextButton::buttonOnColourId, c::accent);
        setColour (TextButton::textColourOffId,  c::text);
        setColour (TextButton::textColourOnId,   c::accentInk);

        setColour (Slider::backgroundColourId,    c::surface3);
        setColour (Slider::trackColourId,         c::accent);
        setColour (Slider::thumbColourId,         c::accent2);
        setColour (Slider::textBoxTextColourId,   c::text);
        setColour (Slider::textBoxOutlineColourId, c::line);

        setColour (Label::textColourId,    c::text);

        setColour (ComboBox::backgroundColourId, c::surface2);
        setColour (ComboBox::textColourId,       c::text);
        setColour (ComboBox::outlineColourId,    c::line);
        setColour (ComboBox::arrowColourId,      c::dim);

        setColour (PopupMenu::backgroundColourId,         c::surface2);
        setColour (PopupMenu::textColourId,               c::text);
        setColour (PopupMenu::highlightedBackgroundColourId, c::accent);
        setColour (PopupMenu::highlightedTextColourId,    c::accentInk);

        setColour (TextEditor::textColourId,       c::text);
        setColour (TextEditor::highlightColourId,  c::accent.withAlpha (0.35f));
        setColour (TextEditor::highlightedTextColourId, c::text);
        setColour (CaretComponent::caretColourId,  c::accent);

        setColour (ToggleButton::textColourId,     c::text);
        setColour (ToggleButton::tickColourId,     c::accent);

        setColour (AlertWindow::backgroundColourId, c::surface);
        setColour (AlertWindow::textColourId,       c::text);
        setColour (AlertWindow::outlineColourId,    c::line);

        setColour (TooltipWindow::backgroundColourId, c::surface2);
        setColour (TooltipWindow::textColourId,       c::text);
        setColour (TooltipWindow::outlineColourId,    c::line);

        // Slider drag bubbles (BubbleComponent draws the popup value readout).
        setColour (BubbleComponent::backgroundColourId, c::surface2);
        setColour (BubbleComponent::outlineColourId,    c::line);
    }

    // Shared tooltip text layout so bounds + paint always agree on metrics.
    static TextLayout layoutTooltipText (const String& text)
    {
        AttributedString s;
        s.setJustification (Justification::centredLeft);
        s.append (text, theme::type::ui (12.0f), theme::colour::text);
        TextLayout tl;
        tl.createLayout (s, 320.0f);
        return tl;
    }

    void DishSoapLookAndFeel::drawButtonBackground (Graphics& g, Button& b,
                                                  const Colour& backgroundColour,
                                                  bool isHighlighted, bool isDown)
    {
        namespace c = theme::colour;
        const bool enabled = b.isEnabled();
        isHighlighted = isHighlighted && enabled;
        isDown = isDown && enabled;
        if (! enabled)
            g.beginTransparencyLayer (0.42f);

        const auto bounds = b.getLocalBounds().toFloat().reduced (0.5f);
        const auto r = jmin (theme::radius::md, bounds.getHeight() * 0.25f);
        const bool active = b.getToggleState();
        const bool softOn = active && usesDefaultOnColour (b);

        // Flat: one solid fill, a hairline when idle, and a faint ink overlay
        // for hover/press (an overlay reads on light and dark themes alike,
        // where brighter() vanishes on near-white surfaces). A toggled button
        // with no colour of its own gets a soft accent tint rather than a
        // solid slab; buttons that chose an on-colour (record, solo, ...) keep it.
        g.setColour (softOn ? c::surface2.interpolatedWith (c::accent, 0.18f) : backgroundColour);
        g.fillRoundedRectangle (bounds, r);

        if (isDown || isHighlighted)
        {
            g.setColour ((active && ! softOn ? c::accentInk : c::text).withAlpha (isDown ? 0.12f : 0.06f));
            g.fillRoundedRectangle (bounds, r);
        }

        if (softOn)
        {
            g.setColour (c::accent.withAlpha (0.35f));
            g.drawRoundedRectangle (bounds, r, 1.0f);
        }
        else if (! active)
        {
            g.setColour (isHighlighted || isDown ? c::line.brighter (0.15f) : c::line);
            g.drawRoundedRectangle (bounds, r, 1.0f);
        }

        // Keyboard focus must not depend on hover.
        if (enabled && b.hasKeyboardFocus (true))
        {
            g.setColour (c::focusRing);
            g.drawRoundedRectangle (bounds.reduced (1.0f), r - 0.5f, 2.0f);
        }

        if (! enabled)
            g.endTransparencyLayer();
    }

    bool DishSoapLookAndFeel::usesDefaultOnColour (const Button& b)
    {
        return ! b.isColourSpecified (TextButton::buttonOnColourId)
            && ! b.isColourSpecified (TextButton::textColourOnId);
    }

    void DishSoapLookAndFeel::drawButtonText (Graphics& g, TextButton& button, bool, bool)
    {
        const auto font = getTextButtonFont (button, button.getHeight());
        g.setFont (font);

        const bool on = button.getToggleState();
        auto ink = on && usesDefaultOnColour (button)
            ? theme::colour::accent
            : button.findColour (on ? TextButton::textColourOnId : TextButton::textColourOffId);
        g.setColour (ink.withMultipliedAlpha (button.isEnabled() ? 1.0f : 0.5f));

        const int yIndent = jmin (4, button.proportionOfHeight (0.3f));
        const int leftIndent  = textButtonSideInset (font, button.isConnectedOnLeft());
        const int rightIndent = textButtonSideInset (font, button.isConnectedOnRight());
        const int textWidth = button.getWidth() - leftIndent - rightIndent;

        if (textWidth > 0)
            g.drawFittedText (button.getButtonText(),
                              leftIndent, yIndent, textWidth, button.getHeight() - yIndent * 2,
                              Justification::centred, 2);
    }

    // JUCE's default insets assume a pill: half the button's height clear on
    // each side (11 px on a 40 px transport button), which cut short labels
    // like "Loop" to "Lo...". These buttons have radius::md corners.
    int DishSoapLookAndFeel::textButtonSideInset (const Font& font, bool connectedOnThatSide)
    {
        const int corner = roundToInt (theme::radius::md);
        return jmin (roundToInt (font.getHeight() * 0.6f), (connectedOnThatSide ? corner / 2 : corner) + 2);
    }

    int DishSoapLookAndFeel::getTextButtonWidthToFitText (TextButton& button, int buttonHeight)
    {
        const auto font = getTextButtonFont (button, buttonHeight);
        return (int) std::ceil (GlyphArrangement::getStringWidth (font, button.getButtonText()))
             + textButtonSideInset (font, button.isConnectedOnLeft())
             + textButtonSideInset (font, button.isConnectedOnRight()) + 1;
    }

    Font DishSoapLookAndFeel::getTextButtonFont (TextButton&, int buttonHeight)
    {
        // 13 px is the shell's control text. Taller buttons used to grow their
        // label with them (up to 15), which made a 36 px button shout beside the
        // segmented controls and combo boxes next to it.
        return theme::type::ui (jmin (13.0f, (float) buttonHeight * 0.45f));
    }

    Typeface::Ptr DishSoapLookAndFeel::getTypefaceForFont (const Font& font)
    {
        return theme::type::typeface (font.isBold());
    }

    // ── AlertWindow ──────────────────────────────────────────────────────────
    // JUCE lays an alert window's text fields and menus out 22 px tall and
    // offers no setting for it. Every prompt in the app is one of these
    // (rename, tempo, add chord...), so they are grown to a full-size press
    // target here, once, for all of them: each small field is made taller,
    // everything below it moves down by as much, and the window grows to
    // match, keeping its centre.
    static bool hasSmallAlertField (const AlertWindow& alert)
    {
        for (auto* child : alert.getChildren())
            if ((dynamic_cast<const TextEditor*> (child) != nullptr || dynamic_cast<const ComboBox*> (child) != nullptr)
                && child->isVisible() && child->getHeight() < theme::metrics::control)
                return true;
        return false;
    }

    void DishSoapLookAndFeel::enlargePromptFields (Component& alert)
    {
        Array<Component*> inOrder;
        for (auto* child : alert.getChildren())
            if (child->isVisible())
                inOrder.add (child);
        std::stable_sort (inOrder.begin(), inOrder.end(),
                          [] (const Component* a, const Component* b) { return a->getY() < b->getY(); });

        int grown = 0;
        for (auto* child : inOrder)
        {
            child->setTopLeftPosition (child->getX(), child->getY() + grown);
            auto* editor = dynamic_cast<TextEditor*> (child);
            const bool field = (editor != nullptr && ! editor->isMultiLine())
                            || dynamic_cast<ComboBox*> (child) != nullptr;
            if (field && child->getHeight() < theme::metrics::control)
            {
                grown += theme::metrics::control - child->getHeight();
                child->setSize (child->getWidth(), theme::metrics::control);
                if (editor != nullptr)
                    editor->setJustification (Justification::centredLeft);
            }
        }
        if (grown > 0)
            alert.setBounds (alert.getBounds().withSizeKeepingCentre (alert.getWidth(), alert.getHeight() + grown));
    }

    void DishSoapLookAndFeel::drawAlertBox (Graphics& g, AlertWindow& alert,
                                            const Rectangle<int>& textArea,
                                            TextLayout& layout)
    {
        namespace c = theme::colour;

        // First paint (and any later re-layout JUCE does): grow the fields.
        // After this paint has finished, not inside it.
        if (hasSmallAlertField (alert))
            MessageManager::callAsync ([safe = Component::SafePointer<AlertWindow> (&alert)]
            {
                if (safe != nullptr && hasSmallAlertField (*safe))
                    enlargePromptFields (*safe);
            });
        auto b = alert.getLocalBounds().toFloat().reduced (0.5f);

        g.setColour (c::surface);
        g.fillRoundedRectangle (b, theme::radius::lg);
        g.setColour (c::line);
        g.drawRoundedRectangle (b, theme::radius::lg, 1.0f);

        layout.draw (g, textArea.toFloat());
    }

    Font DishSoapLookAndFeel::getAlertWindowTitleFont()   { return theme::type::heading(); }
    Font DishSoapLookAndFeel::getAlertWindowMessageFont() { return theme::type::ui (13.0f); }
    Font DishSoapLookAndFeel::getAlertWindowFont()        { return theme::type::ui (13.0f); }

    // ── Tooltip ──────────────────────────────────────────────────────────────
    Rectangle<int> DishSoapLookAndFeel::getTooltipBounds (const String& tipText,
                                                          Point<int> screenPos,
                                                          Rectangle<int> parentArea)
    {
        const auto tl = layoutTooltipText (tipText);
        const int w = (int) (tl.getWidth() + 16.0f);
        const int h = (int) (tl.getHeight() + 12.0f);

        return Rectangle<int> (screenPos.x > parentArea.getCentreX() ? screenPos.x - (w + 12)
                                                                     : screenPos.x + 24,
                               screenPos.y > parentArea.getCentreY() ? screenPos.y - (h + 6)
                                                                     : screenPos.y + 6,
                               w, h).constrainedWithin (parentArea);
    }

    void DishSoapLookAndFeel::drawTooltip (Graphics& g, const String& text,
                                           int width, int height)
    {
        namespace c = theme::colour;
        auto b = Rectangle<float> (0.0f, 0.0f, (float) width, (float) height).reduced (0.5f);

        g.setColour (c::surface2);
        g.fillRoundedRectangle (b, theme::radius::sm);
        g.setColour (c::line);
        g.drawRoundedRectangle (b, theme::radius::sm, 1.0f);

        layoutTooltipText (text).draw (g, b.reduced (7.0f, 5.0f));
    }

    // ── Slider drag bubbles ──────────────────────────────────────────────────
    Font DishSoapLookAndFeel::getSliderPopupFont (Slider&)
    {
        return theme::type::mono (12.0f);
    }

    int DishSoapLookAndFeel::getSliderPopupPlacement (Slider& s)
    {
        // Vertical faders read best with the value beside them; everything else
        // above the control.
        return s.isVertical() ? BubbleComponent::right : BubbleComponent::above;
    }

    // ── ScrollBar ────────────────────────────────────────────────────────────
    void DishSoapLookAndFeel::drawScrollbar (Graphics& g, ScrollBar& bar, int x, int y,
                                             int width, int height, bool vertical,
                                             int thumbStart, int thumbSize,
                                             bool isMouseOver, bool isMouseDown)
    {
        namespace c = theme::colour;

        // No track chrome: just a slim rounded thumb that firms up on hover.
        // (A per-component track colour is still honoured if one was set.)
        auto trackCol = bar.findColour (ScrollBar::trackColourId);
        if (! trackCol.isTransparent())
        {
            g.setColour (trackCol);
            g.fillRect (x, y, width, height);
        }

        if (thumbSize <= 0)
            return;

        const float inset = isMouseOver || isMouseDown ? 2.0f : 3.0f;
        auto thumb = vertical
            ? Rectangle<float> ((float) x + inset, (float) thumbStart + 1.0f,
                                (float) width - inset * 2.0f, (float) thumbSize - 2.0f)
            : Rectangle<float> ((float) thumbStart + 1.0f, (float) y + inset,
                                (float) thumbSize - 2.0f, (float) height - inset * 2.0f);

        auto thumbCol = bar.findColour (ScrollBar::thumbColourId);
        if (thumbCol.isTransparent())
            thumbCol = c::dim.withAlpha (isMouseDown ? 0.60f : isMouseOver ? 0.45f : 0.28f);

        g.setColour (thumbCol);
        g.fillRoundedRectangle (thumb, jmin (thumb.getWidth(), thumb.getHeight()) * 0.5f);
    }

    // ── Tabs (underline indicator) ───────────────────────────────────────────
    void DishSoapLookAndFeel::drawTabButton (TabBarButton& button, Graphics& g,
                                             bool isMouseOver, bool /*isMouseDown*/)
    {
        namespace c = theme::colour;
        auto area = button.getLocalBounds().toFloat();
        const bool front = button.isFrontTab();

        g.setColour (front ? c::text : isMouseOver ? c::text.withAlpha (0.8f) : c::dim);
        g.setFont (theme::type::ui (13.0f, front));
        g.drawText (button.getButtonText(), area.toNearestInt(), Justification::centred, true);

        if (front)
        {
            // A 2px accent underline is the active indicator.
            auto line = area.removeFromBottom (2.0f).reduced (10.0f, 0.0f);
            g.setColour (c::accent);
            g.fillRoundedRectangle (line, 1.0f);
        }
    }

    int DishSoapLookAndFeel::getTabButtonBestWidth (TabBarButton& button, int /*tabDepth*/)
    {
        return (int) GlyphArrangement::getStringWidth (theme::type::ui (13.0f, true),
                                                       button.getButtonText()) + 32;
    }

    void DishSoapLookAndFeel::drawTabAreaBehindFrontButton (TabbedButtonBar&, Graphics& g,
                                                            int w, int h)
    {
        // A single hairline under the whole tab strip; the underline indicator
        // (drawTabButton) marks the active tab.
        g.setColour (theme::colour::lineSoft);
        g.fillRect (0, h - 1, w, 1);
    }

    // ── TextEditor ───────────────────────────────────────────────────────────
    void DishSoapLookAndFeel::fillTextEditorBackground (Graphics& g, int width, int height,
                                                        TextEditor& te)
    {
        namespace c = theme::colour;
        auto set = te.findColour (TextEditor::backgroundColourId);
        // Honour an explicit per-component background; default to surface2.
        const auto bg = set.isTransparent() ? c::bg : set;
        g.setColour (bg);
        g.fillRoundedRectangle (Rectangle<float> (0.0f, 0.0f, (float) width, (float) height)
                                    .reduced (0.5f), theme::radius::md);
    }

    void DishSoapLookAndFeel::drawTextEditorOutline (Graphics& g, int width, int height,
                                                     TextEditor& te)
    {
        namespace c = theme::colour;
        auto b = Rectangle<float> (0.0f, 0.0f, (float) width, (float) height).reduced (0.5f);
        const float r = theme::radius::md;

        if (te.hasKeyboardFocus (true) && ! te.isReadOnly())
        {
            g.setColour (c::accent);
            g.drawRoundedRectangle (b, r, 1.0f);
        }
        else
        {
            g.setColour (c::line);
            g.drawRoundedRectangle (b, r, 1.0f);
        }
    }

    // ── ToggleButton ─────────────────────────────────────────────────────────
    void DishSoapLookAndFeel::drawToggleButton (Graphics& g, ToggleButton& b,
                                                bool isHighlighted, bool isDown)
    {
        namespace c = theme::colour;
        const bool enabled = b.isEnabled();
        isHighlighted = isHighlighted && enabled;
        isDown = isDown && enabled;
        const bool on = b.getToggleState();
        const float boxSize = jmin (16.0f, (float) b.getHeight() - 4.0f);
        auto box = Rectangle<float> (2.0f, ((float) b.getHeight() - boxSize) * 0.5f,
                                     boxSize, boxSize);

        // Rounded checkbox: accent-filled when on, outlined when off. Disabled
        // controls keep their state legible without looking interactive.
        if (! enabled)
            g.beginTransparencyLayer (0.42f);

        if (on)
        {
            g.setColour (isDown ? c::accent.brighter (0.15f) : c::accent);
            g.fillRoundedRectangle (box, 4.0f);

            Path tick;
            const float cx = box.getCentreX(), cy = box.getCentreY();
            tick.startNewSubPath (cx - 3.6f, cy + 0.2f);
            tick.lineTo (cx - 1.0f, cy + 2.8f);
            tick.lineTo (cx + 3.8f, cy - 2.8f);
            g.setColour (c::accentInk);
            g.strokePath (tick, PathStrokeType (1.9f, PathStrokeType::curved,
                                                PathStrokeType::rounded));
        }
        else
        {
            g.setColour (c::surface3);
            g.fillRoundedRectangle (box, 4.0f);
            if (isHighlighted || isDown)
            {
                g.setColour (c::accent.withAlpha (isDown ? 0.25f : 0.12f));
                g.fillRoundedRectangle (box, 4.0f);
            }
            g.setColour (isHighlighted ? c::accent.withAlpha (0.65f) : c::line);
            g.drawRoundedRectangle (box.reduced (0.5f), 4.0f, 1.0f);
        }

        if (! enabled)
            g.endTransparencyLayer();

        g.setColour (enabled ? c::text : c::textDisabled);
        g.setFont (theme::type::ui (jmin (13.0f, (float) b.getHeight() * 0.55f)));
        g.drawText (b.getButtonText(),
                    b.getLocalBounds().withTrimmedLeft ((int) boxSize + 8),
                    Justification::centredLeft, true);

        if (enabled && b.hasKeyboardFocus (true))
        {
            g.setColour (c::focusRing);
            g.drawRoundedRectangle (b.getLocalBounds().toFloat().reduced (0.75f),
                                    theme::radius::sm, 2.0f);
        }
    }

    // ── ComboBox ─────────────────────────────────────────────────────────────
    void DishSoapLookAndFeel::drawComboBox (Graphics& g, int width, int height, bool,
                                            int, int, int, int, ComboBox& box)
    {
        namespace c = theme::colour;
        auto b = Rectangle<float> (0.0f, 0.0f, (float) width, (float) height).reduced (0.5f);
        const float r = theme::radius::md;

        g.setColour (c::surface2);
        g.fillRoundedRectangle (b, r);
        if (box.isMouseOver (true) || box.isPopupActive())
        {
            g.setColour (c::text.withAlpha (0.05f));
            g.fillRoundedRectangle (b, r);
        }
        g.setColour (box.isPopupActive() ? c::accent : c::line);
        g.drawRoundedRectangle (b, r, 1.0f);

        // Chevron glyph on the right (replaces the boxy default arrow button).
        auto zone = b.removeFromRight ((float) jmin (height, 22));
        const float cx = zone.getCentreX(), cy = zone.getCentreY();
        Path chevron;
        chevron.startNewSubPath (cx - 3.5f, cy - 1.8f);
        chevron.lineTo (cx, cy + 2.0f);
        chevron.lineTo (cx + 3.5f, cy - 1.8f);
        g.setColour (box.isEnabled() ? c::dim : c::textDisabled);
        g.strokePath (chevron, PathStrokeType (1.6f, PathStrokeType::curved,
                                               PathStrokeType::rounded));
    }

    Font DishSoapLookAndFeel::getComboBoxFont (ComboBox& box)
    {
        return comboBoxFontForHeight (box.getHeight());
    }

    Font DishSoapLookAndFeel::comboBoxFontForHeight (int height)
    {
        // Scales with the control like buttons do, capped at heading size.
        return theme::type::ui (jmin (13.0f, (float) height * 0.5f));
    }

    void DishSoapLookAndFeel::positionComboBoxText (ComboBox& box, Label& label)
    {
        label.setBounds (comboBoxTextLeft, 1, box.getWidth() - comboBoxArrowZone, box.getHeight() - 2);
        label.setFont (getComboBoxFont (box));
    }

    int DishSoapLookAndFeel::comboBoxWidthToFitText (const String& text, int height)
    {
        // The text box sits comboBoxTextLeft in and stops comboBoxArrowZone
        // short of the right edge; inside it the Label keeps its default
        // 5 px border on each side.
        constexpr int labelBorders = 10;
        return (int) std::ceil (GlyphArrangement::getStringWidth (comboBoxFontForHeight (height), text))
             + labelBorders + comboBoxArrowZone;
    }

    // ── PopupMenu ────────────────────────────────────────────────────────────
    void DishSoapLookAndFeel::drawPopupMenuBackground (Graphics& g, int width, int height)
    {
        namespace c = theme::colour;
        // Rectangular (rounded corners on a popup window risk corner artifacts);
        // the polish lives in the border + the rounded item highlights.
        g.fillAll (c::surface2);
        g.setColour (c::line);
        g.drawRect (Rectangle<int> (0, 0, width, height), 1);
    }

    void DishSoapLookAndFeel::drawPopupMenuItem (Graphics& g, const Rectangle<int>& area,
                                                 bool isSeparator, bool isActive,
                                                 bool isHighlighted, bool isTicked,
                                                 bool hasSubMenu, const String& text,
                                                 const String& shortcutKeyText,
                                                 const Drawable* /*icon*/,
                                                 const Colour* textColourOverride)
    {
        namespace c = theme::colour;

        if (isSeparator)
        {
            auto line = area.reduced (10, 0).toFloat();
            g.setColour (c::line);
            g.fillRect (line.getX(), line.getCentreY() - 0.5f, line.getWidth(), 1.0f);
            return;
        }

        auto r = area.toFloat().reduced (3.0f, 1.0f);

        if (isHighlighted && isActive)
        {
            g.setColour (c::accent.withAlpha (0.16f));
            g.fillRoundedRectangle (r, theme::radius::sm);
        }

        const auto ink = ! isActive ? c::textDisabled
                       : textColourOverride != nullptr ? *textColourOverride
                       : c::text;

        // Tick: a small accent check in the left gutter.
        if (isTicked)
        {
            const float cx = r.getX() + 11.0f, cy = r.getCentreY();
            Path tick;
            tick.startNewSubPath (cx - 3.5f, cy);
            tick.lineTo (cx - 1.0f, cy + 2.8f);
            tick.lineTo (cx + 3.8f, cy - 3.0f);
            g.setColour (c::accent);
            g.strokePath (tick, PathStrokeType (1.8f, PathStrokeType::curved,
                                                PathStrokeType::rounded));
        }

        // Submenu chevron on the right.
        if (hasSubMenu)
        {
            const float cx = r.getRight() - 12.0f, cy = r.getCentreY();
            Path arrow;
            arrow.startNewSubPath (cx - 1.8f, cy - 3.5f);
            arrow.lineTo (cx + 2.0f, cy);
            arrow.lineTo (cx - 1.8f, cy + 3.5f);
            g.setColour (c::dim);
            g.strokePath (arrow, PathStrokeType (1.6f, PathStrokeType::curved,
                                                 PathStrokeType::rounded));
        }

        auto textArea = r.reduced (0.0f, 1.0f).withTrimmedLeft (22.0f)
                                              .withTrimmedRight (hasSubMenu ? 20.0f : 8.0f);
        g.setColour (ink);
        g.setFont (getPopupMenuFont());
        g.drawText (text, textArea.toNearestInt(), Justification::centredLeft, true);

        if (shortcutKeyText.isNotEmpty())
        {
            g.setColour (c::dim);
            g.setFont (theme::type::caption());
            g.drawText (shortcutKeyText,
                        r.withTrimmedRight (10.0f).toNearestInt(),
                        Justification::centredRight, true);
        }
    }

    Font DishSoapLookAndFeel::getPopupMenuFont()
    {
        return theme::type::ui (13.0f);
    }

    void DishSoapLookAndFeel::getIdealPopupMenuItemSize (const String& text, bool isSeparator,
                                                         int standardMenuItemHeight,
                                                         int& idealWidth, int& idealHeight)
    {
        if (isSeparator)
        {
            idealWidth = 60;
            idealHeight = 9;
            return;
        }
        // A full-size press target, whatever height the menu's owner asked for.
        idealHeight = jmax (theme::metrics::control, standardMenuItemHeight);
        idealWidth  = (int) GlyphArrangement::getStringWidth (getPopupMenuFont(), text) + 54;
    }

    void DishSoapLookAndFeel::drawRotarySlider (Graphics& g, int x, int y, int w, int h,
                                                float pos, float startAngle, float endAngle,
                                                Slider& s)
    {
        namespace c = theme::colour;
        auto bounds = Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (2.0f);
        const float size = jmin (bounds.getWidth(), bounds.getHeight());
        const float stroke = jlimit (2.0f, 3.5f, size * 0.09f);
        const float r   = size * 0.5f - stroke * 0.5f;
        const auto  ctr = bounds.getCentre();
        const float angle = startAngle + pos * (endAngle - startAngle);

        // Tint = the track colour if the caller set it, else the accent.
        const auto setFill = s.findColour (Slider::rotarySliderFillColourId);
        const auto tint = setFill.isTransparent() ? c::accent : setFill;

        // Bipolar controls (a range symmetric around zero, e.g. pan) fill from
        // the centre detent; everything else fills from the start of travel.
        const bool bipolar = s.getMinimum() < 0.0 && std::abs (s.getMinimum() + s.getMaximum()) < 1.0e-6;
        const float from = bipolar ? startAngle + 0.5f * (endAngle - startAngle) : startAngle;

        Path track;
        track.addCentredArc (ctr.x, ctr.y, r, r, 0.0f, startAngle, endAngle, true);
        // A knob that sits on a raised card can name its own track colour, so
        // the unlit part of its arc does not vanish into the card.
        const auto rest = s.isColourSpecified (Slider::rotarySliderOutlineColourId)
                              ? s.findColour (Slider::rotarySliderOutlineColourId) : c::surface3;
        g.setColour (s.isMouseOverOrDragging() ? rest.brighter (0.12f) : rest);
        g.strokePath (track, PathStrokeType (stroke, PathStrokeType::curved, PathStrokeType::rounded));

        if (std::abs (angle - from) > 0.001f)
        {
            Path value;
            value.addCentredArc (ctr.x, ctr.y, r, r, 0.0f, jmin (from, angle), jmax (from, angle), true);
            g.setColour (tint);
            g.strokePath (value, PathStrokeType (stroke, PathStrokeType::curved, PathStrokeType::rounded));
        }

        // Pointer from inside the arc toward the value.
        const float x0 = ctr.x + std::sin (angle) * (r * 0.25f);
        const float y0 = ctr.y - std::cos (angle) * (r * 0.25f);
        const float x1 = ctr.x + std::sin (angle) * (r - stroke);
        const float y1 = ctr.y - std::cos (angle) * (r - stroke);
        g.setColour (c::text);
        g.drawLine (x0, y0, x1, y1, 1.6f);
    }

    void DishSoapLookAndFeel::drawLinearSlider (Graphics& g, int x, int y, int w, int h,
                                                float sliderPos, float minPos, float maxPos,
                                                Slider::SliderStyle style, Slider& s)
    {
        namespace c = theme::colour;
        const bool hot = s.isMouseOverOrDragging();

        // Horizontal sliders: a 4px track, a neutral value fill and a plain
        // round thumb. Colour is saved for state, not for every slider.
        if (style == Slider::LinearHorizontal)
        {
            const float cy = (float) y + (float) h * 0.5f;
            const float th = 4.0f;
            auto track = Rectangle<float> ((float) x, cy - th * 0.5f, (float) w, th);
            g.setColour (c::surface3);
            g.fillRoundedRectangle (track, th * 0.5f);

            if (sliderPos > track.getX() + 0.5f)
            {
                g.setColour (hot ? c::text.withAlpha (0.75f) : c::dim);
                g.fillRoundedRectangle (track.withRight (sliderPos), th * 0.5f);
            }

            const float r = 6.0f;
            auto thumb = Rectangle<float> (sliderPos - r, cy - r, r * 2.0f, r * 2.0f);
            g.setColour (c::shadowSm);
            g.fillEllipse (thumb.translated (0.0f, 1.0f));
            g.setColour (c::text);
            g.fillEllipse (thumb);
            return;
        }

        if (style != Slider::LinearVertical)
        {
            LookAndFeel_V4::drawLinearSlider (g, x, y, w, h, sliderPos, minPos, maxPos, style, s);
            return;
        }

        // Vertical fader: a slim groove and a flat rectangular cap.
        const float cx = (float) x + (float) w * 0.5f;
        auto track = Rectangle<float> (cx - 2.0f, (float) y, 4.0f, (float) h);
        g.setColour (c::surface3);
        g.fillRoundedRectangle (track, 2.0f);
        g.setColour (c::dim.withAlpha (0.35f));
        g.fillRoundedRectangle (track.withTop (sliderPos), 2.0f);

        auto thumb = Rectangle<float> (cx - 11.0f, sliderPos - 5.0f, 22.0f, 10.0f);
        g.setColour (c::shadowSm);
        g.fillRoundedRectangle (thumb.translated (0.0f, 1.0f), 3.0f);
        g.setColour (hot ? c::text : c::dim);
        g.fillRoundedRectangle (thumb, 3.0f);
        g.setColour (c::bg.withAlpha (0.55f));
        g.fillRect (thumb.getX() + 4.0f, thumb.getCentreY() - 0.5f, thumb.getWidth() - 8.0f, 1.0f);
    }
}
