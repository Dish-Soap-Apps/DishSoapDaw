#include "PluginChainPanel.h"
#include "PluginChainReorder.h"
#include "../presets/PresetManager.h"
#include "theme/Tokens.h"
#include "ActionButton.h"
#include "ChainSpine.h"

#include <algorithm>

namespace dishsoap
{
    using namespace juce;
    namespace c = theme::colour;
    namespace s = theme::space;

    // A device card: its name on the first line, then a line holding its
    // status and its buttons, every button a full-size press target.
    static constexpr int control   = theme::metrics::control;
    static constexpr int nameLine  = 20;
    static constexpr int rowHeight = 4 + nameLine + control + 4;
    static constexpr int headingHeight = 18;
    static constexpr int nativeRowHeight = control;
    static constexpr int manageRowHeight = control + 4;

    // A plugin's icon tint — by slot, then by effect category (matches the spine
    // colours so the chain reads at a glance).
    static Colour pluginTint (const ValueTree& node)
    {
        const auto slot = node[ids::slot].toString();
        if (slot == pluginslot::instrument) return c::tSyn;    // purple
        if (slot == pluginslot::midifx)     return c::tVox;    // cyan
        const auto n = node[ids::name].toString();
        if (n.containsIgnoreCase ("eq"))                                            return c::tKeys; // blue
        if (n.containsIgnoreCase ("comp") || n.containsIgnoreCase ("limit")
            || n.containsIgnoreCase ("dyn") || n.containsIgnoreCase ("gate")
            || n.containsIgnoreCase ("duck"))                                      return c::tBass; // teal
        if (n.containsIgnoreCase ("reverb") || n.containsIgnoreCase ("delay")
            || n.containsIgnoreCase ("dist") || n.containsIgnoreCase ("crush")
            || n.containsIgnoreCase ("amp"))                                        return c::tDrum; // coral
        return c::tKeys;
    }

    // A signal-flow pill (the "MIDI in" / "Output → Master" bookends).
    static void drawPill (Graphics& g, Rectangle<int> area, const String& text,
                          Colour accent, bool filled)
    {
        auto pill = area.withSizeKeepingCentre (jmin (area.getWidth(), 200), 22).toFloat();
        if (filled)
        {
            g.setColour (accent.withAlpha (0.12f));
            g.fillRoundedRectangle (pill, 4.0f);
        }
        g.setColour (filled ? accent.withAlpha (0.45f) : c::line);
        g.drawRoundedRectangle (pill.reduced (0.5f), 4.0f, 1.0f);
        g.setColour (filled ? accent : c::dim);
        g.setFont (theme::type::caption());
        g.drawText (text, pill, Justification::centred);
    }

    // ── Row ─────────────────────────────────────────────────────────────────────
    void PluginChainPanel::IconButton::paintButton (Graphics& g, bool highlighted, bool down)
    {
        const bool enabled = isEnabled();
        highlighted = highlighted && enabled;
        down = down && enabled;
        auto b = getLocalBounds().toFloat().reduced (1.0f);

        if (highlighted || down)
        {
            g.setColour (c::text.withAlpha (down ? 0.10f : 0.06f));
            g.fillRoundedRectangle (b, theme::radius::sm);
        }
        if (enabled && hasKeyboardFocus (true))
        {
            g.setColour (c::focusRing);
            g.drawRoundedRectangle (b.reduced (0.5f), theme::radius::sm, 1.5f);
        }

        const auto ctr = b.getCentre();
        const auto ink = (highlighted ? c::text : c::dim).withMultipliedAlpha (enabled ? 1.0f : 0.35f);
        const PathStrokeType stroke (1.5f, PathStrokeType::curved, PathStrokeType::rounded);

        switch (glyph)
        {
            case Glyph::power:
            {
                // Filled dot = on; hollow ring = bypassed.
                const float r = 4.5f;
                if (getToggleState())
                {
                    g.setColour (c::good.withAlpha (0.22f));
                    g.fillEllipse (ctr.x - r - 3.0f, ctr.y - r - 3.0f, (r + 3.0f) * 2.0f, (r + 3.0f) * 2.0f);
                    g.setColour (c::good);
                    g.fillEllipse (ctr.x - r, ctr.y - r, r * 2.0f, r * 2.0f);
                }
                else
                {
                    g.setColour (highlighted ? c::text : c::faint);
                    g.drawEllipse (ctr.x - r, ctr.y - r, r * 2.0f, r * 2.0f, 1.5f);
                }
                break;
            }
            case Glyph::editor:
            {
                // A window with an arrow leaving its corner: "open in a window".
                Path p;
                p.startNewSubPath (ctr.x + 1.0f, ctr.y - 5.0f);
                p.lineTo (ctr.x + 5.0f, ctr.y - 5.0f);
                p.lineTo (ctr.x + 5.0f, ctr.y - 1.0f);
                p.startNewSubPath (ctr.x + 5.0f, ctr.y - 5.0f);
                p.lineTo (ctr.x - 0.5f, ctr.y + 0.5f);
                p.startNewSubPath (ctr.x + 3.0f, ctr.y + 1.5f);
                p.lineTo (ctr.x + 3.0f, ctr.y + 5.0f);
                p.lineTo (ctr.x - 5.0f, ctr.y + 5.0f);
                p.lineTo (ctr.x - 5.0f, ctr.y - 3.0f);
                p.lineTo (ctr.x - 1.5f, ctr.y - 3.0f);
                g.setColour (ink);
                g.strokePath (p, stroke);
                break;
            }
            case Glyph::more:
            {
                g.setColour (ink);
                for (int i = -1; i <= 1; ++i)
                    g.fillEllipse (ctr.x + (float) i * 5.0f - 1.4f, ctr.y - 1.4f, 2.8f, 2.8f);
                break;
            }
            case Glyph::sidechain:
            {
                // An arrow entering from the side into a bar: an external input.
                const auto tint = getToggleState() ? c::tBass : ink;
                Path p;
                p.startNewSubPath (ctr.x - 5.5f, ctr.y);
                p.lineTo (ctr.x + 1.5f, ctr.y);
                p.startNewSubPath (ctr.x - 1.5f, ctr.y - 3.0f);
                p.lineTo (ctr.x + 1.5f, ctr.y);
                p.lineTo (ctr.x - 1.5f, ctr.y + 3.0f);
                p.startNewSubPath (ctr.x + 4.5f, ctr.y - 5.0f);
                p.lineTo (ctr.x + 4.5f, ctr.y + 5.0f);
                g.setColour (tint);
                g.strokePath (p, stroke);
                break;
            }
        }
    }

    PluginChainPanel::Row::Row (PluginChainPanel& owner, ValueTree n)
        : panel (owner), node (n)
    {
        addAndMakeVisible (nameLabel);
        nameLabel.setFont (theme::type::heading());
        nameLabel.setMinimumHorizontalScale (1.0f);   // ellipsise rather than squash
        nameLabel.setBorderSize ({});
        nameLabel.setInterceptsMouseClicks (false, false);   // let the card receive the drag

        addAndMakeVisible (statusLabel);
        statusLabel.setFont (theme::type::meta());
        statusLabel.setMinimumHorizontalScale (1.0f);
        statusLabel.setBorderSize ({});
        statusLabel.setInterceptsMouseClicks (false, false);

        addAndMakeVisible (onButton);
        onButton.setTitle ("Device on");
        onButton.setClickingTogglesState (true);
        onButton.onClick = [this]
        {
            panel.model.undo.beginNewTransaction ("Bypass plugin");
            panel.model.setPluginEnabled (node, onButton.getToggleState());
        };

        // Multi-plugin slots (MIDI-FX, audio-FX) reorder by grip-dragging the card;
        // the single instrument slot has nothing to reorder against.
        reorderable = node[ids::slot].toString() != pluginslot::instrument;
        // Clicking anywhere on the card opens its controls (dragging still
        // reorders), so the pointing hand fits every card.
        setMouseCursor (MouseCursor::PointingHandCursor);

        addAndMakeVisible (editButton);
        editButton.setTitle ("Edit");
        editButton.onClick = [this]
        {
            if (panel.onOpenEditor) panel.onOpenEditor (node[ids::id]);
        };

        addAndMakeVisible (menuButton);
        menuButton.setTitle ("Plugin actions");
        menuButton.setTooltip ("Plugin actions: move, sidechain, retry, or remove");
        menuButton.onClick = [this] { panel.showRowMenu (node); };

        addChildComponent (sidechainButton);
        sidechainButton.setTitle ("Sidechain input");
        sidechainButton.onClick = [this] { panel.showSidechainMenu (node, sidechainButton); };

        refresh();
    }

    void PluginChainPanel::Row::refresh()
    {
        const bool missing = isMissing();
        missingCached = missing;
        const bool enabled = (bool) node.getProperty (ids::enabled, true);
        const auto name = node[ids::name].toString();
        const auto desc = PluginHost::descFromXml (node[ids::desc].toString());

        // "Dish Soap Compressor" -> "Compressor": the maker is already on the
        // status line, and repeating it on every card is what pushed the
        // distinguishing part of the name off the edge.
        auto shownName = name;
        if (desc && desc->manufacturerName.isNotEmpty()
            && name.startsWithIgnoreCase (desc->manufacturerName + " ")
            && name.length() > desc->manufacturerName.length() + 1)
            shownName = name.substring (desc->manufacturerName.length() + 1);
        nameLabel.setText (shownName, dontSendNotification);
        nameLabel.setColour (Label::textColourId, missing ? c::rec
                                                          : enabled ? c::text : c::faint);

        // Second line: the most useful fact about the device right now.
        const auto keyId = ProjectModel::getPluginSidechain (node);
        const auto key = keyId.isNotEmpty() ? panel.model.getTrackById (keyId) : ValueTree();
        String status;
        if (missing)
            status = "Missing - saved state kept";
        else if (! enabled)
            status = "Bypassed";
        else if (key.isValid())
            status = String::fromUTF8 ("Sidechain \xE2\x86\x90 ") + key[ids::name].toString();
        else if (desc)
            status = desc->manufacturerName.isNotEmpty()
                ? desc->manufacturerName + String::fromUTF8 (" \xC2\xB7 ") + desc->pluginFormatName
                : desc->pluginFormatName;
        statusLabel.setText (status, dontSendNotification);
        statusLabel.setColour (Label::textColourId, missing ? c::rec : c::faint);

        onButton.setToggleState (enabled, dontSendNotification);
        onButton.setTooltip (enabled ? "On - click to bypass" : "Bypassed - click to turn on");
        editButton.setEnabled (! missing);
        auto* instance = panel.getInstance ? panel.getInstance (node[ids::id].toString()) : nullptr;
        auto* bus = instance != nullptr && instance->getBusCount (true) > 1 ? instance->getBus (true, 1) : nullptr;
        supportsKey = panel.track.hasType (ids::Track) && node[ids::slot].toString() == pluginslot::audiofx
            && bus != nullptr && (bus->isLayoutSupported (AudioChannelSet::stereo())
                                   || bus->isLayoutSupported (AudioChannelSet::mono()));
        sidechainButton.setToggleState (key.isValid(), dontSendNotification);
        sidechainButton.setTooltip (! key.isValid() ? "Choose an external sidechain track"
            : "Sidechain: " + key[ids::name].toString() + " (click to change)");
        resized();
        repaint();

        if (missing)
        {
            auto detail = String ("Saved state is preserved; this slot is bypassed. ")
                        + "Use the menu to retry after installing or rescanning the plugin.";
            if (desc)
                detail = desc->name + " (" + desc->pluginFormatName + ")\n" + detail;
            setTooltip (detail);
            editButton.setTooltip ("The editor is unavailable until the plugin loads");
        }
        else
        {
            setTooltip (name + " - click to show its controls"
                        + (reorderable ? ", drag to reorder" : ""));
            editButton.setTooltip ("Show controls");
        }
    }

    bool PluginChainPanel::Row::isMissing() const
    {
        return panel.getInstance != nullptr
            && panel.getInstance (node[ids::id].toString()) == nullptr;
    }

    void PluginChainPanel::Row::paint (Graphics& g)
    {
        const bool enabled = (bool) node.getProperty (ids::enabled, true);
        auto card = getLocalBounds().toFloat().reduced (1.0f, 2.0f);
        const float rr = theme::radius::md;

        const bool hover = isMouseOver (true) && ! dragging;
        g.setColour (dragging || hover ? c::surface3
                                       : c::surface2.withMultipliedAlpha (enabled ? 1.0f : 0.6f));
        g.fillRoundedRectangle (card, rr);
        g.setColour (isMissing() ? c::rec.withAlpha (0.85f)
                                 : dragging ? c::accent : c::lineSoft);
        g.drawRoundedRectangle (card.reduced (0.5f), rr, 1.0f);

        // A slim stripe in the device's category colour, so a chain scans by kind.
        g.setColour (pluginTint (node).withAlpha (enabled ? 0.9f : 0.35f));
        g.fillRoundedRectangle (card.getX() + 3.0f, card.getY() + 8.0f, 2.5f, card.getHeight() - 16.0f, 1.25f);

        // Grip dots (drag affordance) on reorderable cards.
        if (reorderable)
        {
            const float x = card.getX() + 9.0f;
            g.setColour (isMouseOver (true) || dragging ? c::text : c::dim);
            for (int col = 0; col < 2; ++col)
                for (int dot = 0; dot < 3; ++dot)
                    g.fillEllipse (x + (float) col * 5.0f,
                                   card.getCentreY() - 7.25f + (float) dot * 6.0f, 2.5f, 2.5f);
        }
    }

    void PluginChainPanel::Row::resized()
    {
        // [stripe][grip][power]  Name (the whole top line)
        //                        status ........ [key][editor][more]
        // The name never shares its line with buttons, and every action is a
        // fixed-size icon, so nothing has to truncate except an unusually
        // long name (full name in the tooltip).
        constexpr int icon = control, gap = 2;
        auto r = getLocalBounds().reduced (4, 4);
        r.removeFromLeft (reorderable ? 18 : 6);

        onButton.setBounds (r.removeFromLeft (control).withSizeKeepingCentre (control, control));
        r.removeFromLeft (6);
        r.removeFromRight (2);

        nameLabel.setBounds (r.removeFromTop (nameLine));
        auto bottom = r.withSizeKeepingCentre (r.getWidth(), icon);

        menuButton.setBounds (bottom.removeFromRight (icon));
        bottom.removeFromRight (gap);
        editButton.setBounds (bottom.removeFromRight (icon));
        sidechainButton.setVisible (supportsKey);
        if (supportsKey)
        {
            bottom.removeFromRight (gap);
            sidechainButton.setBounds (bottom.removeFromRight (icon));
        }
        bottom.removeFromRight (6);
        // One line only: a Label allows as many lines as its height fits.
        statusLabel.setBounds (bottom.withSizeKeepingCentre (bottom.getWidth(),
                                   juce::roundToInt (statusLabel.getFont().getHeight()) + 2));
    }

    void PluginChainPanel::Row::mouseDown (const MouseEvent&)
    {
        dragCancelled = false;
    }

    void PluginChainPanel::Row::mouseDrag (const MouseEvent& e)
    {
        if (! reorderable || dragCancelled) return;
        if (! dragging && e.getDistanceFromDragStart() < 5) return;   // ignore tiny jitters
        dragging = true;
        // Keep the card under the exact point the user grabbed (no jump-to-centre).
        panel.dragRowTo (*this, e.getEventRelativeTo (&panel).position.toInt().y,
                         e.getMouseDownPosition().y);
    }

    void PluginChainPanel::Row::mouseUp (const MouseEvent& e)
    {
        const bool cancelled = dragCancelled;
        dragCancelled = false;
        if (dragging)
        {
            dragging = false;
            panel.dropRow (*this);
            return;
        }

        // A plain click on the card (not a drag, not on one of its buttons)
        // opens the device's controls - the same as the small editor icon,
        // which was easy to miss.
        if (! cancelled && e.mouseWasClicked() && e.mods.isLeftButtonDown()
            && ! isMissing() && panel.onOpenEditor)
            panel.onOpenEditor (node[ids::id]);
    }

    void PluginChainPanel::Row::mouseEnter (const MouseEvent&) { repaint(); }
    void PluginChainPanel::Row::mouseExit  (const MouseEvent&) { repaint(); }

    // ── Panel ───────────────────────────────────────────────────────────────────
    PluginChainPanel::PluginChainPanel (ProjectModel& m, PluginHost& h, ValueTree t)
        : model (m), host (h), track (t)
    {
        model.state.addListener (this);

        for (auto* hdr : { &midiHeader, &instHeader, &nativeHeader, &audioHeader })
        {
            addAndMakeVisible (*hdr);
            hdr->setFont (theme::type::ui (11.0f, true));
            hdr->setColour (Label::textColourId, c::dim);
        }

        auto setupAdd = [this] (TextButton& b, String slot, PluginHost::PluginCategory cat, String label)
        {
            b.setButtonText (label);
            b.setColour (TextButton::buttonColourId, c::surface.brighter (0.04f));
            b.setColour (TextButton::textColourOffId, c::dim);
            addAndMakeVisible (b);
            // Prefer the rich browser (host-provided); fall back to the quick menu.
            b.onClick = [this, slot, cat] { if (onBrowse) onBrowse (slot); else showAddMenu (slot, cat); };
        };
        setupAdd (addMidiButton,  pluginslot::midifx,     PluginHost::PluginCategory::effects,     "+ MIDI effect");
        setupAdd (addInstButton,  pluginslot::instrument, PluginHost::PluginCategory::instruments, "+ Instrument");
        setupAdd (addAudioButton, pluginslot::audiofx,    PluginHost::PluginCategory::effects,     "+ Effect");

        auto setupNative = [this] (TextButton& body, TextButton& power,
                                   ProjectModel::NativeModule module, const String& tip)
        {
            addAndMakeVisible (body);
            body.setTooltip (tip);
            body.onClick = [this, module]
            {
                if (onOpenNativeEditor) onOpenNativeEditor (module);
            };
            addAndMakeVisible (power);
            power.setClickingTogglesState (true);
            power.setColour (TextButton::buttonOnColourId, c::good);
            power.setTooltip ("Enable or exactly bypass this fixed channel module");
            auto* powerButton = &power;
            power.onClick = [this, module, powerButton]
            {
                model.undo.beginNewTransaction ("Toggle native channel module");
                model.setNativeModuleEnabled (track, module, powerButton->getToggleState());
            };
        };
        setupNative (nativeEqButton, nativeEqPower, ProjectModel::NativeModule::eq,
                     "Open the fixed Master EQ in Devices");
        setupNative (nativeCompButton, nativeCompPower, ProjectModel::NativeModule::compressor,
                     "Open the fixed Master compressor in Devices");
        setupNative (nativeLimiterButton, nativeLimiterPower, ProjectModel::NativeModule::limiter,
                     "Open the fixed Master limiter in Devices");

        addAndMakeVisible (manageButton);
        manageButton.onClick = [this]
        {
            if (onManagePlugins) onManagePlugins();
            else                 host.scanWithProgress();
        };

        rebuildRows();
        refreshNativeStrip();
        startTimerHz (4); // reflect recovery performed from a separate Plugin Manager window
        setSize (400, 380);
    }

    PluginChainPanel::~PluginChainPanel()
    {
        stopTimer();
        model.state.removeListener (this);
    }

    void PluginChainPanel::refreshAvailability()
    {
        for (auto* bucket : { &midiRows, &instRows, &audioRows })
            for (auto& row : *bucket)
                row->refresh();
        repaint();
    }

    void PluginChainPanel::refreshNativeStrip()
    {
        const bool acceptsInstrument = ProjectModel::canAddInstrument (track);
        addInstButton.setEnabled (acceptsInstrument);
        addInstButton.setTooltip (acceptsInstrument ? "Add an instrument to this MIDI track"
                                                    : "Add instruments to a MIDI track");
        const bool supported = ProjectModel::supportsNativeStrip (track);
        const bool master = track.hasType (ids::Master);
        nativeHeader.setVisible (supported);
        nativeEqButton.setVisible (supported);
        nativeEqPower.setVisible (supported);
        nativeCompButton.setVisible (supported);
        nativeCompPower.setVisible (supported);
        nativeLimiterButton.setVisible (master);
        nativeLimiterPower.setVisible (master);
        nativeEqPower.setToggleState (ProjectModel::getNativeModuleEnabled (
            track, ProjectModel::NativeModule::eq), dontSendNotification);
        nativeCompPower.setToggleState (ProjectModel::getNativeModuleEnabled (
            track, ProjectModel::NativeModule::compressor), dontSendNotification);
        nativeLimiterPower.setToggleState (ProjectModel::getNativeModuleEnabled (
            track, ProjectModel::NativeModule::limiter), dontSendNotification);
    }

    void PluginChainPanel::timerCallback()
    {
        if (dragRow != nullptr)
        {
            const auto screen = Desktop::getInstance().getMainMouseSource()
                                    .getScreenPosition().roundToInt();
            if (auto* viewport = findParentComponentOfClass<Viewport>())
            {
                const auto inViewport = viewport->getLocalPoint (nullptr, screen);
                viewport->autoScroll (inViewport.x, inViewport.y, 28, 12);
            }

            // Scrolling changes the panel-space coordinate under a stationary
            // pointer, so recompute it every tick and advance the same marker.
            const auto inPanel = getLocalPoint (nullptr, screen);
            dragRowTo (*dragRow, inPanel.y, dragGrabOffsetY);
            return;
        }

        for (auto* bucket : { &midiRows, &instRows, &audioRows })
            for (auto& row : *bucket)
                if (row->missingCached != row->isMissing())
                {
                    refreshAvailability();
                    return;
                }
    }

    void PluginChainPanel::rebuildRows()
    {
        cancelRowDrag();
        midiRows.clear(); instRows.clear(); audioRows.clear();
        if (auto chain = ProjectModel::getPlugins (track); chain.isValid())
            for (auto node : chain)
            {
                const auto slot = node[ids::slot].toString();
                auto& bucket = slot == pluginslot::midifx     ? midiRows
                             : slot == pluginslot::instrument ? instRows
                                                              : audioRows;   // default + backfill
                auto row = std::make_unique<Row> (*this, node);
                addAndMakeVisible (*row);
                bucket.push_back (std::move (row));
            }
        resized();
        repaint();
    }

    void PluginChainPanel::showAddMenu (String slot, PluginHost::PluginCategory cat)
    {
        if (slot == pluginslot::instrument && ! ProjectModel::canAddInstrument (track))
            return;

        auto menu = host.makeFilteredMenu (1000, menuOrder, cat);
        if (menuOrder.empty())
            menu.addItem (1, "(no plugins found - Rescan...)", false);

        menu.showMenuAsync (PopupMenu::Options(),
            [safe = Component::SafePointer<PluginChainPanel> (this), slot, order = menuOrder] (int result)
            {
                if (safe == nullptr) return;
                const int index = result - 1000;
                if (index < 0 || index >= (int) order.size())
                    return;
                const auto& desc = order[(size_t) index];
                safe->model.undo.beginNewTransaction ("Add plugin");
                safe->model.addPlugin (safe->track, PluginHost::descToXml (desc), desc.name, slot);
            });
    }

    void PluginChainPanel::showSidechainMenu (ValueTree node, Component& anchor)
    {
        PopupMenu menu;
        menu.addSectionHeader ("External sidechain input");
        const auto current = ProjectModel::getPluginSidechain (node);
        menu.addItem (1, "None", true, current.isEmpty());
        std::vector<String> sources;
        for (const auto candidate : model.tracks())
        {
            if (candidate == track || candidate[ids::kind].toString() == "vca") continue;
            const auto id = candidate[ids::id].toString();
            sources.push_back (id);
            menu.addItem ((int) sources.size() + 1, candidate[ids::name].toString(),
                          model.canSetPluginSidechain (node, id), current == id);
        }
        menu.showMenuAsync (PopupMenu::Options().withTargetComponent (&anchor),
            [safe = Component::SafePointer<PluginChainPanel> (this), node, sources] (int result)
            {
                if (safe == nullptr || result <= 0 || result > (int) sources.size() + 1) return;
                const auto source = result == 1 ? String() : sources[(size_t) result - 2];
                if (! safe->model.canSetPluginSidechain (node, source)) return;
                safe->model.undo.beginNewTransaction ("Set plugin sidechain");
                safe->model.setPluginSidechain (node, source);
            });
    }

    void PluginChainPanel::showRowMenu (ValueTree node)
    {
        auto* instance = getInstance ? getInstance (node[ids::id].toString()) : nullptr;
        const auto pluginName = node[ids::name].toString();

        PopupMenu menu;
        if (instance == nullptr)
        {
            menu.addItem (3, "Retry loading preserved state");
            menu.addItem (4, "Open Plugin Manager...");
            menu.addSeparator();
        }
        menu.addItem (1, "Save preset...", instance != nullptr);

        // Factory presets (the plugin's built-in programs).
        PopupMenu factory;
        if (instance != nullptr)
            for (int i = 0; i < instance->getNumPrograms(); ++i)
                factory.addItem (3000 + i, instance->getProgramName (i),
                                 true, i == instance->getCurrentProgram());
        menu.addSubMenu ("Factory presets", factory, factory.getNumItems() > 0);

        PopupMenu presets;
        auto files = PresetManager::listPresets (pluginName);
        for (int i = 0; i < files.size(); ++i)
            presets.addItem (100 + i, files[i].getFileNameWithoutExtension());
        menu.addSubMenu ("Load user preset", presets, instance != nullptr && ! files.isEmpty());

        // Every automatable parameter, paged. This was capped at the first 32,
        // which left a large plugin's later parameters unreachable from
        // automation altogether - there was no other route to them.
        PopupMenu params;
        int offered = 0;
        if (instance != nullptr)
        {
            const auto& list = instance->getParameters();
            constexpr int perPage = 24;
            PopupMenu page;
            int pageStart = 0;
            auto flushPage = [&]
            {
                if (page.getNumItems() == 0) return;
                params.addSubMenu (String (pageStart + 1) + String::fromUTF8 ("\xe2\x80\x93")
                                       + String (offered), page);
                page = {};
            };
            for (int i = 0; i < list.size(); ++i)
            {
                auto* parameter = list[i];
                if (parameter == nullptr || ! parameter->isAutomatable())
                    continue;
                if (offered > 0 && offered % perPage == 0)
                {
                    flushPage();
                    pageStart = offered;
                }
                ++offered;
                const auto name = parameter->getName (40);
                auto& target = list.size() > perPage ? page : params;
                target.addItem (200 + i,
                                name.isNotEmpty() ? name : "Parameter " + String (i + 1));
            }
            if (list.size() > perPage)
                flushPage();
        }
        menu.addSubMenu ("Automate parameter", params, offered > 0);

        // JUCE exposes a plugin's declared auxiliary inputs even while they are
        // disabled. Only processors with a real second input bus get the key
        // selector; choosing a source causes MainComponent to enable that bus
        // and rebuild the immutable render snapshot on the message thread.
        std::vector<String> keySourceIds;
        auto* sideBus = instance != nullptr && instance->getBusCount (true) > 1
            ? instance->getBus (true, 1) : nullptr;
        const bool supportsKey = sideBus != nullptr
            && (sideBus->isLayoutSupported (AudioChannelSet::stereo())
                || sideBus->isLayoutSupported (AudioChannelSet::mono()));
        if (track.hasType (ids::Track)
            && node[ids::slot].toString() == pluginslot::audiofx
            && supportsKey)
        {
            PopupMenu keys;
            const auto current = ProjectModel::getPluginSidechain (node);
            keys.addItem (4000, "Internal / none", true, current.isEmpty());
            keys.addSeparator();
            for (const auto candidate : model.tracks())
            {
                const auto kind = candidate[ids::kind].toString();
                if (kind == "vca" || candidate == track)
                    continue;
                const auto id = candidate[ids::id].toString();
                keySourceIds.push_back (id);
                keys.addItem (4001 + (int) keySourceIds.size() - 1,
                              candidate[ids::name].toString(),
                              model.canSetPluginSidechain (node, id), current == id);
            }
            menu.addSubMenu ("External sidechain", keys);
        }

        std::vector<int> mixerOutputBuses;
        std::vector<String> mixerOutputNames;
        const auto pluginSlot = node[ids::slot].toString();
        if (track.hasType (ids::Track)
            && (pluginSlot == pluginslot::instrument || pluginSlot == pluginslot::audiofx)
            && instance != nullptr && instance->getBusCount (false) > 1)
        {
            PopupMenu outputs;
            const auto nodeId = node[ids::id].toString();
            const int count = juce::jmin (16, instance->getBusCount (false));
            for (int bus = 1; bus < count; ++bus)
            {
                auto* output = instance->getBus (false, bus);
                const auto name = output != nullptr && output->getName().isNotEmpty()
                                    ? output->getName() : "Out " + String (bus + 1);
                const bool exists = model.getPluginOutputTrack (nodeId, bus).isValid();
                const bool supported = output != nullptr
                    && (output->isLayoutSupported (AudioChannelSet::stereo())
                        || output->isLayoutSupported (AudioChannelSet::mono()));
                mixerOutputBuses.push_back (bus);
                mixerOutputNames.push_back (name);
                outputs.addItem (5000 + bus,
                                 exists ? name + " (mixer track exists)"
                                        : supported ? "Add " + name + " mixer track"
                                                    : name + " (unsupported layout)",
                                 supported && ! exists, exists);
            }
            menu.addSubMenu ("Auxiliary outputs", outputs, outputs.getNumItems() > 0);
        }

        menu.addSeparator();
        menu.addItem (2, "Remove");

        menu.showMenuAsync (PopupMenu::Options(),
            [safe = Component::SafePointer<PluginChainPanel> (this), node, files, pluginName, keySourceIds,
             mixerOutputBuses, mixerOutputNames] (int result) mutable
            {
                if (safe == nullptr) return;
                const auto nodeId = node[ids::id].toString();
                auto* inst = safe->getInstance ? safe->getInstance (nodeId) : nullptr;

                if (result == 1 && inst != nullptr)
                {
                    auto window = std::make_shared<AlertWindow> ("Save preset",
                        "Preset name:", MessageBoxIconType::NoIcon);
                    window->addTextEditor ("name", "My Preset");
                    window->addButton ("Save", 1, KeyPress (KeyPress::returnKey));
                    window->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
                    applyAlertActionRole (*window, "Save", ActionRole::primary);
                    applyAlertActionRole (*window, "Cancel", ActionRole::quiet);
                    window->enterModalState (true,
                        ModalCallbackFunction::create ([safe, window, nodeId] (int r)
                        {
                            if (r != 1 || safe == nullptr || ! safe->getInstance)
                                return;
                            if (auto* liveInst = safe->getInstance (nodeId))
                                PresetManager::savePreset (*liveInst,
                                    window->getTextEditorContents ("name"));
                        }), false);
                }
                else if (result == 2)
                {
                    safe->model.undo.beginNewTransaction ("Remove plugin");
                    safe->model.removePlugin (node);
                }
                else if (result == 3)
                {
                    if (safe->onRetryMissing)
                        safe->onRetryMissing (nodeId);
                    safe->refreshAvailability();
                }
                else if (result == 4)
                {
                    if (safe->onManagePlugins) safe->onManagePlugins();
                }
                else if (result >= 100 && result < 200 && inst != nullptr)
                {
                    PresetManager::loadPreset (*inst, files[result - 100]);
                }
                else if (result == 4000)
                {
                    safe->model.undo.beginNewTransaction ("Clear plugin sidechain");
                    safe->model.setPluginSidechain (node, {});
                }
                else if (result >= 4001
                         && result < 4001 + (int) keySourceIds.size())
                {
                    safe->model.undo.beginNewTransaction ("Set plugin sidechain");
                    safe->model.setPluginSidechain (node,
                                                    keySourceIds[(size_t) (result - 4001)]);
                }
                else if (result >= 5001 && result <= 5015)
                {
                    const int bus = result - 5000;
                    const auto it = std::find (mixerOutputBuses.begin(),
                                               mixerOutputBuses.end(), bus);
                    if (it != mixerOutputBuses.end())
                    {
                        const auto index = (size_t) std::distance (mixerOutputBuses.begin(), it);
                        safe->model.undo.beginNewTransaction ("Add plugin output");
                        safe->model.addPluginOutputTrack (node, bus, mixerOutputNames[index]);
                    }
                }
                else if (result >= 3000 && inst != nullptr)
                {
                    inst->setCurrentProgram (result - 3000);   // factory preset
                }
                else if (result >= 200 && inst != nullptr)
                {
                    // Create (or reveal) an automation lane for this parameter.
                    if (safe->onAutomateParameter)
                        safe->onAutomateParameter (nodeId, result - 200);
                    else
                    {
                        safe->model.undo.beginNewTransaction ("Automate parameter");
                        safe->model.getOrCreateLane (safe->track,
                            ProjectModel::pluginParameterLaneId (nodeId, result - 200));
                    }
                }
            });
    }

    std::vector<std::unique_ptr<PluginChainPanel::Row>>* PluginChainPanel::bucketFor (Row& r)
    {
        const auto slot = r.node[ids::slot].toString();
        if (slot == pluginslot::midifx)     return &midiRows;
        if (slot == pluginslot::instrument) return &instRows;
        return &audioRows;
    }

    // Live visual feedback: the grabbed card follows the cursor while the other
    // cards in its slot slide to open a gap at the target index, and a drop
    // indicator marks where it'll land.
    void PluginChainPanel::dragRowTo (Row& r, int panelY, int grabOffsetY)
    {
        auto* bucket = bucketFor (r);
        const int n    = (int) bucket->size();
        const int step = rowHeight + 5;

        if (dragRow != &r)   // drag just started: capture the slot column's top
        {
            dragRow = &r;
            dragGrabOffsetY = grabOffsetY;
            dragBucketTop = r.getY();
            for (auto& row : *bucket)
                dragBucketTop = juce::jmin (dragBucketTop, row->getY());
            setWantsKeyboardFocus (true);
            grabKeyboardFocus();
            startTimerHz (30);
        }

        const int rx = r.getX(), rw = r.getWidth();
        int visibleTop = 0, visibleBottom = getHeight();
        if (auto* viewport = findParentComponentOfClass<juce::Viewport>())
        {
            visibleTop = viewport->getViewPositionY();
            visibleBottom = visibleTop + viewport->getViewHeight();
        }
        // Keep the card under the grabbed point, but never let it escape the
        // visible sidebar or its compatible slot bucket.
        const int cardTop = PluginChainReorder::clippedCardTop (
            // MouseEvent converts the original down point to the card's CURRENT
            // local coordinates. Retain the initial offset as the card/viewport moves.
            panelY, dragGrabOffsetY, rowHeight, visibleTop, visibleBottom,
            dragBucketTop, step, n);
        dragInsertIndex = PluginChainReorder::insertionIndex (
            cardTop, dragBucketTop, step, n);

        // Lay the OTHER cards into slots, reserving insertIndex for the dragged one.
        int slot = 0;
        for (auto& row : *bucket)
        {
            if (row.get() == &r) continue;
            if (slot == dragInsertIndex) ++slot;
            row->setBounds (rx, dragBucketTop + slot * step, rw, rowHeight);
            ++slot;
        }

        r.toFront (false);
        r.setTopLeftPosition (rx, cardTop);

        dropIndicatorY = PluginChainReorder::markerY (
            dragBucketTop, step, dragInsertIndex);
        repaint();
    }

    // On release, work out where the card landed relative to its slot-siblings and
    // move it there in the model (which fires rebuildRows and snaps everything tidy).
    void PluginChainPanel::dropRow (Row& r)
    {
        auto* bucket = bucketFor (r);
        const int target = juce::jlimit (0, juce::jmax (0, (int) bucket->size() - 1),
                                        dragInsertIndex);
        int oldPos = 0;
        for (int i = 0; i < (int) bucket->size(); ++i)
            if ((*bucket)[(size_t) i].get() == &r)
                oldPos = i;

        dragRow = nullptr;
        dragInsertIndex = -1;
        dropIndicatorY = -1;
        startTimerHz (4);

        // The visible marker is authoritative. Pointer coordinates can be well
        // outside the viewport during edge scrolling and must never retarget the drop.
        if (target != oldPos)
            model.movePlugin (r.node, target - oldPos);   // listener rebuilds + re-lays out
        else
            resized();                                    // unmoved — snap back into place
    }

    void PluginChainPanel::cancelRowDrag()
    {
        if (dragRow != nullptr)
        {
            dragRow->dragging = false;
            dragRow->dragCancelled = true;
        }
        dragRow = nullptr;
        dragInsertIndex = -1;
        dropIndicatorY = -1;
        startTimerHz (4);
        resized();
        repaint();
    }

    bool PluginChainPanel::keyPressed (const KeyPress& key)
    {
        if (dragRow != nullptr && key == KeyPress::escapeKey)
        {
            cancelRowDrag();
            return true;
        }
        return Component::keyPressed (key);
    }

    // ── Drag a plugin in from the browser ────────────────────────────────────────
    bool PluginChainPanel::isInterestedInDragSource (const SourceDetails& d)
    {
        const auto desc = d.description.toString();
        // Plugins ADD to the chain; presets land on a plugin already in it.
        if (desc.startsWith ("preset:"))
            return true;
        if (desc.startsWith ("plugin:"))
            if (auto plugin = host.getKnownPlugins().getTypeForIdentifierString (
                    desc.fromFirstOccurrenceOf ("plugin:", false, false)))
                return ! plugin->isInstrument || ProjectModel::canAddInstrument (track);
        return false;
    }

    void PluginChainPanel::itemDragEnter (const SourceDetails& d)
    {
        dragHoverDescription = d.description.toString();
        repaint();
    }

    void PluginChainPanel::itemDragExit (const SourceDetails&)
    {
        dragHoverDescription.clear();
        repaint();
    }

    void PluginChainPanel::itemDropped (const SourceDetails& d)
    {
        dragHoverDescription.clear();
        repaint();

        if (! isInterestedInDragSource (d))
            return;

        const auto dropped = d.description.toString();

        if (dropped.startsWith ("preset:"))
        {
            if (onPresetDropped)
                onPresetDropped (juce::File (dropped.fromFirstOccurrenceOf ("preset:", false, false)));
            return;
        }

        const auto id = dropped.fromFirstOccurrenceOf ("plugin:", false, false);
        if (auto desc = host.getKnownPlugins().getTypeForIdentifierString (id))
            if (onPluginDropped)
                onPluginDropped (*desc);
    }

    void PluginChainPanel::paint (Graphics& g)
    {
        theme::chrome::studioBed (g, getLocalBounds().toFloat());

        // Vertical signal-flow spine from the MIDI-in pill down to the output pill.
        // Painted first; the opaque cards sit on top, so the spine shows through the
        // gaps and the chain reads as one connected flow. It stops at every card
        // and button, as a disabled one is see-through, and breaks around the
        // text of a heading wide enough to reach it: headings are transparent.
        const float cx = (float) midiInPill.getCentreX();
        constexpr float halfWidth = 0.75f;
        std::vector<Rectangle<float>> keepClear;
        for (auto* child : getChildren())
        {
            if (! child->isVisible() || child->getBounds().isEmpty())
                continue;
            if (auto* heading = dynamic_cast<Label*> (child))
                keepClear.push_back (chain_spine::labelTextBounds (*heading).expanded (3.0f));
            else
                keepClear.push_back (child->getBounds().toFloat());
        }

        g.setGradientFill ({ c::accent2.withAlpha (0.46f), cx, (float) midiInPill.getBottom(),
                             c::accent.withAlpha (0.20f), cx, (float) outputPill.getY(), false });
        for (const auto& piece : chain_spine::segments ({ (float) midiInPill.getBottom(), (float) outputPill.getY() },
                                                        cx, halfWidth, std::move (keepClear)))
            g.fillRect (cx - halfWidth, piece.getStart(), 2.0f * halfWidth, piece.getLength());

        drawPill (g, midiInPill, String::fromUTF8 ("MIDI in"), c::dim, false);
        drawPill (g, outputPill, String::fromUTF8 ("Output \xE2\x86\x92 Master"), c::accent2, true);
    }

    // The landing line for a reorder drag, drawn over the cards.
    void PluginChainPanel::paintOverChildren (Graphics& g)
    {
        if (dragHoverDescription.isNotEmpty())
        {
            auto panel = getLocalBounds().toFloat().reduced (2.0f);
            g.setColour (c::accent2.withAlpha (0.055f));
            g.fillRoundedRectangle (panel, 6.0f);
            g.setColour (c::accent2.withAlpha (0.82f));
            g.drawRoundedRectangle (panel, 6.0f, 2.0f);

            const bool preset = dragHoverDescription.startsWith ("preset:");
            const juce::String message = preset ? "DROP PRESET ONTO TRACK CHAIN"
                                                : "DROP TO ADD PLUGIN";
            auto badge = getLocalBounds().withSizeKeepingCentre (
                juce::jmin (250, getWidth() - 24), 28).toFloat();
            g.setColour (c::surface.withAlpha (0.94f));
            g.fillRoundedRectangle (badge, 7.0f);
            g.setColour (c::accent2.withAlpha (0.72f));
            g.drawRoundedRectangle (badge, 7.0f, 1.0f);
            g.setColour (c::text);
            g.setFont (theme::type::ui (11.0f, true));
            g.drawText (message, badge.toNearestInt(), juce::Justification::centred, false);
        }

        if (dragRow == nullptr || dropIndicatorY < 0)
            return;
        g.setColour (c::accent2);
        g.fillRoundedRectangle ((float) dragRow->getX(), (float) dropIndicatorY,
                                (float) dragRow->getWidth(), 3.0f, 1.5f);
    }

    void PluginChainPanel::resized()
    {
        auto r = getLocalBounds().reduced (s::sm);

        auto bottom = r.removeFromBottom (manageRowHeight);
        manageButton.setBounds (bottom.removeFromRight (104).removeFromBottom (control));

        // Signal-flow pills bookend the chain (painted in paint()).
        midiInPill = r.removeFromTop (24);
        r.removeFromTop (s::sm);
        outputPill = r.removeFromBottom (26);
        r.removeFromBottom (s::sm);

        // Signal flow top → bottom: MIDI FX → Instrument → Audio FX. Each section
        // is a label, its cards, then a full-width "+ add" button.
        auto layoutSection = [&] (Label& header, TextButton& add,
                                  std::vector<std::unique_ptr<Row>>& rws)
        {
            header.setBounds (r.removeFromTop (headingHeight));
            r.removeFromTop (4);
            for (auto& row : rws)
            {
                row->setBounds (r.removeFromTop (rowHeight));
                r.removeFromTop (5);
            }
            add.setBounds (r.removeFromTop (control));
            r.removeFromTop (s::md);
        };
        layoutSection (midiHeader,  addMidiButton,  midiRows);
        layoutSection (instHeader,  addInstButton,  instRows);

        if (ProjectModel::supportsNativeStrip (track))
        {
            nativeHeader.setBounds (r.removeFromTop (headingHeight));
            r.removeFromTop (4);
            auto layoutNative = [&r] (TextButton& body, TextButton& power)
            {
                auto row = r.removeFromTop (nativeRowHeight);
                power.setBounds (row.removeFromRight (48));
                row.removeFromRight (s::xs);
                body.setBounds (row);
                r.removeFromTop (5);
            };
            layoutNative (nativeEqButton, nativeEqPower);
            layoutNative (nativeCompButton, nativeCompPower);
            if (track.hasType (ids::Master))
                layoutNative (nativeLimiterButton, nativeLimiterPower);
            r.removeFromTop (s::md);
        }
        layoutSection (audioHeader, addAudioButton, audioRows);
    }

    // Inverse of resized()'s packing — the total height the chain wants so it can
    // live unclipped inside a Viewport.
    int PluginChainPanel::preferredHeight() const
    {
        auto section = [] (size_t n)
        {
            return headingHeight + 4 + (int) n * (rowHeight + 5) + control + s::md;   // header + cards + add
        };
        int h = 2 * s::sm;        // outer reduced() top + bottom
        h += 24 + s::sm;          // MIDI-in pill + gap
        h += section (midiRows.size());
        h += section (instRows.size());
        if (ProjectModel::supportsNativeStrip (track))
            h += headingHeight + 4 + (track.hasType (ids::Master) ? 3 : 2) * (nativeRowHeight + 5) + s::md;
        h += section (audioRows.size());
        h += 26 + s::sm;          // output pill + gap
        h += manageRowHeight;     // "Plugins..." manage row
        return h;
    }
}
