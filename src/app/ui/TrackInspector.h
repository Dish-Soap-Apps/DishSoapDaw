#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginChainPanel.h"
#include "PluginBrowserPanel.h"
#include "AutomatableParameterEditor.h"
#include "TrackSelectionBinding.h"
#include "EmbeddedPluginEditorBinding.h"
#include "PluginEditorLifetime.h"
#include "EmptyState.h"
#include "theme/Tokens.h"
#include "../model/ProjectModel.h"
#include "../hosting/PluginHost.h"

namespace dishsoap
{
    // The Devices context in the left sidebar - a per-track CONTROL PANEL plus its device
    // chain. It follows the selected track and gives, top to bottom:
    //   • a header (colour spine + kind/device-count + name),
    //   • a channel strip (volume slider + dB readout, pan, Mute/Solo/Arm),
    //   • the device chain (PluginChainPanel) in a scroll viewport - add a plugin,
    //     toggle it, open its editor, drag cards to reorder the signal flow.
    // Add/replace opens the searchable catalogue in this same context; Back or
    // Escape returns to the chain without creating a chooser window.
    // It's the persistent home for editing a track, replacing the floating FX
    // dialog. All edits route through the model (undoable) and stay in sync via a
    // ValueTree listener, exactly like the mixer strip.
    class TrackInspector : public juce::Component,
                           public  juce::SettableTooltipClient,
                           private juce::KeyListener,
                           private juce::ValueTree::Listener
    {
    public:
        TrackInspector (ProjectModel& m, PluginHost& h, AppSettings& appSettings)
            : model (m), host (h), settings (appSettings)
        {
            namespace c = theme::colour;
            addAndMakeVisible (scroller);
            scroller.setScrollBarsShown (true, false);
            scroller.setScrollBarThickness (14);
            scroller.getVerticalScrollBar().setColour (juce::ScrollBar::thumbColourId,
                                                       c::accent.withAlpha (0.45f));
            scroller.getVerticalScrollBar().setColour (juce::ScrollBar::trackColourId, c::surface);
            setTooltip ("The selected track's controls + devices - set volume / pan / "
                        "mute / solo / arm, add plugins, and drag cards to reorder.");

            addChildComponent (backButton);
            backButton.setButtonText (juce::String::fromUTF8 ("\xE2\x86\x90 Devices"));
            backButton.setTooltip ("Return to the selected track's device chain (Escape)");
            backButton.setTitle ("Return to Devices chain");
            backButton.setDescription ("Returns to channel controls and devices. Escape also returns.");
            backButton.onClick = [this] { showDeviceChain(); };

            addChildComponent (editorTitle);
            editorTitle.setFont (theme::type::heading());
            editorTitle.setColour (juce::Label::textColourId, c::text);
            editorTitle.setJustificationType (juce::Justification::centredLeft);
            editorTitle.setMinimumHorizontalScale (1.0f);
            editorTitle.setInterceptsMouseClicks (false, false);

            addChildComponent (nativeEditorButton);
            nativeEditorButton.setButtonText ("Plugin window");
            nativeEditorButton.setTooltip (
                "Show this plugin's own editor window, or bring it back to the front");
            nativeEditorButton.onClick = [this]
            {
                if (onOpenEditor && editorNodeId.isNotEmpty())
                    onOpenEditor (editorNodeId);
            };

            // The controls on the left are the point of this view, so the way to
            // automate one should be here rather than back in the chain's menu.
            addChildComponent (automateButton);
            automateButton.setButtonText (
                juce::String::fromUTF8 ("Automate\xe2\x80\xa6"));
            automateButton.setTitle ("Automate a parameter");
            automateButton.setTooltip (
                "Pick one of this plugin's parameters and open its automation lane");
            automateButton.onClick = [this] { showAutomateMenu(); };

            // ── Channel strip controls ────────────────────────────────────────
            addAndMakeVisible (volSlider);
            volSlider.setSliderStyle (juce::Slider::LinearHorizontal);
            volSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
            volSlider.setRange (-60.0, 6.0, 0.1);
            volSlider.setDoubleClickReturnValue (true, 0.0);
            volSlider.setTooltip ("Track volume (double-click for 0 dB)");
            volSlider.textFromValueFunction = [] (double v) { return dbText ((float) v); };
            volSlider.setPopupDisplayEnabled (true, true, nullptr);
            volSlider.onDragStart   = [this] { model.undo.beginNewTransaction ("Volume"); };
            volSlider.onValueChange = [this]
            {
                if (! track.isValid()) return;
                model.setTrackGainDb (track, (float) volSlider.getValue());
                dbLabel.setText (dbText ((float) volSlider.getValue()), juce::dontSendNotification);
            };

            addAndMakeVisible (dbLabel);
            dbLabel.setJustificationType (juce::Justification::centredRight);
            dbLabel.setFont (theme::type::mono (12.0f));
            dbLabel.setColour (juce::Label::textColourId, c::text);
            dbLabel.setInterceptsMouseClicks (false, false);

            addAndMakeVisible (panSlider);
            panSlider.setSliderStyle (juce::Slider::LinearHorizontal);
            panSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
            panSlider.setRange (-1.0, 1.0, 0.01);
            panSlider.setDoubleClickReturnValue (true, 0.0);
            panSlider.setTooltip ("Pan (double-click to centre)");
            panSlider.textFromValueFunction = [] (double v) { return panText ((float) v); };
            panSlider.setPopupDisplayEnabled (true, true, nullptr);
            panSlider.onDragStart   = [this] { model.undo.beginNewTransaction ("Pan"); };
            panSlider.onValueChange = [this]
            {
                if (! track.isValid()) return;
                if (ProjectModel::getTrackDualPan (track))
                    model.setTrackPanLeft (track, (float) panSlider.getValue());
                else
                    model.setTrackPan (track, (float) panSlider.getValue());
                panLabel.setText (panText ((float) panSlider.getValue()), juce::dontSendNotification);
            };

            addAndMakeVisible (panLabel);
            panLabel.setJustificationType (juce::Justification::centredRight);
            panLabel.setFont (theme::type::mono (12.0f));
            panLabel.setColour (juce::Label::textColourId, c::text);
            panLabel.setInterceptsMouseClicks (false, false);

            addAndMakeVisible (panRightSlider);
            panRightSlider.setSliderStyle (juce::Slider::LinearHorizontal);
            panRightSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
            panRightSlider.setRange (-1.0, 1.0, 0.01);
            panRightSlider.setDoubleClickReturnValue (true, 1.0);
            panRightSlider.setTooltip ("Dual pan: right input position");
            panRightSlider.textFromValueFunction = [] (double v) { return panText ((float) v); };
            panRightSlider.setPopupDisplayEnabled (true, true, nullptr);
            panRightSlider.onDragStart = [this]
            { model.undo.beginNewTransaction ("Right channel pan"); };
            panRightSlider.onValueChange = [this]
            {
                if (! track.isValid()) return;
                model.setTrackPanRight (track, (float) panRightSlider.getValue());
                panRightLabel.setText (panText ((float) panRightSlider.getValue()),
                                       juce::dontSendNotification);
            };

            addAndMakeVisible (panRightLabel);
            panRightLabel.setJustificationType (juce::Justification::centredRight);
            panRightLabel.setFont (theme::type::mono (12.0f));
            panRightLabel.setColour (juce::Label::textColourId, c::text);
            panRightLabel.setInterceptsMouseClicks (false, false);

            addAndMakeVisible (delaySlider);
            delaySlider.setSliderStyle (juce::Slider::LinearHorizontal);
            delaySlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
            delaySlider.setRange (-200.0, 200.0, 0.1);
            delaySlider.setDoubleClickReturnValue (true, 0.0);
            delaySlider.setTooltip ("Track delay: negative advances playback, positive delays it");
            delaySlider.textFromValueFunction = [] (double value)
            {
                return (value > 0.0 ? "+" : "") + juce::String (value, 1) + " ms";
            };
            delaySlider.setPopupDisplayEnabled (true, true, nullptr);
            delaySlider.onDragStart = [this]
            {
                model.undo.beginNewTransaction ("Track delay");
            };
            delaySlider.onValueChange = [this]
            {
                if (! track.isValid()) return;
                model.setTrackDelayMs (track, (float) delaySlider.getValue());
                delayLabel.setText (delayText ((float) delaySlider.getValue()),
                                    juce::dontSendNotification);
            };

            addAndMakeVisible (delayLabel);
            delayLabel.setJustificationType (juce::Justification::centredRight);
            delayLabel.setFont (theme::type::mono (12.0f));
            delayLabel.setColour (juce::Label::textColourId, c::text);
            delayLabel.setInterceptsMouseClicks (false, false);

            // A press on a readout puts its control back to its default: what
            // a double-click on the slider does.
            readoutReset.onPress = [this] (juce::Component* pressed)
            {
                juce::Slider* slider = pressed == &dbLabel       ? &volSlider
                                     : pressed == &panLabel      ? &panSlider
                                     : pressed == &panRightLabel ? &panRightSlider
                                     : pressed == &delayLabel    ? &delaySlider : nullptr;
                if (slider == nullptr || ! track.isValid())
                    return;
                model.undo.beginNewTransaction ("Reset");
                slider->setValue (slider->getDoubleClickReturnValue(), juce::sendNotificationSync);
            };
            for (auto* readout : { &dbLabel, &panLabel, &panRightLabel, &delayLabel })
            {
                readout->setInterceptsMouseClicks (true, false);
                readout->addMouseListener (&readoutReset, false);
                readout->setTooltip ("Press to reset");
                readout->setMouseCursor (juce::MouseCursor::PointingHandCursor);
            }

            auto setupToggle = [this] (juce::TextButton& b, juce::Colour on, juce::Colour ink,
                                       const juce::String& tip)
            {
                addAndMakeVisible (b);
                b.setClickingTogglesState (true);
                b.setColour (juce::TextButton::buttonOnColourId, on);
                b.setColour (juce::TextButton::textColourOnId,   ink);
                b.setColour (juce::TextButton::textColourOffId,  theme::colour::dim);
                b.setTooltip (tip);
            };
            setupToggle (muteButton, c::warning,                  c::accentInk, "Mute");
            setupToggle (soloButton, c::warning.brighter (0.12f), c::accentInk, "Solo");
            setupToggle (armButton,  c::rec,                      c::accentInk, "Record-arm");
            muteButton.onClick = [this] { if (track.isValid()) { model.undo.beginNewTransaction ("Mute"); model.setTrackMute  (track, muteButton.getToggleState()); } };
            soloButton.onClick = [this] { if (track.isValid()) { model.undo.beginNewTransaction ("Solo"); model.setTrackSolo  (track, soloButton.getToggleState()); } };
            armButton.onClick  = [this] { if (track.isValid()) { model.undo.beginNewTransaction ("Arm");  model.setTrackArmed (track, armButton.getToggleState()); } };

            addAndMakeVisible (hwInsertButton);
            hwInsertButton.setTooltip ("Hardware I/O (outboard audio insert & external MIDI output)");
            hwInsertButton.onClick = [this]
            {
                if (track.isValid() && onOpenHardwareInsert)
                    onOpenHardwareInsert (track);
            };

            model.state.addListener (this);
            showControls (false);
        }

        ~TrackInspector() override
        {
            suppressNativeEditorStateCallback = true;
            closeEmbeddedEditor();
            scroller.setViewedComponent (nullptr, false);
            model.state.removeListener (this);
        }

        void lookAndFeelChanged() override
        {
            namespace c = theme::colour;
            muteButton.setColour (juce::TextButton::buttonOnColourId, c::warning);
            soloButton.setColour (juce::TextButton::buttonOnColourId, c::warning.brighter (0.12f));
            armButton .setColour (juce::TextButton::buttonOnColourId, c::rec);
            for (auto* button : { &muteButton, &soloButton, &armButton })
            {
                button->setColour (juce::TextButton::textColourOnId, c::accentInk);
                button->setColour (juce::TextButton::textColourOffId, c::dim);
            }
            scroller.getVerticalScrollBar().setColour (juce::ScrollBar::thumbColourId,
                                                       c::accent2.withAlpha (0.45f));
            scroller.getVerticalScrollBar().setColour (juce::ScrollBar::trackColourId, c::surface);
            repaint();
        }

        // Live output level for the shown track (engine peak, 0..1), pushed by
        // the host timer. Peak-holds with a slow decay, like the mixer meters.
        void setLevel (float peak)
        {
            level = juce::jlimit (0.0f, 1.0f, peak);
            hold  = juce::jmax (level, hold * 0.955f);
            if (! meterRect.isEmpty()) repaint (meterRect);
        }

        // Forwarded to the embedded chain panel (MainComponent owns the live
        // instances + editor windows).
        std::function<juce::AudioPluginInstance* (juce::String)> getInstance;
        std::function<juce::AudioProcessor* (juce::ValueTree, ProjectModel::NativeModule)>
            getNativeProcessor;
        std::function<void (juce::String)> onOpenEditor;
        // Ask the host to create (or reveal) an automation lane for one
        // parameter of the plugin whose controls are currently exposed.
        std::function<void (juce::String /*nodeId*/, int /*parameterIndex*/)> onAutomateParameter;
        std::function<void()> onNativeEditorStateChanged;
        std::function<void (juce::ValueTree owner, ProjectModel::NativeModule)> onOpenNativeModuleWindow;
        std::function<void()>              onManagePlugins;
        std::function<void (juce::ValueTree, juce::String,
                            const juce::PluginDescription&, std::function<void()>)> onPluginPicked;
        std::function<void (juce::ValueTree, const juce::PluginDescription&)> onPluginDropped;
        std::function<void (juce::ValueTree, juce::File)> onPresetDropped;
        std::function<void (juce::ValueTree)> onOpenHardwareInsert;

        void showPluginCatalogue (juce::String slot)
        {
            if (! track.isValid() || track[ids::kind].toString() == "folder")
                return;
            if (slot == pluginslot::instrument && ! ProjectModel::canAddInstrument (track))
                return;

            closeEmbeddedEditor();
            catalogueSlot = std::move (slot);
            using F = PluginBrowserPanel::Filter;
            const auto filter = catalogueSlot == pluginslot::instrument ? F::instruments
                              : catalogueSlot == pluginslot::midifx     ? F::midi
                                                                        : F::effects;
            catalogue = std::make_unique<PluginBrowserPanel> (host, settings, filter);

            int midi = 0, audio = 0;
            for (auto plugin : ProjectModel::getPlugins (track))
            {
                const auto pluginSlot = plugin[ids::slot].toString();
                if (pluginSlot == pluginslot::midifx) ++midi;
                else if (pluginSlot == pluginslot::audiofx) ++audio;
            }
            const auto instrument = ProjectModel::getInstrument (track);
            catalogue->setDestinationContext (
                track[ids::name].toString(), catalogueSlot,
                instrument.isValid() ? instrument[ids::name].toString() : juce::String(),
                midi, audio);

            catalogue->onBack = [safe = juce::Component::SafePointer<TrackInspector> (this)]
            {
                juce::MessageManager::callAsync ([safe]
                {
                    if (safe != nullptr) safe->showDeviceChain();
                });
            };
            catalogue->onPick = [this] (const juce::PluginDescription& description)
            {
                if (! onPluginPicked) return;
                juce::Component::SafePointer<TrackInspector> safe (this);
                onPluginPicked (track, catalogueSlot, description, [safe]
                {
                    juce::MessageManager::callAsync ([safe]
                    {
                        if (safe != nullptr) safe->showDeviceChain();
                    });
                });
            };
            addAndMakeVisible (*catalogue);
            scroller.setVisible (false);
            showControls (false);
            // The browser carries its own way back, in its destination card.
            backButton.setVisible (false);
            resized();
            catalogue->focusSearch();
        }

        void showDeviceChain()
        {
            const bool restoreKeyboardFocus = hasKeyboardFocus (true);
            closeEmbeddedEditor();
            catalogue.reset();
            catalogueSlot.clear();
            backButton.setVisible (false);
            editorTitle.setVisible (false);
            nativeEditorButton.setVisible (false);
            scroller.setVisible (true);
            scroller.setScrollBarsShown (true, false);
            scroller.setViewedComponent (chain.get(), false);
            const bool controls = track.isValid() && track[ids::kind].toString() != "folder";
            showControls (controls);
            resized();
            repaint();
            if (restoreKeyboardFocus && isShowing())
            {
                if (volSlider.isShowing())
                    volSlider.grabKeyboardFocus();
                else if (chain != nullptr && chain->isShowing())
                    chain->grabKeyboardFocus();
            }
        }

        // The parameter editor owns controls that refer to the live processor.
        // MainComponent calls this before erasing an instance so the sidebar
        // can never retain a dangling processor.
        bool closeEmbeddedEditorForNode (const juce::String& nodeId)
        {
            if (embeddedEditor == nullptr
                || ! EmbeddedPluginEditorBinding::shouldDetach (editorNodeId, nodeId))
                return false;
            showDeviceChain();
            return true;
        }

        bool closeNativeEditor (bool captureState = true)
        {
            if (embeddedEditor == nullptr || ! nativeEditorOpen)
                return false;
            suppressNativeEditorStateCallback = ! captureState;
            showDeviceChain();
            suppressNativeEditorStateCallback = false;
            return true;
        }

        // Point the inspector at a track (invalid = nothing selected). Rebuilds
        // the chain panel only when the track actually changes.
        void setTrack (juce::ValueTree t)
        {
            const auto newId = t.isValid() ? t[ids::id].toString() : juce::String();
            const bool wantsChain = t.isValid() && t[ids::kind].toString() != "folder";
            // A project reload may replace the ValueTree while preserving the
            // same persistent track ID. Identity as well as ID must match or
            // controls and the chain would stay attached to the old project.
            if (newId == shownId
                && ! TrackSelectionBinding::needsRebind (
                    track, t, chain != nullptr, wantsChain))
                return;

            catalogue.reset();
            catalogueSlot.clear();
            closeEmbeddedEditor();
            backButton.setVisible (false);
            scroller.setVisible (true);
            shownId = newId;
            track    = t;

            if (! t.isValid())
            {
                chain.reset();
                scroller.setViewedComponent (nullptr, false);
                showControls (false);
                repaint();
                return;
            }

            level = hold = 0.0f;   // don't carry the previous track's meter over
            if (wantsChain)
            {
                chain = std::make_unique<PluginChainPanel> (model, host, track);
                chain->getInstance     = [this] (juce::String n) { return getInstance ? getInstance (n) : nullptr; };
                chain->onOpenEditor    = [this] (juce::String n) { showEmbeddedEditor (n); };
                chain->onAutomateParameter = [this] (juce::String nodeId, int index)
                {
                    if (onAutomateParameter) onAutomateParameter (nodeId, index);
                };
                // The built-in EQ, Compressor and Limiter are too wide to use
                // in this column, so they open in a plug-in window when the
                // host offers one.
                chain->onOpenNativeEditor = [this] (ProjectModel::NativeModule module)
                {
                    if (onOpenNativeModuleWindow) onOpenNativeModuleWindow (track, module);
                    else                          showNativeEditor (module);
                };
                chain->onManagePlugins = [this]                  { if (onManagePlugins) onManagePlugins(); };
                chain->onBrowse = [this] (juce::String slot)
                {
                    showPluginCatalogue (std::move (slot));
                };
                chain->onPluginDropped = [this] (const juce::PluginDescription& description)
                {
                    if (onPluginDropped) onPluginDropped (track, description);
                };
                chain->onPresetDropped = [this] (juce::File presetFile)
                {
                    if (onPresetDropped) onPresetDropped (track, std::move (presetFile));
                };
                chain->refreshAvailability(); // callbacks now expose bus support on already-loaded effects
                scroller.setViewedComponent (chain.get(), false);
            }
            else
            {
                chain.reset();
                scroller.setViewedComponent (nullptr, false);
            }
            showControls (wantsChain);
            syncControls();
            resized();
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            namespace c = theme::colour;
            theme::chrome::panel (g, getLocalBounds().toFloat(), c::surface);

            auto hd = getLocalBounds().removeFromTop (headerH);

            if (! track.isValid())
            {
                paintEmptyState (g, getLocalBounds().reduced (theme::space::md),
                                 EmptyStateIcon::inspector, "No track selected",
                                 "Select a track to inspect routing, channel controls and devices.");
                return;
            }

            // Header: colour spine + kind/count + name.
            const auto tint = track.hasProperty (ids::colour)
                ? juce::Colour ((juce::uint32) (int) track[ids::colour])
                : theme::trackDefaultColour (track.getParent().indexOf (track));

            // A tinted header bay and recessed channel card establish hierarchy
            // before any labels are read.
            g.setGradientFill ({ c::surface3.brighter (0.04f), 0.0f, 0.0f,
                                 c::surface2, (float) getWidth(), 0.0f, false });
            g.fillRect (hd);
            juce::ColourGradient headerGlow (tint.withAlpha (0.16f), 0.0f, (float) headerH * 0.5f,
                                             tint.withAlpha (0.0f), (float) getWidth() * 0.75f,
                                             (float) headerH * 0.5f, false);
            g.setGradientFill (headerGlow);
            g.fillRect (hd);
            g.setColour (c::line);
            g.fillRect (0, headerH - 1, getWidth(), 1);

            if (track.hasType (ids::Track) && track[ids::kind].toString() != "folder")
            {
                auto channelCard = juce::Rectangle<float> (8.0f, (float) headerH + 5.0f,
                                                           (float) getWidth() - 16.0f,
                                                           (float) controlStripHeight() - 10.0f);
                g.setColour (c::shadowSm);
                g.fillRoundedRectangle (channelCard.translated (0.0f, 1.5f), theme::radius::md);
                g.setGradientFill ({ c::surface2.brighter (0.035f), channelCard.getX(), channelCard.getY(),
                                     c::surface2.darker (0.025f), channelCard.getX(), channelCard.getBottom(), false });
                g.fillRoundedRectangle (channelCard, theme::radius::md);
                g.setColour (c::line);
                g.drawRoundedRectangle (channelCard, theme::radius::md, 1.0f);
                g.setGradientFill ({ tint.withAlpha (0.82f), channelCard.getX(), channelCard.getY(),
                                     c::accent2.withAlpha (0.25f), channelCard.getRight(), channelCard.getY(), false });
                g.fillRoundedRectangle (channelCard.getX() + 1.0f, channelCard.getY() + 1.0f,
                                        channelCard.getWidth() - 2.0f, 2.0f, 1.0f);
            }

            auto body = hd.reduced (theme::space::md, theme::space::sm);
            g.setColour (tint);
            g.fillRoundedRectangle (body.removeFromLeft (4).toFloat(), 2.0f);
            body.removeFromLeft (theme::space::sm);

            g.setColour (c::dim);
            g.setFont (theme::type::caption());
            const int n = deviceCount();
            const auto sub = kindLabel().toUpperCase()
                + (n > 0 ? juce::String::fromUTF8 ("  \xC2\xB7  ") + juce::String (n)
                           + (n == 1 ? " DEVICE" : " DEVICES")
                         : juce::String());
            g.drawText (sub, body.removeFromTop (13), juce::Justification::centredLeft, false);
            g.setColour (c::text);
            g.setFont (theme::type::display());
            g.drawText (track[ids::name].toString(), body, juce::Justification::centredLeft, true);

            if (catalogue != nullptr)
                return;

            if (embeddedEditor != nullptr)
                return;

            if (track.hasType (ids::Master))
                return;

            if (track[ids::kind].toString() == "folder")
            {
                g.setColour (c::dim);
                g.setFont (theme::type::body());
                g.drawText ("Visual organisation only - no audio path",
                            getLocalBounds().withTrimmedTop (headerH).reduced (theme::space::md),
                            juce::Justification::centredTop, false);
                return;
            }

            // Section header + the per-row captions give the strip a clear
            // hierarchy instead of a flat cluster of controls. One caption size
            // across the strip keeps it consistent.
            g.setColour (c::faint);
            g.setFont (theme::type::caption());
            g.drawText ("CHANNEL", channelHeaderRect, juce::Justification::centredLeft, false);

            g.setColour (c::dim);
            g.drawText ("VOL", volCapRect, juce::Justification::centredLeft, false);
            g.drawText (ProjectModel::getTrackDualPan (track) ? "PAN L" : "PAN",
                        panCapRect, juce::Justification::centredLeft, false);
            if (ProjectModel::getTrackDualPan (track))
                g.drawText ("PAN R", panRightCapRect,
                            juce::Justification::centredLeft, false);
            if (delaySlider.isVisible())
                g.drawText ("DLY", delayCapRect, juce::Justification::centredLeft, false);

            // Output level meter (dB-scaled, green→amber→red, with a peak-hold tick).
            if (! meterRect.isEmpty())
            {
                auto m = meterRect.toFloat();
                g.setColour (c::surface3.withAlpha (0.6f));
                g.fillRoundedRectangle (m, 2.0f);
                const float w = m.getWidth() * meterFrac (level);
                if (w > 0.0f)
                {
                    g.setColour (level > 0.89f ? c::rec : level > 0.6f ? c::accent2 : c::good);
                    g.fillRoundedRectangle (m.withWidth (juce::jmax (2.0f, w)), 2.0f);
                }
                const float hx = m.getX() + m.getWidth() * meterFrac (hold);
                g.setColour (hold > 0.89f ? c::rec : c::text.withAlpha (0.8f));
                g.fillRect (hx - 1.0f, m.getY(), 1.5f, m.getHeight());
            }

            // Divider under the control strip.
            g.setColour (c::line);
            g.fillRect (0, headerH + controlStripHeight() - 1, getWidth(), 1);
        }

        void resized() override
        {
            namespace s = theme::space;
            auto r = getLocalBounds();
            r.removeFromTop (headerH);

            if (catalogue != nullptr)
            {
                channelHeaderRect = volCapRect = panCapRect = panRightCapRect
                    = delayCapRect = meterRect = {};
                catalogue->setBounds (r);
                return;
            }

            if (embeddedEditor != nullptr)
            {
                channelHeaderRect = volCapRect = panCapRect = panRightCapRect
                    = delayCapRect = meterRect = {};
                // Two rows at every width: navigation + the device's name, then
                // the actions sharing the full width. One row squeezed the name
                // and three buttons into each other in the usual pane width.
                //   [← Chain] Organ
                //   [  Automate…  ] [ Plugin window ]
                const bool hasActions = automateButton.isVisible() || nativeEditorButton.isVisible();
                auto nav = r.removeFromTop (hasActions ? 2 * rowH + theme::space::xs + 8 : rowH + 8)
                               .reduced (theme::space::sm, 4);

                auto titleRow = nav.removeFromTop (rowH);
                const auto backFont = getLookAndFeel().getTextButtonFont (backButton, rowH);
                const int backW = juce::roundToInt (juce::GlyphArrangement::getStringWidth (
                                      backFont, backButton.getButtonText())) + 22;
                backButton.setBounds (titleRow.removeFromLeft (backW));
                titleRow.removeFromLeft (theme::space::sm);
                editorTitle.setBounds (titleRow);

                if (hasActions)
                {
                    nav.removeFromTop (theme::space::xs);
                    auto actions = nav.removeFromTop (rowH);
                    if (automateButton.isVisible() && nativeEditorButton.isVisible())
                    {
                        const int half = (actions.getWidth() - theme::space::xs) / 2;
                        automateButton.setBounds (actions.removeFromLeft (half));
                        actions.removeFromLeft (theme::space::xs);
                        nativeEditorButton.setBounds (actions);
                    }
                    else if (automateButton.isVisible())
                        automateButton.setBounds (actions);
                    else
                        nativeEditorButton.setBounds (actions);
                }
                scroller.setBounds (r);
                layoutEmbeddedEditor();
                return;
            }

            if (track.isValid() && track[ids::kind].toString() == "folder")
            {
                channelHeaderRect = volCapRect = panCapRect = panRightCapRect
                    = delayCapRect = meterRect = {};
                scroller.setBounds (r);
                return;
            }

            if (track.hasType (ids::Master))
            {
                channelHeaderRect = volCapRect = panCapRect = panRightCapRect
                    = delayCapRect = meterRect = {};
                scroller.setBounds (r);
                layoutChain();
                return;
            }

            // The channel strip comes next (hidden when no track). Every
            // slider row and button is a full-size press target.
            auto strip = r.removeFromTop (controlStripHeight()).reduced (s::md, s::sm);

            channelHeaderRect = strip.removeFromTop (12);
            strip.removeFromTop (s::xs);

            // Volume row: caption · slider · dB readout.
            auto volRow = strip.removeFromTop (rowH);
            volCapRect = volRow.removeFromLeft (30);
            dbLabel.setBounds (volRow.removeFromRight (52));
            volRow.removeFromRight (s::xs);
            volSlider.setBounds (volRow);

            strip.removeFromTop (s::xs);

            // Pan row: caption · slider · L/C/R readout.
            auto panRow = strip.removeFromTop (rowH);
            panCapRect = panRow.removeFromLeft (30);
            panLabel.setBounds (panRow.removeFromRight (52));
            panRow.removeFromRight (s::xs);
            panSlider.setBounds (panRow);

            if (ProjectModel::getTrackDualPan (track))
            {
                strip.removeFromTop (s::xs);
                auto rightPanRow = strip.removeFromTop (rowH);
                panRightCapRect = rightPanRow.removeFromLeft (38);
                panRightLabel.setBounds (rightPanRow.removeFromRight (52));
                rightPanRow.removeFromRight (s::xs);
                panRightSlider.setBounds (rightPanRow);
            }
            else
                panRightCapRect = {};

            if (delaySlider.isVisible())
            {
                strip.removeFromTop (s::xs);
                auto delayRow = strip.removeFromTop (rowH);
                delayCapRect = delayRow.removeFromLeft (30);
                delayLabel.setBounds (delayRow.removeFromRight (60));
                delayRow.removeFromRight (s::xs);
                delaySlider.setBounds (delayRow);
            }
            else
                delayCapRect = {};

            strip.removeFromTop (s::sm);

            // Mute / Solo / Arm / Hardware I/O row.
            auto btnRow = strip.removeFromTop (rowH);
            const int bw = 44;
            muteButton.setBounds (btnRow.removeFromLeft (bw));
            btnRow.removeFromLeft (s::xs);
            soloButton.setBounds (btnRow.removeFromLeft (bw));
            btnRow.removeFromLeft (s::xs);
            armButton.setBounds  (btnRow.removeFromLeft (bw));
            if (hwInsertButton.isVisible())
                hwInsertButton.setBounds (btnRow.removeFromRight (juce::jmin (56, btnRow.getWidth())));

            // Slim output level meter spanning the strip.
            strip.removeFromTop (s::sm);
            meterRect = strip.removeFromTop (6);

            scroller.setBounds (r);
            layoutChain();
        }

    private:
        static constexpr int headerH = 50;
        static constexpr int rowH    = theme::metrics::control;

        // The channel strip's height: its heading, volume, pan (two rows in
        // dual-pan mode), delay where the track has one, M / S / R and the meter.
        int controlStripHeight() const
        {
            namespace s = theme::space;
            int rows = 2;
            if (track.isValid() && ProjectModel::getTrackDualPan (track)) ++rows;
            if (delaySlider.isVisible()) ++rows;
            return 2 * s::sm                       // padding
                 + 12 + s::xs                      // heading
                 + rows * rowH + (rows - 1) * s::xs
                 + s::sm + rowH                    // M / S / R
                 + s::sm + 6;                      // meter
        }

        void showEmbeddedEditor (const juce::String& nodeId)
        {
            auto* instance = getInstance ? getInstance (nodeId) : nullptr;
            if (instance == nullptr)
                return;

            catalogue.reset();
            catalogueSlot.clear();
            closeEmbeddedEditor();

            editorNodeId = nodeId;
            nativeEditorOpen = false;
            {
                // Drop the maker's prefix ("Dish Soap Organ" -> "Organ") so the
                // part that names the device fits; the full name is the tooltip.
                const auto description = instance->getPluginDescription();
                auto title = description.name;
                const auto& maker = description.manufacturerName;
                if (maker.isNotEmpty() && title.startsWithIgnoreCase (maker + " ")
                    && title.length() > maker.length() + 1)
                    title = title.substring (maker.length() + 1);
                editorTitle.setText (title, juce::dontSendNotification);
                editorTitle.setTooltip (description.name);
            }
            embeddedEditor = std::make_unique<AutomatableParameterEditor> (
                *instance,
                [this] (int parameterIndex)
                {
                    if (onAutomateParameter && editorNodeId.isNotEmpty())
                        onAutomateParameter (editorNodeId, parameterIndex);
                });
            embeddedEditorNaturalWidth = juce::jmax (160, embeddedEditor->getWidth());
            embeddedEditorNaturalHeight = juce::jmax (120, embeddedEditor->getHeight());
            embeddedEditor->addKeyListener (this);
            scroller.setViewedComponent (embeddedEditor.get(), false);
            // The owned parameter ListBox virtualises and scrolls every row;
            // the outer viewport only sizes it to the available sidebar area.
            scroller.setScrollBarsShown (false, false);
            scroller.setVisible (true);
            backButton.setButtonText (juce::String::fromUTF8 ("\xE2\x86\x90 Chain"));
            backButton.setVisible (true);
            editorTitle.setVisible (true);
            nativeEditorButton.setVisible (true);
            automateButton.setVisible (instance->getParameters().size() > 0);
            showControls (false);
            resized();
            repaint();
            if (isShowing())
                backButton.grabKeyboardFocus();

            // Edit means "let me work on this plugin", so it reveals these
            // controls AND the plugin's own editor. The host reuses an open
            // window rather than stacking duplicates. A plugin with no custom
            // UI is skipped: its window would only repeat the generic controls
            // already on the left.
            if (instance->hasEditor() && onOpenEditor)
                onOpenEditor (nodeId);
        }

        // Every automatable parameter, not the first 32 - a large plugin's later
        // parameters used to be unreachable from automation entirely.
        void showAutomateMenu()
        {
            if (editorNodeId.isEmpty() || nativeEditorOpen)
                return;
            auto* instance = getInstance ? getInstance (editorNodeId) : nullptr;
            if (instance == nullptr)
                return;

            const auto& parameters = instance->getParameters();
            juce::PopupMenu menu;
            juce::PopupMenu page;
            int pageStart = 0, offered = 0;
            constexpr int perPage = 24;

            auto flushPage = [&]
            {
                if (page.getNumItems() == 0)
                    return;
                menu.addSubMenu (juce::String (pageStart + 1) + juce::String::fromUTF8 ("\xe2\x80\x93")
                                     + juce::String (offered),
                                 page);
                page = {};
            };

            for (int index = 0; index < parameters.size(); ++index)
            {
                auto* parameter = parameters[index];
                if (parameter == nullptr || ! parameter->isAutomatable())
                    continue;   // clearly unsupported: do not offer a dead lane
                if (offered > 0 && offered % perPage == 0)
                {
                    flushPage();
                    pageStart = offered;
                }
                ++offered;
                const auto name = parameter->getName (48);
                auto& target = parameters.size() > perPage ? page : menu;
                target.addItem (name.isNotEmpty() ? name : "Parameter " + juce::String (index + 1),
                    [safe = juce::Component::SafePointer<TrackInspector> (this),
                     nodeId = editorNodeId, index]
                    {
                        if (safe != nullptr && safe->onAutomateParameter)
                            safe->onAutomateParameter (nodeId, index);
                    });
            }
            if (parameters.size() > perPage)
                flushPage();

            if (offered == 0)
            {
                menu.addItem ("No automatable parameters", false, false, nullptr);
            }
            menu.showMenuAsync (juce::PopupMenu::Options()
                                    .withTargetComponent (&automateButton));
        }

        void showNativeEditor (ProjectModel::NativeModule module)
        {
            auto* processor = getNativeProcessor ? getNativeProcessor (track, module) : nullptr;
            if (processor == nullptr)
                return;

            catalogue.reset();
            catalogueSlot.clear();
            closeEmbeddedEditor();
            nativeEditorOpen = true;
            editorNodeId.clear();
            editorTitle.setText (module == ProjectModel::NativeModule::eq ? "Channel EQ"
                               : module == ProjectModel::NativeModule::compressor
                                   ? "Channel Compressor" : "Master Limiter",
                                 juce::dontSendNotification);
            if (auto* custom = processor->createEditorAndMakeActive())
                embeddedEditor.reset (custom);
            else
                embeddedEditor = std::make_unique<juce::GenericAudioProcessorEditor> (*processor);
            nativeEditorInitialState.reset();
            processor->getStateInformation (nativeEditorInitialState);
            embeddedEditorNaturalWidth = juce::jmax (160, embeddedEditor->getWidth());
            embeddedEditorNaturalHeight = juce::jmax (120, embeddedEditor->getHeight());
            embeddedEditor->addKeyListener (this);
            scroller.setViewedComponent (embeddedEditor.get(), false);
            scroller.setScrollBarsShown (true, true);
            scroller.setVisible (true);
            backButton.setButtonText (juce::String::fromUTF8 ("\xE2\x86\x90 Chain"));
            backButton.setVisible (true);
            editorTitle.setVisible (true);
            nativeEditorButton.setVisible (false);
            automateButton.setVisible (false);
            showControls (false);
            resized();
            repaint();
            if (isShowing())
                backButton.grabKeyboardFocus();
        }

        void closeEmbeddedEditor()
        {
            if (embeddedEditor == nullptr)
                return;
            bool stateChanged = false;
            if (nativeEditorOpen)
            {
                juce::MemoryBlock currentState;
                if (auto* processor = embeddedEditor->getAudioProcessor())
                    processor->getStateInformation (currentState);
                stateChanged = currentState != nativeEditorInitialState;
            }
            embeddedEditor->removeKeyListener (this);
            scroller.setViewedComponent (nullptr, false);
            releaseHostedEditor (embeddedEditor);
            nativeEditorOpen = false;
            nativeEditorInitialState.reset();
            embeddedEditorNaturalWidth = 0;
            embeddedEditorNaturalHeight = 0;
            editorNodeId.clear();
            editorTitle.setText ({}, juce::dontSendNotification);
            editorTitle.setVisible (false);
            nativeEditorButton.setVisible (false);
            automateButton.setVisible (false);
            if (stateChanged && ! suppressNativeEditorStateCallback
                && onNativeEditorStateChanged)
                onNativeEditorStateChanged();
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key == juce::KeyPress::escapeKey
                && (embeddedEditor != nullptr || catalogue != nullptr))
            {
                showDeviceChain();
                return true;
            }
            return juce::Component::keyPressed (key);
        }

        bool keyPressed (const juce::KeyPress& key, juce::Component*) override
        {
            if (key == juce::KeyPress::escapeKey
                && (embeddedEditor != nullptr || catalogue != nullptr))
            {
                showDeviceChain();
                return true;
            }
            return false;
        }

        static juce::String dbText (float db)
        {
            if (db <= -59.5f) return juce::String::fromUTF8 ("-\xE2\x88\x9E dB");   // -∞
            return (db > 0.0f ? "+" : "") + juce::String (db, 1) + " dB";
        }

        static juce::String delayText (float milliseconds)
        {
            if (std::abs (milliseconds) < 0.05f) return "0.0 ms";
            return (milliseconds > 0.0f ? "+" : "")
                + juce::String (milliseconds, 1) + " ms";
        }

        // Linear amplitude → 0..1 bar fraction on a dB scale (floor -48 dB), so
        // quiet signal still reads — a flat linear meter looks dead.
        static float meterFrac (float lin)
        {
            if (lin <= 0.0f) return 0.0f;
            const float db = 20.0f * std::log10 (lin);
            return juce::jlimit (0.0f, 1.0f, (db + 48.0f) / 48.0f);
        }

        // "C" centred, else "L"/"R" + percent toward that side.
        static juce::String panText (float pan)
        {
            const int p = (int) std::round (std::abs (pan) * 100.0f);
            if (p == 0) return "C";
            return (pan < 0.0f ? "L" : "R") + juce::String (p);
        }

        juce::String kindLabel() const
        {
            if (track.hasType (ids::Master)) return "Master bus";
            const auto k = track[ids::kind].toString();
            if (k == "midi")   return "MIDI track";
            if (k == "bus")    return "Bus";
            if (k == "return") return "Return";
            if (k == "vca")    return "VCA";
            if (k == "folder") return "Folder";
            return "Audio track";
        }

        int deviceCount() const
        {
            auto plugs = ProjectModel::getPlugins (track);
            const auto native = ProjectModel::getNativeStrip (track);
            return (plugs.isValid() ? plugs.getNumChildren() : 0)
                 + (native.isValid() ? native.getNumChildren() : 0);
        }

        void showControls (bool on)
        {
            on = on && track.hasType (ids::Track);
            volSlider.setVisible (on);
            dbLabel.setVisible (on);
            panSlider.setVisible (on);
            panLabel.setVisible (on);
            const bool dual = on && track.isValid()
                && ProjectModel::getTrackDualPan (track);
            panRightSlider.setVisible (dual);
            panRightLabel.setVisible (dual);
            const bool canDelay = on && track.isValid()
                && (track[ids::kind].toString() == "audio"
                    || track[ids::kind].toString() == "midi");
            delaySlider.setVisible (canDelay);
            delayLabel.setVisible (canDelay);
            muteButton.setVisible (on);
            soloButton.setVisible (on);
            // Arm is audio/MIDI only.
            const bool canArm = on && track.isValid()
                && (track[ids::kind].toString() == "audio" || track[ids::kind].toString() == "midi");
            armButton.setVisible (canArm);
            const bool canHw = on && track.isValid()
                && track[ids::kind].toString() != "vca"
                && track[ids::kind].toString() != "folder";
            hwInsertButton.setVisible (canHw);
        }

        // Pull the live track state into the controls (no echo back to the model).
        void syncControls()
        {
            if (! track.isValid()) return;
            const float db = (float) track.getProperty (ids::gainDb, 0.0);
            volSlider.setValue (db, juce::dontSendNotification);
            dbLabel.setText (dbText (db), juce::dontSendNotification);
            const bool dual = ProjectModel::getTrackDualPan (track);
            const float pan = dual ? ProjectModel::getTrackPanLeft (track)
                                   : ProjectModel::getTrackPan (track);
            panSlider.setValue (pan, juce::dontSendNotification);
            panLabel.setText (panText (pan), juce::dontSendNotification);
            const float panRight = ProjectModel::getTrackPanRight (track);
            panRightSlider.setValue (panRight, juce::dontSendNotification);
            panRightLabel.setText (panText (panRight), juce::dontSendNotification);
            const float delay = ProjectModel::getTrackDelayMs (track);
            delaySlider.setValue (delay, juce::dontSendNotification);
            delayLabel.setText (delayText (delay), juce::dontSendNotification);
            panSlider.setDoubleClickReturnValue (true, dual ? -1.0 : 0.0);
            panSlider.setTooltip (dual ? "Dual pan: left input position"
                                       : "Pan (double-click to centre)");
            panRightSlider.setVisible (dual);
            panRightLabel.setVisible (dual);
            resized();
            muteButton.setToggleState ((bool) track.getProperty (ids::mute,  false), juce::dontSendNotification);
            soloButton.setToggleState ((bool) track.getProperty (ids::solo,  false), juce::dontSendNotification);
            armButton.setToggleState  ((bool) track.getProperty (ids::armed, false), juce::dontSendNotification);
            {
                const auto hw = ProjectModel::getTrackHardwareInsert (track);
                const auto midiOut = ProjectModel::getTrackMidiOutDevice (track);
                const bool active = hw.isActive() || midiOut.isNotEmpty();
                hwInsertButton.setColour (juce::TextButton::buttonColourId,
                                          active ? theme::colour::accent : theme::colour::surface3);
                hwInsertButton.setColour (juce::TextButton::textColourOffId,
                                          active ? theme::colour::accentInk : theme::colour::dim);
                juce::String tip = "Hardware I/O";
                if (hw.isActive())
                    tip += " | Insert: Out " + juce::String (hw.outChannel + 1)
                         + " -> In " + juce::String (hw.inChannel + 1)
                         + " (" + juce::String (hw.latencySamples) + " smp PDC)";
                if (midiOut.isNotEmpty())
                    tip += " | External MIDI Out active";
                hwInsertButton.setTooltip (tip);
            }
        }

        // Keep controls + header in sync with external edits (undo, mixer, etc.).
        void valueTreePropertyChanged (juce::ValueTree& v, const juce::Identifier& id) override
        {
            if (v != track) return;
            if (id == ids::name) repaint();
            else if (id == ids::gainDb || id == ids::pan || id == ids::panLeft
                     || id == ids::panRight || id == ids::panMode || id == ids::mute
                     || id == ids::solo || id == ids::armed || id == ids::trackDelayMs
                     || id == ids::hwInsertOn || id == ids::hwInsertOutChannel
                     || id == ids::hwInsertInChannel || id == ids::hwInsertLatency
                     || id == ids::midiOutDevice || id == ids::midiOutChannel)
                syncControls();
        }
        void valueTreeChildAdded   (juce::ValueTree& p, juce::ValueTree&) override        { if (p == ProjectModel::getPlugins (track)) onChainChanged(); }
        void valueTreeChildRemoved (juce::ValueTree& p, juce::ValueTree&, int) override   { if (p == ProjectModel::getPlugins (track)) onChainChanged(); }

        // A plugin was added/removed: repaint the header count and (deferred, so the
        // chain panel has rebuilt its rows first) re-size the chain to its new
        // height so the viewport can actually scroll to the extra devices.
        void onChainChanged()
        {
            repaint();
            juce::Component::SafePointer<TrackInspector> sp (this);
            juce::MessageManager::callAsync ([sp] { if (sp != nullptr) sp->layoutChain(); });
        }

        void layoutChain()
        {
            if (chain == nullptr) return;
            const int w = juce::jmax (160, scroller.getMaximumVisibleWidth());
            chain->setSize (w, juce::jmax (scroller.getHeight(), chain->preferredHeight()));
        }

        void layoutEmbeddedEditor()
        {
            if (embeddedEditor == nullptr) return;
            const int w = nativeEditorOpen
                ? juce::jmax (embeddedEditorNaturalWidth, scroller.getMaximumVisibleWidth())
                : juce::jmax (160, scroller.getMaximumVisibleWidth());
            embeddedEditor->setSize (w, juce::jmax (scroller.getHeight(),
                                                    embeddedEditorNaturalHeight));
        }

        ProjectModel& model;
        PluginHost&   host;
        AppSettings&  settings;
        juce::ValueTree track;
        juce::String    shownId;

        // Channel strip.
        struct ReadoutReset final : juce::MouseListener
        {
            std::function<void (juce::Component*)> onPress;
            void mouseUp (const juce::MouseEvent& e) override
            {
                if (e.mouseWasClicked() && onPress) onPress (e.eventComponent);
            }
        };
        ReadoutReset     readoutReset;
        juce::Slider     volSlider, panSlider, panRightSlider, delaySlider;
        juce::Label      dbLabel, panLabel, panRightLabel, delayLabel;
        juce::TextButton muteButton { "M" }, soloButton { "S" }, armButton { "R" },
                         hwInsertButton { "HW" };
        juce::Rectangle<int> channelHeaderRect, volCapRect, panCapRect,
                             panRightCapRect, delayCapRect, meterRect;
        float level = 0.0f, hold = 0.0f;   // live output meter (peak + slow-decay hold)

        juce::Viewport scroller;
        std::unique_ptr<PluginChainPanel> chain;
        std::unique_ptr<PluginBrowserPanel> catalogue;
        juce::TextButton backButton;
        juce::Label editorTitle;
        juce::TextButton nativeEditorButton;
        juce::TextButton automateButton;
        juce::String catalogueSlot;
        juce::String editorNodeId;
        std::unique_ptr<juce::AudioProcessorEditor> embeddedEditor;
        bool nativeEditorOpen = false;
        bool suppressNativeEditorStateCallback = false;
        juce::MemoryBlock nativeEditorInitialState;
        int embeddedEditorNaturalWidth = 0;
        int embeddedEditorNaturalHeight = 0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TrackInspector)
    };
}
