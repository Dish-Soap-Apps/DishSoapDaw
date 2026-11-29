#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "../model/ProjectModel.h"
#include "theme/Tokens.h"

namespace dishsoap
{
    // The modulation matrix for one track, shown in a floating window.
    //
    // A track holds modulation sources; each source holds Targets that route it
    // to a parameter. The panel is one card per source plus a row per target
    // with response curve and depth, and a
    // "+ Target" button that offers this track's volume, pan, and every hosted
    // plugin parameter. It edits the MODEL only; the engine picks up the change
    // through the usual snapshot rebuild.
    class ModulatorsPanel : public juce::Component,
                            private juce::ValueTree::Listener
    {
    public:
        // getInstance resolves a plugin nodeId to its live instance, so the
        // "+ Target" menu can list real parameter names. May return nullptr.
        ModulatorsPanel (ProjectModel& m, juce::ValueTree trackToEdit,
                         std::function<juce::AudioPluginInstance* (juce::String)> instanceLookup)
            : model (m), track (trackToEdit), getInstance (std::move (instanceLookup))
        {
            addButton.onClick = [this]
            {
                juce::PopupMenu menu;
                menu.addItem (1, "LFO");
                menu.addItem (2, "Envelope");
                menu.addItem (3, "Envelope Follower");
                menu.addItem (4, "8-Step Modulator");
                menu.addItem (5, "Macro");
                menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (addButton),
                    [this] (int choice)
                    {
                        if (choice <= 0) return;
                        static const char* types[] = { "lfo", "envelope", "follower", "step", "macro" };
                        model.undo.beginNewTransaction ("Add modulation source");
                        auto mod = model.addModulator (track);
                        model.setModSourceType (mod, types[choice - 1]);
                        rebuild();
                    });
            };
            addAndMakeVisible (addButton);

            mappingsButton.onClick = [this]
            { if (onOpenMidiMappings) onOpenMidiMappings(); };
            addAndMakeVisible (mappingsButton);

            hint.setText (juce::String::fromUTF8 ("LFO \xC2\xB7 envelope \xC2\xB7 follower \xC2\xB7 step \xC2\xB7 macro"),
                          juce::dontSendNotification);
            hint.setColour (juce::Label::textColourId, theme::colour::dim);
            hint.setFont (theme::type::ui (12.0f));
            addAndMakeVisible (hint);

            viewport.setViewedComponent (&list, false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);

            track.addListener (this);
            rebuild();
            setSize (440, 420);
        }

        ~ModulatorsPanel() override { track.removeListener (this); }

        std::function<void (juce::String modulatorId)> onMidiLearnMacro;
        std::function<void()> onOpenMidiMappings;

        void paint (juce::Graphics& g) override
        {
            theme::chrome::studioBed (g, getLocalBounds().toFloat());
            g.setGradientFill ({ theme::colour::accent2.withAlpha (0.48f), 0.0f, 0.0f,
                                 theme::colour::accent.withAlpha (0.14f),
                                 (float) getWidth(), 0.0f, false });
            g.fillRect (0, 0, getWidth(), 1);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (12);
            auto top = r.removeFromTop (24);
            addButton.setBounds (top.removeFromLeft (96));
            mappingsButton.setBounds (top.removeFromRight (92));
            top.removeFromLeft (10);
            hint.setBounds (top);
            r.removeFromTop (8);
            viewport.setBounds (r);
            layoutList();
        }

    private:
        // ── One LFO card ──────────────────────────────────────────────────────
        struct Card : public juce::Component
        {
            Card (ModulatorsPanel& ownerPanel, juce::ValueTree modNode)
                : owner (ownerPanel), mod (modNode)
            {
                title.setText (mod[ids::name].toString(), juce::dontSendNotification);
                title.setFont (theme::type::heading());
                title.setColour (juce::Label::textColourId, theme::colour::text);
                addAndMakeVisible (title);

                remove.setButtonText (juce::String::fromUTF8 ("\xE2\x9C\x95"));   // ✕
                remove.onClick = [this]
                {
                    owner.model.undo.beginNewTransaction ("Remove modulation source");
                    owner.model.removeModulator (mod);
                };
                addAndMakeVisible (remove);

                source.addItemList ({ "LFO", "Envelope", "Follower", "Step", "Macro" }, 1);
                source.setSelectedId (sourceToId (mod.getProperty (ids::sourceType, "lfo").toString()),
                                      juce::dontSendNotification);
                source.onChange = [this]
                {
                    static const char* names[] = { "lfo", "envelope", "follower", "step", "macro" };
                    const int i = juce::jlimit (1, 5, source.getSelectedId());
                    owner.model.undo.beginNewTransaction ("Change modulation source");
                    owner.model.setModSourceType (mod, names[i - 1]);
                    showSourceControls();
                    owner.layoutList();
                };
                addAndMakeVisible (source);

                shape.addItemList ({ "Sine", "Triangle", "Saw", "Square", "Random" }, 1);
                shape.setSelectedId (shapeToId (mod[ids::shape].toString()), juce::dontSendNotification);
                shape.onChange = [this]
                {
                    static const char* names[] = { "sine", "triangle", "saw", "square", "random" };
                    const int i = juce::jlimit (1, 5, shape.getSelectedId());
                    owner.model.undo.beginNewTransaction ("LFO shape");
                    owner.model.setModShape (mod, names[i - 1]);
                };
                addAndMakeVisible (shape);

                sync.setButtonText ("Sync");
                sync.setToggleState ((bool) mod.getProperty (ids::sync, true), juce::dontSendNotification);
                sync.onClick = [this]
                {
                    owner.model.undo.beginNewTransaction ("LFO sync");
                    owner.model.setModSync (mod, sync.getToggleState());
                    showRateControl();
                };
                addAndMakeVisible (sync);

                // Tempo-synced rate (in beats; one cycle per N beats).
                rateBeats.addItemList ({ "8 beats", "1 bar", "1/2 note", "1/4 note",
                                         "1/8 note", "1/16 note" }, 1);
                rateBeats.setSelectedId (beatsToId ((double) mod.getProperty (ids::rateBeats, 4.0)),
                                         juce::dontSendNotification);
                rateBeats.onChange = [this]
                {
                    static const double beats[] = { 8.0, 4.0, 2.0, 1.0, 0.5, 0.25 };
                    const int i = juce::jlimit (1, 6, rateBeats.getSelectedId());
                    owner.model.undo.beginNewTransaction ("Modulation rate");
                    owner.model.setModRateBeats (mod, beats[i - 1]);
                };
                addChildComponent (rateBeats);

                // Free rate (Hz).
                rateHz.setSliderStyle (juce::Slider::LinearHorizontal);
                rateHz.setTextBoxStyle (juce::Slider::TextBoxRight, false, 56, 18);
                rateHz.setRange (0.05, 20.0, 0.0);
                rateHz.setSkewFactorFromMidPoint (1.5);
                rateHz.setValue ((double) mod.getProperty (ids::rateHz, 1.0), juce::dontSendNotification);
                rateHz.textFromValueFunction = [] (double v) { return juce::String (v, 2) + " Hz"; };
                rateHz.onValueChange = [this]
                {
                    owner.model.setModRateHz (mod, rateHz.getValue());
                };
                rateHz.onDragStart = [this] { owner.model.undo.beginNewTransaction ("Modulation rate"); };
                addChildComponent (rateHz);

                configureTimeSlider (attack, " A", 1.0, 5000.0,
                                     (double) mod.getProperty (ids::attackMs, 30.0));
                attack.onValueChange = [this] { owner.model.setModAttackMs (mod, attack.getValue()); };
                attack.onDragStart = [this] { owner.model.undo.beginNewTransaction ("Mod attack"); };
                addChildComponent (attack);

                configureTimeSlider (release, " R", 1.0, 10000.0,
                                     (double) mod.getProperty (ids::releaseMs, 250.0));
                release.onValueChange = [this] { owner.model.setModReleaseMs (mod, release.getValue()); };
                release.onDragStart = [this] { owner.model.undo.beginNewTransaction ("Mod release"); };
                addChildComponent (release);

                sensitivity.setSliderStyle (juce::Slider::LinearHorizontal);
                sensitivity.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 18);
                sensitivity.setRange (-24.0, 36.0, 0.1);
                sensitivity.setValue ((double) mod.getProperty (ids::sensitivity, 0.0), juce::dontSendNotification);
                sensitivity.textFromValueFunction = [] (double v) { return juce::String (v, 1) + " dB"; };
                sensitivity.onValueChange = [this] { owner.model.setModSensitivity (mod, (float) sensitivity.getValue()); };
                sensitivity.onDragStart = [this] { owner.model.undo.beginNewTransaction ("Follower sensitivity"); };
                addChildComponent (sensitivity);

                macro.setSliderStyle (juce::Slider::LinearHorizontal);
                macro.setTextBoxStyle (juce::Slider::TextBoxRight, false, 54, 18);
                macro.setRange (0.0, 1.0, 0.001);
                macro.setValue ((double) mod.getProperty (ids::macroValue, 0.5), juce::dontSendNotification);
                macro.textFromValueFunction = [] (double v) { return juce::String ((int) std::round (v * 100.0)) + "%"; };
                macro.onValueChange = [this] { owner.model.setModMacroValue (mod, (float) macro.getValue()); };
                macro.onDragStart = [this] { owner.model.undo.beginNewTransaction ("Macro value"); };
                addChildComponent (macro);

                learn.setButtonText (ProjectModel::getMidiMappingForTarget (
                    owner.model.state, "macro", mod[ids::id].toString()).isValid()
                    ? "Relearn" : "Learn MIDI");
                learn.setTooltip ("Move a MIDI controller after clicking to map it to this macro");
                learn.onClick = [this]
                {
                    if (owner.onMidiLearnMacro)
                        owner.onMidiLearnMacro (mod[ids::id].toString());
                };
                addChildComponent (learn);

                auto values = parseStepValues (mod.getProperty (ids::stepValues,
                    "0,0.75,0.25,1,0.5,0.85,0.35,0.65").toString());
                for (int i = 0; i < 8; ++i)
                {
                    auto& step = steps[(size_t) i];
                    step.setSliderStyle (juce::Slider::LinearBarVertical);
                    step.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                    step.setRange (0.0, 1.0, 0.01);
                    step.setValue (values[(size_t) i], juce::dontSendNotification);
                    step.setTooltip ("Step " + juce::String (i + 1));
                    step.onDragStart = [this] { owner.model.undo.beginNewTransaction ("Step value"); };
                    step.onValueChange = [this] { storeStepValues(); };
                    addChildComponent (step);
                }

                bipolar.setButtonText (juce::String::fromUTF8 ("Bipolar (\xC2\xB1)"));
                bipolar.setToggleState ((bool) mod.getProperty (ids::bipolar, true), juce::dontSendNotification);
                bipolar.onClick = [this]
                {
                    owner.model.undo.beginNewTransaction ("LFO polarity");
                    owner.model.setModBipolar (mod, bipolar.getToggleState());
                };
                addAndMakeVisible (bipolar);

                addTarget.setButtonText (juce::String::fromUTF8 ("+ Target"));
                addTarget.onClick = [this] { showAddTargetMenu(); };
                addAndMakeVisible (addTarget);

                buildTargetRows();
                showSourceControls();
            }

            void showRateControl()
            {
                const bool synced = sync.getToggleState();
                rateBeats.setVisible (synced);
                rateHz.setVisible (! synced);
            }

            void showSourceControls()
            {
                const int type = source.getSelectedId();
                const bool isLfo = type == 1;
                const bool isEnvelope = type == 2;
                const bool isFollower = type == 3;
                const bool isStep = type == 4;
                const bool usesRate = isLfo || isEnvelope || isStep;
                shape.setVisible (isLfo);
                sync.setVisible (usesRate);
                rateBeats.setVisible (usesRate && sync.getToggleState());
                rateHz.setVisible (usesRate && ! sync.getToggleState());
                attack.setVisible (isEnvelope || isFollower);
                release.setVisible (isEnvelope || isFollower);
                sensitivity.setVisible (isFollower);
                macro.setVisible (type == 5);
                learn.setVisible (type == 5);
                for (auto& step : steps) step.setVisible (isStep);
                resized();
            }

            void buildTargetRows()
            {
                rows.clear();
                for (auto tgt : mod)   // Target children
                {
                    if (! tgt.hasType (ids::Target))
                        continue;
                    auto row = std::make_unique<TargetRow> (*this, tgt);
                    addAndMakeVisible (*row);
                    rows.push_back (std::move (row));
                }
            }

            int preferredHeight() const
            {
                return controlsHeight() + (int) rows.size() * rowH + footerH;
            }

            void resized() override
            {
                auto r = getLocalBounds().reduced (10, 8);
                auto top = r.removeFromTop (20);
                remove.setBounds (top.removeFromRight (24));
                title.setBounds (top);

                r.removeFromTop (5);
                auto line1 = r.removeFromTop (24);
                source.setBounds (line1.removeFromLeft (110));
                line1.removeFromLeft (8);
                bipolar.setBounds (line1.removeFromRight (110));
                r.removeFromTop (4);
                auto line2 = r.removeFromTop (24);
                const int type = source.getSelectedId();
                if (type == 1)
                {
                    shape.setBounds (line2.removeFromLeft (110));
                    line2.removeFromLeft (8);
                }
                if (type == 1 || type == 2 || type == 4)
                {
                    sync.setBounds (line2.removeFromLeft (64));
                    line2.removeFromLeft (6);
                    rateBeats.setBounds (line2);
                    rateHz.setBounds (line2);
                }
                else if (type == 3)
                {
                    attack.setBounds (line2.removeFromLeft (line2.getWidth() / 2).reduced (1, 0));
                    release.setBounds (line2.reduced (1, 0));
                }
                else if (type == 5)
                {
                    learn.setBounds (line2.removeFromRight (82));
                    line2.removeFromRight (6);
                    macro.setBounds (line2);
                }

                if (type == 2 || type == 3 || type == 4)
                {
                    r.removeFromTop (4);
                    auto line3 = r.removeFromTop (type == 4 ? 42 : 24);
                    if (type == 2)
                    {
                        attack.setBounds (line3.removeFromLeft (line3.getWidth() / 2).reduced (1, 0));
                        release.setBounds (line3.reduced (1, 0));
                    }
                    else if (type == 3)
                        sensitivity.setBounds (line3);
                    else
                    {
                        const int w = line3.getWidth() / 8;
                        for (auto& step : steps) step.setBounds (line3.removeFromLeft (w).reduced (2, 0));
                    }
                }

                r.removeFromTop (6);
                for (auto& row : rows)
                    row->setBounds (r.removeFromTop (rowH).reduced (0, 2));
                addTarget.setBounds (r.removeFromTop (22).removeFromLeft (96));
            }

            void paint (juce::Graphics& g) override
            {
                namespace c = theme::colour;
                auto b = getLocalBounds().toFloat().reduced (1.0f);
                g.setColour (juce::Colours::black.withAlpha (0.30f));
                g.fillRoundedRectangle (b.translated (0.0f, 2.0f), 5.0f);
                g.setGradientFill ({ c::surface3.brighter (0.045f), b.getX(), b.getY(),
                                     c::surface2, b.getX(), b.getBottom(), false });
                g.fillRoundedRectangle (b, 5.0f);
                g.setColour (c::line);
                g.drawRoundedRectangle (b.reduced (0.5f), 5.0f, 1.0f);
                g.setGradientFill ({ c::accent2, b.getX(), b.getY(),
                                     c::accent.withAlpha (0.48f), b.getX(), b.getBottom(), false });
                g.fillRoundedRectangle (b.withWidth (2.0f), 1.0f);
            }

            void showAddTargetMenu()
            {
                juce::PopupMenu menu;
                menu.addItem (1, "Volume (gain)");
                menu.addItem (2, "Pan");

                // Each hosted plugin's params as a submenu.
                std::vector<juce::String> refs;   // menu id (100+) → paramRef
                refs.push_back ({}); refs.push_back ("gainDb"); refs.push_back ("pan");
                int nextId = 100;
                for (auto node : ProjectModel::getPlugins (owner.track))
                {
                    auto* inst = owner.getInstance ? owner.getInstance (node[ids::id].toString()) : nullptr;
                    if (inst == nullptr) continue;

                    juce::PopupMenu sub;
                    const auto& params = inst->getParameters();
                    for (int i = 0; i < juce::jmin (params.size(), 48); ++i)
                    {
                        sub.addItem (nextId, params[i]->getName (32));
                        refs.resize ((size_t) nextId + 1);
                        refs[(size_t) nextId] = "pl_" + node[ids::id].toString() + "_" + juce::String (i);
                        ++nextId;
                    }
                    if (sub.getNumItems() > 0)
                        menu.addSubMenu (node[ids::name].toString(), sub);
                }

                menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (addTarget),
                    [this, refs] (int r)
                    {
                        if (r <= 0) return;
                        const juce::String ref = r == 1 ? "gainDb"
                                               : r == 2 ? "pan"
                                               : (r < (int) refs.size() ? refs[(size_t) r] : juce::String());
                        if (ref.isEmpty()) return;
                        owner.model.undo.beginNewTransaction ("Add modulation target");
                        owner.model.addModTarget (mod, ref, 0.25f);
                    });
            }

            // ── One target row: param name + depth slider + remove ───────────
            struct TargetRow : public juce::Component
            {
                TargetRow (Card& c, juce::ValueTree targetNode) : card (c), target (targetNode)
                {
                    label.setText (card.owner.displayName (target[ids::paramRef].toString()),
                                   juce::dontSendNotification);
                    label.setFont (theme::type::ui (12.0f));
                    label.setColour (juce::Label::textColourId, theme::colour::text);
                    addAndMakeVisible (label);

                    depth.setSliderStyle (juce::Slider::LinearHorizontal);
                    depth.setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 18);
                    depth.setRange (-1.0, 1.0, 0.0);
                    depth.setValue ((double) target.getProperty (ids::depth, 0.25f), juce::dontSendNotification);
                    depth.onValueChange = [this] { card.owner.model.setModTargetDepth (target, (float) depth.getValue()); };
                    depth.onDragStart   = [this] { card.owner.model.undo.beginNewTransaction ("Modulation depth"); };
                    addAndMakeVisible (depth);

                    curve.addItemList ({ "Linear", "Ease In", "Ease Out", "S-Curve" }, 1);
                    curve.setSelectedId (curveToId (target.getProperty (ids::curve, "linear").toString()),
                                         juce::dontSendNotification);
                    curve.setTooltip ("Response curve for this destination");
                    curve.onChange = [this]
                    {
                        static const char* names[] = { "linear", "easeIn", "easeOut", "sCurve" };
                        const int i = juce::jlimit (1, 4, curve.getSelectedId());
                        card.owner.model.undo.beginNewTransaction ("Modulation curve");
                        card.owner.model.setModTargetCurve (target, names[i - 1]);
                    };
                    addAndMakeVisible (curve);

                    kill.setButtonText (juce::String::fromUTF8 ("\xE2\x9C\x95"));
                    kill.onClick = [this]
                    {
                        card.owner.model.undo.beginNewTransaction ("Remove modulation target");
                        card.owner.model.removeModTarget (target);
                    };
                    addAndMakeVisible (kill);
                }

                void resized() override
                {
                    auto r = getLocalBounds();
                    kill.setBounds (r.removeFromRight (24));
                    curve.setBounds (r.removeFromRight (82).reduced (2, 0));
                    label.setBounds (r.removeFromLeft (108));
                    depth.setBounds (r);
                }

                static int curveToId (const juce::String& name)
                {
                    if (name == "easeIn")  return 2;
                    if (name == "easeOut") return 3;
                    if (name == "sCurve")  return 4;
                    return 1;
                }

                Card& card;
                juce::ValueTree target;
                juce::Label  label;
                juce::Slider depth;
                juce::ComboBox curve;
                juce::TextButton kill;
            };

            static int shapeToId (const juce::String& s)
            {
                if (s == "triangle") return 2;
                if (s == "saw")      return 3;
                if (s == "square")   return 4;
                if (s == "random")   return 5;
                return 1;
            }
            static int sourceToId (const juce::String& s)
            {
                if (s == "envelope") return 2;
                if (s == "follower") return 3;
                if (s == "step")     return 4;
                if (s == "macro")    return 5;
                return 1;
            }
            static void configureTimeSlider (juce::Slider& slider, const juce::String& suffix,
                                             double min, double max, double initial)
            {
                slider.setSliderStyle (juce::Slider::LinearHorizontal);
                slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 66, 18);
                slider.setRange (min, max, 0.1);
                slider.setSkewFactorFromMidPoint (juce::jmin (250.0, max));
                slider.setValue (initial, juce::dontSendNotification);
                slider.textFromValueFunction = [suffix] (double v)
                { return suffix + " " + juce::String ((int) std::round (v)) + " ms"; };
            }
            static std::array<double, 8> parseStepValues (const juce::String& csv)
            {
                std::array<double, 8> result { 0.0, 0.75, 0.25, 1.0, 0.5, 0.85, 0.35, 0.65 };
                juce::StringArray tokens;
                tokens.addTokens (csv, ",", {});
                for (int i = 0; i < juce::jmin (8, tokens.size()); ++i)
                    result[(size_t) i] = juce::jlimit (0.0, 1.0, tokens[i].getDoubleValue());
                return result;
            }
            void storeStepValues()
            {
                juce::String csv;
                for (int i = 0; i < 8; ++i)
                {
                    if (i > 0) csv << ',';
                    csv << juce::String (steps[(size_t) i].getValue(), 3);
                }
                owner.model.setModStepValues (mod, csv);
            }
            void refreshMacroValue()
            {
                macro.setValue ((double) mod.getProperty (ids::macroValue, 0.5),
                                juce::dontSendNotification);
            }
            int controlsHeight() const
            {
                const int type = source.getSelectedId();
                return 20 + 5 + 24 + 4 + 24 + ((type == 2 || type == 3 || type == 4)
                    ? 4 + (type == 4 ? 42 : 24) : 0) + 6;
            }
            static int beatsToId (double b)
            {
                if (b >= 7.0)  return 1;   // 8 beats
                if (b >= 3.0)  return 2;   // 1 bar (4)
                if (b >= 1.5)  return 3;   // 1/2
                if (b >= 0.75) return 4;   // 1/4
                if (b >= 0.375)return 5;   // 1/8
                return 6;                  // 1/16
            }

            static constexpr int rowH    = 24;
            static constexpr int footerH = 22 + 8;

            ModulatorsPanel& owner;
            juce::ValueTree  mod;
            juce::Label      title;
            juce::TextButton remove;
            juce::ComboBox   source;
            juce::ComboBox   shape;
            juce::ToggleButton sync, bipolar;
            juce::ComboBox   rateBeats;
            juce::Slider     rateHz;
            juce::Slider     attack, release, sensitivity, macro;
            std::array<juce::Slider, 8> steps;
            juce::TextButton learn;
            juce::TextButton addTarget;
            std::vector<std::unique_ptr<TargetRow>> rows;
        };

        // Human label for a paramRef (mirrors automation's naming).
        juce::String displayName (const juce::String& ref) const
        {
            if (ref == "gainDb") return "Volume";
            if (ref == "pan")    return "Pan";
            if (ref.startsWith ("pl_"))
            {
                const auto body   = ref.fromFirstOccurrenceOf ("pl_", false, false);
                const auto nodeId = body.upToLastOccurrenceOf ("_", false, false);
                const int  idx    = body.fromLastOccurrenceOf ("_", false, false).getIntValue();
                auto node = model.getPluginNodeById (nodeId);
                juce::String pname = "param " + juce::String (idx);
                if (auto* inst = getInstance ? getInstance (nodeId) : nullptr)
                    if (idx >= 0 && idx < inst->getParameters().size())
                        pname = inst->getParameters()[idx]->getName (24);
                return (node.isValid() ? node[ids::name].toString() + ": " : juce::String()) + pname;
            }
            return ref;
        }

        void rebuild()
        {
            cards.clear();
            for (auto modNode : ProjectModel::getModulators (track))
            {
                if (! modNode.hasType (ids::Modulator))
                    continue;
                auto card = std::make_unique<Card> (*this, modNode);
                list.addAndMakeVisible (*card);
                cards.push_back (std::move (card));
            }
            layoutList();
        }

        void layoutList()
        {
            const int w = juce::jmax (10, viewport.getWidth() - 14);   // leave room for scrollbar
            int y = 0;
            for (auto& card : cards)
            {
                const int h = card->preferredHeight();
                card->setBounds (0, y, w, h);
                y += h + 10;
            }
            list.setSize (w, juce::jmax (y, viewport.getHeight()));
        }

        // Structural changes (add/remove LFO or target) rebuild; the controls
        // themselves drive value changes, so property changes need no refresh.
        void valueTreeChildAdded (juce::ValueTree& parent, juce::ValueTree&) override
        {
            if (parent.hasType (ids::Modulators) || parent.hasType (ids::Modulator)) rebuild();
        }
        void valueTreeChildRemoved (juce::ValueTree& parent, juce::ValueTree&, int) override
        {
            if (parent.hasType (ids::Modulators) || parent.hasType (ids::Modulator)) rebuild();
        }
        void valueTreePropertyChanged (juce::ValueTree& changed,
                                       const juce::Identifier& property) override
        {
            if (property != ids::macroValue) return;
            for (auto& card : cards)
                if (card->mod == changed)
                    card->refreshMacroValue();
        }

        ProjectModel& model;
        juce::ValueTree track;
        std::function<juce::AudioPluginInstance* (juce::String)> getInstance;

        juce::TextButton addButton { juce::String::fromUTF8 ("+ Source") };
        juce::TextButton mappingsButton { "Mappings" };
        juce::Label      hint;
        juce::Viewport   viewport;
        juce::Component  list;
        std::vector<std::unique_ptr<Card>> cards;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ModulatorsPanel)
    };
}
