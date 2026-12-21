#pragma once

#include "DesktopWindowOwnership.h"
#include "PluginEditorDrops.h"
#include "PluginEditorLifetime.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "PresetBar.h"
#include "theme/Tokens.h"
#include "WindowChrome.h"
#include "StatusBanner.h"
#include "PluginEditorLayout.h"
#include "ShellButton.h"

namespace dishsoap
{
    // One plugin's editor. Docked, it is an in-app floating panel: a child of
    // MainComponent that overlays the timeline/mixer, stays inside the app
    // frame, can be dragged by its title bar and brought to front, and several
    // can be open at once. Popped out (toggleDetach), it is a native window
    // that the host makes a tool window of the main window (onPoppedOut,
    // desktop_windows::keepAboveOwner): above the main window, never above
    // other applications.
    //
    // The master's built-in EQ, Compressor and Limiter open in the same window
    // (the second constructor): they have no preset bar and no MIDI learn, as
    // they are not hosted plug-ins.
    //
    // The editor viewport is marked as a plug-in drop zone while it shows the
    // plug-in's own editor, so sample drags from the browser are handed to the
    // system's drag and drop there (PluginEditorDrops.h).
    class PluginWindow : public juce::Component,
                         private juce::ComponentListener
    {
    public:
        // The title bar, the preset bar and the row of device chips are each a
        // row of full-size controls.
        static constexpr int kTitleH  = theme::metrics::controlLarge;
        static constexpr int kPresetH = theme::metrics::controlLarge;
        static constexpr int kChipsH  = theme::metrics::controlLarge;

        // The devices on this plug-in's track, in chain order, as a row of
        // chips under the preset bar: press one to move to that device's
        // window without going back to the Devices panel. The row is only
        // shown when the track has more than one device.
        std::function<void (juce::String nodeId)> onPickDevice;
        void setDeviceChain (const juce::StringArray& names, const juce::StringArray& nodeIds,
                             int currentIndex)
        {
            deviceChips.clear();
            chipIds = nodeIds;
            if (names.size() < 2)
            {
                resized();
                return;
            }
            for (int i = 0; i < names.size(); ++i)
            {
                auto* chip = deviceChips.add (new ShellTextButton (names[i]));
                chip->setTitle (i == currentIndex ? names[i] + ", this device"
                                                  : "Go to " + names[i]);
                chip->setTooltip (i == currentIndex ? "The device this window shows"
                                                    : "Show " + names[i] + " instead");
                chip->setToggleState (i == currentIndex, juce::dontSendNotification);
                chip->onClick = [this, i]
                {
                    if (onPickDevice && i < chipIds.size() && ! deviceChips[i]->getToggleState())
                        onPickDevice (chipIds[i]);
                };
                addAndMakeVisible (chip);
            }
            resized();
        }
        std::function<void()> onStateChanged;
        std::function<void()> onOpenRemoteEditor;
        std::function<void()> onCloseRemoteEditor;

        // onClosed retires the window; onRedock (optional) re-parents it back into
        // the app frame after it has been popped out to the desktop.
        PluginWindow (juce::AudioPluginInstance& instance, std::function<void()> onClosed,
                      bool forceSafeGenericEditor = false,
                      bool remoteNativeEditorAvailable = false)
            : PluginWindow (instance, &instance, instance.getPluginDescription().name,
                            std::move (onClosed), forceSafeGenericEditor,
                            remoteNativeEditorAvailable)
        {
        }

        // A built-in device (the master's EQ, Compressor or Limiter): its own
        // editor, no preset bar and no MIDI learn.
        PluginWindow (juce::AudioProcessor& builtIn, const juce::String& name,
                      std::function<void()> onClosed)
            : PluginWindow (builtIn, nullptr, name, std::move (onClosed), false, false)
        {
        }

    private:
        PluginWindow (juce::AudioProcessor& processor, juce::AudioPluginInstance* hosted,
                      const juce::String& name, std::function<void()> onClosed,
                      bool forceSafeGenericEditor, bool remoteNativeEditorAvailable)
            : processorRef (processor), pluginName (name),
              presetBar (hosted != nullptr ? std::make_unique<PresetBar> (*hosted) : nullptr),
              closedCallback (std::move (onClosed))
        {
            isolatedSafeEditor = forceSafeGenericEditor;
            supportsRemoteNativeEditor = remoteNativeEditorAvailable;
            midiLearn = hosted != nullptr;
            if (presetBar != nullptr)
                presetBar->onStateChanged = [this]
                {
                    if (onStateChanged) onStateChanged();
                };
            setTitle (pluginName + (isolatedSafeEditor ? " isolated controls" : " plugin editor"));
            setDescription (isolatedSafeEditor ? "Crash-isolated plugin parameters and preset management"
                          : hosted != nullptr  ? "Hosted plugin controls and preset management"
                                               : "Built-in device controls");
            setFocusContainerType (FocusContainerType::keyboardFocusContainer);
            // Opaque so a window beneath us can't bleed through (see paint()).
            setOpaque (true);
            createInAppShadow();
            addAndMakeVisible (titleBar);
            if (presetBar != nullptr)
                addAndMakeVisible (*presetBar);
            titleBar.title.setText (pluginName + (isolatedSafeEditor ? juce::String::fromUTF8 ("  ·  ISOLATED") : ""),
                                    juce::dontSendNotification);
            titleBar.title.setTooltip (isolatedSafeEditor
                ? pluginName + juce::String::fromUTF8 (" — safe generic controls; custom editor code is not loaded")
                : pluginName);
            titleBar.title.setMinimumHorizontalScale (0.72f);

            // Closing deletes us — defer to the message loop so we're not torn
            // down inside our own child button's click handler.
            titleBar.closeButton.onClick = [this] { close(); };

            // Pop out to / in from a real OS window (drag to a second monitor).
            titleBar.popButton.onClick = [this] { toggleDetach(); };
            titleBar.midiButton.onClick = [this] { showMidiMappingMenu (titleBar.midiButton); };
            titleBar.midiButton.setVisible (midiLearn);
            // Popped out, the window manager draws the title bar and ours is
            // hidden, so MIDI learn, isolated NATIVE UI, and Dock controls
            // stay reachable beside the preset bar (or in a top action row).
            addChildComponent (detachedMidiButton);
            detachedMidiButton.setTooltip ("Learn a MIDI controller for a plugin parameter");
            detachedMidiButton.onClick = [this] { showMidiMappingMenu (detachedMidiButton); };
            addChildComponent (detachedNativeButton);
            detachedNativeButton.setTooltip (
                "Open this plugin's custom editor in its crash-isolated worker process");
            detachedNativeButton.onClick = [this]
            {
                if (onOpenRemoteEditor) onOpenRemoteEditor();
            };
            addChildComponent (detachedRedockButton);
            detachedRedockButton.setTooltip ("Re-dock this plugin window inside the app");
            detachedRedockButton.onClick = [this] { toggleDetach(); };
            titleBar.nativeButton.setVisible (isolatedSafeEditor
                                               && remoteNativeEditorAvailable);
            titleBar.nativeButton.onClick = [this]
            {
                if (onOpenRemoteEditor) onOpenRemoteEditor();
            };

            addAndMakeVisible (editorViewport);
            editorViewport.setScrollBarsShown (true, true);
            editorViewport.setScrollBarThickness (11);
            editorViewport.setTitle (pluginName + " editor viewport");
            addChildComponent (editorStatus);
            createHostedEditor();
            if (const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
                constrainToArea (display->userBounds.toNearestInt());
            else
                setSize (naturalEditorSize.x,
                         chromeHeight() + naturalEditorSize.y);

            // JUCE's hosted VST3/AU component handles its native content scale;
            // this listener refreshes our own title/preset chrome when a
            // detached editor crosses onto a monitor with a different backing scale.
            scaleNotifier = std::make_unique<juce::NativeScaleFactorNotifier> (
                this, [safe = juce::Component::SafePointer<PluginWindow> (this)] (float)
                {
                    if (safe != nullptr)
                    {
                        safe->sendLookAndFeelChange();
                        safe->repaint();
                    }
                });
        }

    public:
        ~PluginWindow() override
        {
            shadower.reset();
            if (onCloseRemoteEditor) onCloseRemoteEditor();
            destroyHostedEditor();
        }

        void mouseDown (const juce::MouseEvent&) override { toFront (true); }

        // ── Keyboard passthrough ──────────────────────────────────────────────
        // Key events this window gets go back to the host, so the transport
        // shortcuts and the QWERTY musical keyboard work here too, even when
        // the window is popped out and nothing would bubble to the main
        // window. They fire after the focused child has declined the key
        // (JUCE bubbles up the parent chain).
        //
        // A plug-in's own editor that has taken the keyboard focus gets the
        // key events itself, and none arrive here. The QWERTY keyboard reads
        // the keys from the window system then (ComputerKeyboardPlayer).
        std::function<bool (const juce::KeyPress&)> onUnhandledKey;
        std::function<void()>                       onKeyStateChanged;
        std::function<void (int parameterIndex)>    onMidiLearnParameter;
        std::function<void()>                       onMidiLearnLastTouched;
        std::function<void()>                       onOpenMidiMappings;

        bool keyPressed (const juce::KeyPress& key) override
        {
            // Cmd/Ctrl+W closes the window, and so does Escape when the host
            // has no use for it (it first cancels MIDI Learn): the way to close
            // a popped-out editor where the window manager draws no close
            // button. Keys the editor itself uses never reach here.
            if (key == juce::KeyPress ('w', juce::ModifierKeys::commandModifier, 0))
            {
                close();
                return true;
            }
            if (onUnhandledKey && onUnhandledKey (key))
                return true;
            if (key == juce::KeyPress::escapeKey)
            {
                close();
                return true;
            }
            return false;
        }

        // Retire the window on the message loop, never inside its own handler.
        void close()
        {
            if (auto cb = closedCallback)
                juce::MessageManager::callAsync ([cb] { cb(); });
        }

        bool keyStateChanged (bool) override
        {
            if (onKeyStateChanged) onKeyStateChanged();
            return false;   // never claim it: other things still want these keys
        }

        void paint (juce::Graphics& g) override
        {
            // Fill behind the child editor: marked opaque, so we must cover
            // every pixel (a plugin editor may not paint right to the edge).
            theme::chrome::studioBed (g, getLocalBounds().toFloat());
            g.setColour (theme::colour::line);
            g.drawRect (getLocalBounds(), 1);
            g.setColour (juce::Colours::black.withAlpha (0.42f));
            g.drawRect (getLocalBounds().reduced (1), 1);
        }

        void resized() override
        {
            auto r = getLocalBounds();
            if (titleBar.isVisible())                 // hidden when detached (OS draws the title bar)
                titleBar.setBounds (r.removeFromTop (kTitleH));
            const bool detached = ! titleBar.isVisible();
            detachedMidiButton.setVisible (midiLearn && detached);
            detachedNativeButton.setVisible (isolatedSafeEditor && supportsRemoteNativeEditor && detached);
            detachedRedockButton.setVisible (onRedock != nullptr && detached);
            const bool hasDetachedActions = detachedMidiButton.isVisible()
                                         || detachedNativeButton.isVisible()
                                         || detachedRedockButton.isVisible();
            if (presetBar != nullptr || hasDetachedActions)
            {
                auto presetRow = r.removeFromTop (kPresetH);
                const int padY = (kPresetH - theme::metrics::control) / 2;
                if (detachedRedockButton.isVisible())
                    detachedRedockButton.setBounds (presetRow.removeFromRight (56).reduced (2, padY));
                if (detachedMidiButton.isVisible())
                    detachedMidiButton.setBounds (presetRow.removeFromRight (60).reduced (2, padY));
                if (detachedNativeButton.isVisible())
                    detachedNativeButton.setBounds (presetRow.removeFromRight (92).reduced (2, padY));
                if (presetBar != nullptr)
                    presetBar->setBounds (presetRow);
            }
            if (! deviceChips.isEmpty())
            {
                // Chips share the row evenly, each no wider than its name
                // needs and never narrower than a press target.
                auto row = r.removeFromTop (kChipsH).reduced (4, (kChipsH - theme::metrics::control) / 2);
                const int gap = 4, count = deviceChips.size();
                const int share = juce::jmax (theme::metrics::control,
                                              (row.getWidth() - gap * (count - 1)) / count);
                for (auto* chip : deviceChips)
                {
                    chip->setBounds (row.removeFromLeft (juce::jmin (share, chip->preferredWidth())));
                    row.removeFromLeft (gap);
                }
            }
            if (editorStatus.isVisible())
                editorStatus.setBounds (r.removeFromTop (28));
            editorViewport.setBounds (r);
        }

        // Fit the frame, never the plugin GUI. Oversized editors retain their
        // native pixel geometry inside a viewport instead of being stretched.
        void constrainToArea (juce::Rectangle<int> area)
        {
            const int margin = 40;
            const auto plan = planPluginEditorFrame (
                naturalEditorSize.x, naturalEditorSize.y, chromeHeight(),
                juce::jmax (260, area.getWidth() - margin * 2),
                juce::jmax (chromeHeight() + 90, area.getHeight() - margin * 2));
            setSize (plan.width, plan.height);
            editorViewport.setScrollBarsShown (plan.scrollsVertically,
                                                plan.scrollsHorizontally);
        }

        // OS close button (native title bar, when popped out) → retire us.
        void userTriedToCloseWindow() override { close(); }

        // Toggle between an in-app child window and a real NATIVE OS window. A
        // native window is guaranteed opaque and OS-composited, so overlapping
        // plugin editors can never bleed into each other (a borderless/alpha window
        // can). The OS draws the title bar, so we hide ours while detached.
        void toggleDetach()
        {
            if (isOnDesktop() && ! onRedock)
                return;

            // Child shadow windows must not follow a peer change, and a native
            // titled window already gets its shadow from the OS compositor.
            shadower.reset();

            // Some AU views (including Apple's AUDelay) treat removal from a
            // superview as final teardown. Never move a live custom view from
            // one native peer to another; recreate only its UI, not the DSP.
            const bool recreateEditor = ! genericEditor && getPeer() != nullptr;
            if (recreateEditor)
                destroyHostedEditor();

            if (! isOnDesktop())
            {
                // Pop OUT to a native desktop window at our current on-screen spot.
                const auto oldScreen = localAreaToGlobal (getLocalBounds());
                auto targetArea = oldScreen.expanded (40);
                if (const auto* primary = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
                    targetArea = primary->userBounds.toNearestInt();
                if (const auto* display = juce::Desktop::getInstance().getDisplays()
                                              .getDisplayForRect (oldScreen))
                    targetArea = display->userBounds.toNearestInt();
                titleBar.setVisible (false);
                constrainToArea (targetArea);
                auto onScreen = juce::Rectangle<int> (getWidth(), getHeight())
                                    .withCentre (oldScreen.getCentre())
                                    .constrainedWithin (targetArea);
                setName (pluginName);
                // Hidden first: addToDesktop maps the new native window at
                // once if the component is visible, and the owner below must
                // be in place before the window manager first sees it.
                setVisible (false);
                addToDesktop (juce::ComponentPeer::windowHasTitleBar
                              | juce::ComponentPeer::windowHasCloseButton
                              | juce::ComponentPeer::windowHasMinimiseButton
                              | juce::ComponentPeer::windowAppearsOnTaskbar);
                setBounds (onScreen);
                // The host makes this a tool window of the main window now,
                // before it is shown: X11 window managers read the owner when
                // a window is first mapped.
                if (onPoppedOut) onPoppedOut();
                setVisible (true);
                toFront (true);
            }
            else
            {
                // Re-dock into the app frame (host re-parents + positions).
                desktop_windows::releaseFromOwner (*this);
                titleBar.setVisible (true);
                if (onRedock) onRedock();
            }
            if (recreateEditor)
                createHostedEditor();
            if (! isOnDesktop())
                createInAppShadow();
            resized();
        }

    public:
        std::function<void()> onRedock;   // host: re-add us as a child + position
        // host: called once the popped-out native window exists, before it is
        // shown (desktop_windows::keepAboveOwner).
        std::function<void()> onPoppedOut;

    private:
        void createInAppShadow()
        {
            shadower = std::make_unique<juce::DropShadower> (
                juce::DropShadow (theme::colour::shadow, 22, { 0, 7 }));
            shadower->setOwner (this);
        }

        void destroyHostedEditor()
        {
            if (editor != nullptr)
                editor->removeComponentListener (this);
            editorViewport.setViewedComponent (nullptr, false);
            releaseHostedEditor (editor);
        }

        void createHostedEditor()
        {
            genericEditor = isolatedSafeEditor;
            if (! isolatedSafeEditor)
                editor.reset (processorRef.createEditorAndMakeActive());
            if (editor == nullptr)
            {
                editor = std::make_unique<juce::GenericAudioProcessorEditor> (processorRef);
                genericEditor = true;
            }
            naturalEditorSize = { juce::jmax (260, editor->getWidth()),
                                  juce::jmax (90, editor->getHeight()) };
            editorViewport.setViewedComponent (editor.get(), false);
            editor->addComponentListener (this);
            // Samples dragged over the plug-in's own editor are handed to it
            // (see PluginEditorDrops.h); generic controls take no files.
            plugin_editor_drops::markDropZone (editorViewport, ! genericEditor);
            editorStatus.setVisible (genericEditor);
            if (genericEditor)
                editorStatus.setStatus (
                    isolatedSafeEditor
                        ? (supportsRemoteNativeEditor
                            ? "Safe isolated controls - use NATIVE UI to open the plugin's custom editor in its worker process."
                            : "Safe isolated controls - the plugin's custom editor code is not running in Dish Soap.")
                        : "This plugin has no custom editor; showing all automatable parameters.",
                    StatusBanner::Tone::info);
        }

        void showMidiMappingMenu (juce::Component& target)
        {
            juce::PopupMenu menu;
            menu.addItem (1, "Learn last touched parameter",
                          (bool) onMidiLearnLastTouched);
            menu.addItem (2, juce::String::fromUTF8 ("Manage MIDI mappings\xE2\x80\xA6"),
                          (bool) onOpenMidiMappings);
            menu.addSeparator();
            juce::PopupMenu parameters;
            const auto& pluginParameters = processorRef.getParameters();
            for (int index = 0; index < juce::jmin (256, pluginParameters.size()); ++index)
                if (pluginParameters[index] != nullptr)
                    parameters.addItem (100 + index,
                        juce::String (index + 1) + ". " + pluginParameters[index]->getName (48));
            menu.addSubMenu ("Learn parameter", parameters, parameters.getNumItems() > 0);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target),
                [safe = juce::Component::SafePointer<PluginWindow> (this)] (int result)
                {
                    if (safe == nullptr || result <= 0) return;
                    if (result == 1) { if (safe->onMidiLearnLastTouched) safe->onMidiLearnLastTouched(); }
                    else if (result == 2) { if (safe->onOpenMidiMappings) safe->onOpenMidiMappings(); }
                    else if (result >= 100 && safe->onMidiLearnParameter)
                        safe->onMidiLearnParameter (result - 100);
                });
        }

        int chromeHeight() const noexcept
        {
            const bool detached = ! titleBar.isVisible();
            const bool hasActionRow = presetBar != nullptr
                || (detached && (midiLearn || (isolatedSafeEditor && supportsRemoteNativeEditor)
                                 || onRedock != nullptr));
            return (hasActionRow ? kPresetH : 0) + (titleBar.isVisible() ? kTitleH : 0)
                 + (deviceChips.isEmpty() ? 0 : kChipsH)
                 + (genericEditor ? 28 : 0);
        }

        void componentMovedOrResized (juce::Component& component,
                                      bool, bool wasResized) override
        {
            if (&component != editor.get() || ! wasResized)
                return;
            naturalEditorSize = { juce::jmax (260, editor->getWidth()),
                                  juce::jmax (90, editor->getHeight()) };
            if (isOnDesktop())
                if (const auto* display = juce::Desktop::getInstance().getDisplays()
                                              .getDisplayForRect (getScreenBounds()))
                {
                    constrainToArea (display->userBounds.toNearestInt());
                    setBounds (getBounds().constrainedWithin (display->userBounds.toNearestInt()));
                }
        }

        // Draggable header: dragging it moves the whole window (clamped so the
        // title stays grabbable inside the app frame).
        struct TitleBar : public juce::Component
        {
            juce::Label        title;
            juce::TextButton   midiButton { "MIDI" };
            juce::TextButton   nativeButton { "NATIVE UI" };
            PopOutGlyphButton  popButton;
            CloseGlyphButton   closeButton;

            TitleBar()
            {
                addAndMakeVisible (title);
                title.setColour (juce::Label::textColourId, theme::colour::text);
                title.setFont (theme::type::heading());
                title.setInterceptsMouseClicks (false, false);
                addAndMakeVisible (midiButton);
                midiButton.setTooltip ("Learn a MIDI controller for a plugin parameter");
                addAndMakeVisible (nativeButton);
                nativeButton.setTooltip (
                    "Open this plugin's custom editor in its crash-isolated worker process");
                addAndMakeVisible (popButton);
                popButton.setTooltip ("Pop out into its own window (drag to any monitor)");
                addAndMakeVisible (closeButton);
            }

            void lookAndFeelChanged() override
            {
                title.setColour (juce::Label::textColourId, theme::colour::text);
                repaint();
            }

            void paint (juce::Graphics& g) override
            {
                theme::chrome::bar (g, getLocalBounds().toFloat(), theme::colour::surface2);
                g.setGradientFill ({ theme::colour::accent2, 0.0f, 0.0f,
                                     theme::colour::accent.withAlpha (0.62f),
                                     (float) getWidth(), 0.0f, false });
                g.fillRect (0, 0, getWidth(), 2);   // a brand sliver along the top
            }

            void resized() override
            {
                auto r = getLocalBounds();
                closeButton.setBounds (r.removeFromRight (kTitleH).reduced (4));
                popButton.setBounds   (r.removeFromRight (kTitleH).reduced (4));
                if (midiButton.isVisible())
                    midiButton.setBounds (r.removeFromRight (56).reduced (2, 4));
                if (nativeButton.isVisible())
                    nativeButton.setBounds (r.removeFromRight (92).reduced (2, 4));
                title.setBounds (r.withTrimmedLeft (8));
            }

            void mouseDown (const juce::MouseEvent& e) override
            {
                if (auto* win = getParentComponent())
                {
                    win->toFront (true);
                    dragger.startDraggingComponent (win, e);
                }
            }

            void mouseDrag (const juce::MouseEvent& e) override
            {
                auto* win = getParentComponent();
                if (win == nullptr)
                    return;

                dragger.dragComponent (win, e, nullptr);

                if (auto* host = win->getParentComponent())
                {
                    auto b = win->getBounds();
                    b.setX (juce::jlimit (24 - b.getWidth(), host->getWidth() - 24, b.getX()));
                    b.setY (juce::jlimit (0, host->getHeight() - kTitleH, b.getY()));
                    win->setBounds (b);
                }
            }

            juce::ComponentDragger dragger;
        };

        juce::AudioProcessor& processorRef;
        juce::String pluginName;
        TitleBar  titleBar;
        std::unique_ptr<PresetBar> presetBar;   // hosted plug-ins only
        bool midiLearn = true;                  // hosted plug-ins only
        juce::TextButton detachedMidiButton { "MIDI" };
        juce::TextButton detachedNativeButton { "NATIVE UI" };
        juce::TextButton detachedRedockButton { "Dock" };
        juce::OwnedArray<ShellTextButton> deviceChips;
        juce::StringArray chipIds;
        std::unique_ptr<juce::AudioProcessorEditor> editor;
        juce::Viewport editorViewport;
        StatusBanner editorStatus;
        juce::Point<int> naturalEditorSize { 260, 90 };
        bool genericEditor = false;
        bool isolatedSafeEditor = false;
        bool supportsRemoteNativeEditor = false;
        std::unique_ptr<juce::NativeScaleFactorNotifier> scaleNotifier;
        std::function<void()> closedCallback;

        // Soft drop shadow so the window lifts off the flat workspace.
        std::unique_ptr<juce::DropShadower> shadower;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginWindow)
    };
}
