#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace dishsoap
{
    // App-wide LookAndFeel. A LookAndFeel in JUCE is the object every Component
    // asks "how do I draw a button / slider / window background?" — so setting
    // one here themes the whole UI from our design tokens in one place.
    class DishSoapLookAndFeel : public juce::LookAndFeel_V4
    {
    public:
        DishSoapLookAndFeel();

        // Re-map the (now live) theme tokens onto JUCE's colour IDs. Called once
        // at construction and again whenever the theme changes at runtime.
        void refreshColours();

        // Buttons: flat fill, hairline border, faint hover overlay.
        void drawButtonBackground (juce::Graphics&, juce::Button&,
                                   const juce::Colour& backgroundColour,
                                   bool shouldDrawButtonAsHighlighted,
                                   bool shouldDrawButtonAsDown) override;

        juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
        void drawButtonText (juce::Graphics&, juce::TextButton&,
                             bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;
        // The label plus both side insets: the width that shows it whole.
        int getTextButtonWidthToFitText (juce::TextButton&, int buttonHeight) override;

        // Room kept clear between a text button's edge and its label: the
        // corner radius and a little air, less on a side joined to a neighbour.
        static int textButtonSideInset (const juce::Font&, bool connectedOnThatSide);

        // True when a button relies on the theme's on-colour (it set neither its
        // own buttonOnColourId nor textColourOnId): those toggle to a soft
        // accent tint; buttons with their own on-colour keep a solid fill.
        static bool usesDefaultOnColour (const juce::Button&);

        // Knobs + faders: an arc knob that fills from the start (or from the
        // centre for bipolar ranges), a neutral horizontal slider, and a slim
        // vertical fader with a flat cap. Other linear styles fall back to the
        // JUCE default.
        void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h,
                               float sliderPos, float startAngle, float endAngle,
                               juce::Slider&) override;
        void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h,
                               float sliderPos, float minSliderPos, float maxSliderPos,
                               juce::Slider::SliderStyle, juce::Slider&) override;

        // Hand every default JUCE component our embedded Inter, so the
        // whole app uses the bundled face — not just widgets that call
        // theme::type explicitly. (Components that set a Space Mono font keep it,
        // since that font already carries its own typeface.)
        juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;

        // ComboBox: rounded token-driven box with a custom chevron (replaces the
        // default JUCE arrow-button look).
        void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown,
                           int buttonX, int buttonY, int buttonW, int buttonH,
                           juce::ComboBox&) override;
        juce::Font getComboBoxFont (juce::ComboBox&) override;
        void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
        static juce::Font comboBoxFontForHeight (int height);
        // The box width that shows `text` whole at this height.
        static int comboBoxWidthToFitText (const juce::String& text, int height);
        static constexpr int comboBoxTextLeft = 8, comboBoxArrowZone = 30;

        // PopupMenu: themed background, rounded hover highlight, custom
        // tick/submenu glyphs, comfortable item heights.
        void drawPopupMenuBackground (juce::Graphics&, int width, int height) override;
        void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>& area,
                                bool isSeparator, bool isActive, bool isHighlighted,
                                bool isTicked, bool hasSubMenu, const juce::String& text,
                                const juce::String& shortcutKeyText,
                                const juce::Drawable* icon,
                                const juce::Colour* textColour) override;
        juce::Font getPopupMenuFont() override;
        void getIdealPopupMenuItemSize (const juce::String& text, bool isSeparator,
                                        int standardMenuItemHeight,
                                        int& idealWidth, int& idealHeight) override;

        // TextEditor: rounded field with a focus ring (search box, rename fields,
        // dialogs) — replaces the flat default box.
        void fillTextEditorBackground (juce::Graphics&, int width, int height,
                                       juce::TextEditor&) override;
        void drawTextEditorOutline (juce::Graphics&, int width, int height,
                                    juce::TextEditor&) override;

        // ToggleButton: drawn rounded checkbox + accent tick (replaces the JUCE
        // ticky-box).
        void drawToggleButton (juce::Graphics&, juce::ToggleButton&,
                               bool shouldDrawButtonAsHighlighted,
                               bool shouldDrawButtonAsDown) override;

        // ScrollBar: rounded thumb, hover brighten, quiet track — replaces the
        // boxy default everywhere (timeline, inspector, lists).
        void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y,
                            int width, int height, bool isScrollbarVertical,
                            int thumbStartPosition, int thumbSize,
                            bool isMouseOver, bool isMouseDown) override;

        // Tabs (Settings): underline-indicator style instead of the default
        // filled tab blocks.
        void drawTabButton (juce::TabBarButton&, juce::Graphics&,
                            bool isMouseOver, bool isMouseDown) override;
        int  getTabButtonBestWidth (juce::TabBarButton&, int tabDepth) override;
        void drawTabAreaBehindFrontButton (juce::TabbedButtonBar&, juce::Graphics&,
                                           int w, int h) override;

        // AlertWindow (rename/preset dialogs): rounded, token-driven chrome.
        // Grows a prompt's text fields and menus to a full-size press target
        // (JUCE lays an alert window's out 22 px tall), moving what is below
        // them down and growing the window to match. drawAlertBox does this
        // for every alert window after its first paint. It takes any
        // component so a test can hand it a stand-in.
        static void enlargePromptFields (juce::Component& prompt);
        void drawAlertBox (juce::Graphics&, juce::AlertWindow&,
                           const juce::Rectangle<int>& textArea, juce::TextLayout&) override;
        juce::Font getAlertWindowTitleFont() override;
        juce::Font getAlertWindowMessageFont() override;
        juce::Font getAlertWindowFont() override;

        // Tooltip: dark rounded bubble, readable body text.
        void drawTooltip (juce::Graphics&, const juce::String& text,
                          int width, int height) override;
        juce::Rectangle<int> getTooltipBounds (const juce::String& tipText,
                                               juce::Point<int> screenPos,
                                               juce::Rectangle<int> parentArea) override;

        // Slider drag bubbles (live value readout while dragging a fader/pan).
        juce::Font getSliderPopupFont (juce::Slider&) override;
        int getSliderPopupPlacement (juce::Slider&) override;
    };
}
