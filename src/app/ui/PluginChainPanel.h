#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../model/ProjectModel.h"
#include "../hosting/PluginHost.h"

namespace dishsoap
{
    // One track's insert chain in the Devices sidebar: every plugin in order with
    // On / Edit / menu (presets, automate, remove), plus "+ Add plugin" and
    // "Rescan". The panel edits the MODEL; MainComponent owns the live
    // instances and the editor windows, reached through the callbacks below.
    class PluginChainPanel : public juce::Component,
                             public  juce::DragAndDropTarget,
                             private juce::ValueTree::Listener,
                             private juce::Timer
    {
    public:
        PluginChainPanel (ProjectModel&, PluginHost&, juce::ValueTree track);
        ~PluginChainPanel() override;

        std::function<juce::AudioPluginInstance* (juce::String /*nodeId*/)> getInstance;
        std::function<void (juce::String /*nodeId*/)> onOpenEditor;
        std::function<void (juce::String /*nodeId*/, int /*parameterIndex*/)> onAutomateParameter;
        std::function<void (ProjectModel::NativeModule)> onOpenNativeEditor;
        std::function<bool (juce::String /*nodeId*/)> onRetryMissing;
        std::function<void()> onManagePlugins;   // opens the plugin manager window
        std::function<void (juce::String /*slot*/)> onBrowse;   // opens the plugin browser for a slot
        std::function<void (const juce::PluginDescription&)> onPluginDropped;   // drag from browser
        // A .dishsoappreset dragged in from the browser: the host finds the
        // plugin on this track that the preset actually belongs to.
        std::function<void (juce::File)> onPresetDropped;

        // Accept a plugin dragged in from the browser.
        bool isInterestedInDragSource (const SourceDetails&) override;
        void itemDragEnter (const SourceDetails&) override;
        void itemDragExit  (const SourceDetails&) override;
        void itemDropped   (const SourceDetails&) override;

        void resized() override;
        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;   // drop indicator while reordering
        bool keyPressed (const juce::KeyPress&) override;

        // Height needed to show the whole chain without clipping — used when the
        // panel is embedded in a scrolling container (the Track Inspector).
        int preferredHeight() const;
        void refreshAvailability();

    private:
        // A compact square button that draws an icon instead of text, so it
        // can never truncate. Still a TextButton (with an empty label) so
        // tests and accessibility can find it by title.
        struct IconButton : public juce::TextButton
        {
            enum class Glyph { power, editor, more, sidechain };
            // Mouse clicks don't take keyboard focus (no focus ring after a
            // click); Tab still reaches the button.
            explicit IconButton (Glyph g) : glyph (g) { setMouseClickGrabsKeyboardFocus (false); }
            void paintButton (juce::Graphics&, bool highlighted, bool down) override;
            Glyph glyph;
        };

        struct Row : public juce::Component,
                     public juce::SettableTooltipClient
        {
            Row (PluginChainPanel& owner, juce::ValueTree node);
            void paint (juce::Graphics&) override;
            void resized() override;
            void refresh();
            bool isMissing() const;

            // Click to open the device's controls; grip-drag to reorder.
            void mouseDown (const juce::MouseEvent&) override;
            void mouseDrag (const juce::MouseEvent&) override;
            void mouseUp   (const juce::MouseEvent&) override;
            void mouseEnter (const juce::MouseEvent&) override;   // hover highlight
            void mouseExit  (const juce::MouseEvent&) override;

            PluginChainPanel& panel;
            juce::ValueTree node;
            juce::Label      nameLabel;
            juce::Label      statusLabel;   // second line: vendor/format, bypassed, missing, key
            IconButton onButton        { IconButton::Glyph::power };
            IconButton editButton      { IconButton::Glyph::editor };
            IconButton sidechainButton { IconButton::Glyph::sidechain };
            IconButton menuButton      { IconButton::Glyph::more };
            bool reorderable = false;   // false for the single instrument slot
            bool dragging    = false;
            bool dragCancelled = false; // Escape consumes the rest of this mouse gesture
            bool missingCached = false;
            bool supportsKey = false;
        };

        // Drag-reorder a card to a new position within its slot. While dragging,
        // the other cards slide to open the target slot and a drop indicator
        // marks where the card will land.
        void dragRowTo (Row&, int panelY, int grabOffsetY);
        void dropRow   (Row&);
        void cancelRowDrag();
        Row* dragRow = nullptr;       // the card being dragged (nullptr = none)
        int  dragBucketTop = 0;       // top Y of the dragged card's slot column
        int  dragInsertIndex = -1;    // authoritative landing slot shown by the marker
        int  dragGrabOffsetY = 0;
        int  dropIndicatorY = -1;     // y of the landing line (-1 = hidden)
        std::vector<std::unique_ptr<Row>>* bucketFor (Row&);

        void rebuildRows();
        void timerCallback() override;
        void showAddMenu (juce::String slot, PluginHost::PluginCategory cat);
        void showRowMenu (juce::ValueTree node);
        void showSidechainMenu (juce::ValueTree node, juce::Component& anchor);

        void valueTreeChildAdded (juce::ValueTree& parent, juce::ValueTree&) override
        {
            if (parent.hasType (ids::Plugins)) rebuildRows();
        }
        void valueTreeChildRemoved (juce::ValueTree& parent, juce::ValueTree&, int) override
        {
            if (parent.hasType (ids::Plugins)) rebuildRows();
        }
        // A reorder (movePlugin -> moveChild) fires THIS, not add/remove. Without
        // handling it the dragged card was never snapped into its new slot - it
        // was left orphaned wherever the mouse released (looked like it flew off
        // the top or bottom and vanished).
        void valueTreeChildOrderChanged (juce::ValueTree& parent, int, int) override
        {
            if (parent.hasType (ids::Plugins)) rebuildRows();
        }
        void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override
        {
            for (auto* bucket : { &midiRows, &instRows, &audioRows })
                for (auto& row : *bucket) row->refresh();
            refreshNativeStrip();
        }

        ProjectModel& model;
        PluginHost&   host;
        juce::ValueTree track;

        // Rows grouped by slot — each section has its own header + "+" button.
        std::vector<std::unique_ptr<Row>> midiRows, instRows, audioRows;
        juce::Label      midiHeader  { {}, juce::String::fromUTF8 ("MIDI effects") };
        juce::Label      instHeader  { {}, juce::String::fromUTF8 ("Instrument \xC2\xB7 one per track") };
        juce::Label      nativeHeader { {}, juce::String::fromUTF8 ("Master strip \xC2\xB7 fixed") };
        juce::Label      audioHeader { {}, juce::String::fromUTF8 ("Audio effects \xC2\xB7 drag to reorder") };
        juce::TextButton nativeEqButton { "EQ" }, nativeCompButton { "Compressor" },
                         nativeLimiterButton { "Limiter" };
        juce::TextButton nativeEqPower { "On" }, nativeCompPower { "On" },
                         nativeLimiterPower { "On" };
        juce::TextButton addMidiButton  { "+" };
        juce::TextButton addInstButton  { "+" };
        juce::TextButton addAudioButton { "+" };
        juce::TextButton manageButton   { "Plugins..." };

        // Signal-flow pills that bookend the chain (painted, not interactive).
        juce::Rectangle<int> midiInPill, outputPill;

        std::vector<juce::PluginDescription> menuOrder;   // add-menu id → desc
        juce::String dragHoverDescription;                // plugin/preset currently over the chain

        void refreshNativeStrip();

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginChainPanel)
    };
}
