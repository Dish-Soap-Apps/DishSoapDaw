#include "ScoreEditor.h"

#include "../io/MusicXmlProject.h"
#include "theme/Tokens.h"

#include <algorithm>
#include <functional>

namespace dishsoap
{
    using namespace juce;
    namespace c = theme::colour;

    static void remapCopiedTuplets (ValueTree note,
                                    std::vector<std::pair<int, int>>& groupMap,
                                    UndoManager& undo)
    {
        auto memberships = notation::parseTupletMemberships (
            note.getProperty (ids::scoreTuplets, "").toString().toStdString());
        for (auto& membership : memberships)
        {
            auto mapped = std::find_if (groupMap.begin(), groupMap.end(),
                [&membership] (const auto& pair) { return pair.first == membership.group; });
            if (mapped == groupMap.end())
            {
                groupMap.push_back ({ membership.group,
                    Random::getSystemRandom().nextInt (0x7ffffffe) + 1 });
                mapped = std::prev (groupMap.end());
            }
            membership.group = mapped->second;
        }
        const auto encoded = notation::encodeTupletMemberships (std::move (memberships));
        if (encoded.empty()) note.removeProperty (ids::scoreTuplets, &undo);
        else note.setProperty (ids::scoreTuplets, String (encoded), &undo);
    }

    static void remapCopiedSlurs (ValueTree note,
                                  std::vector<std::pair<int, int>>& groupMap,
                                  UndoManager& undo)
    {
        auto groups = notation::parsePositiveGroupIds (
            note.getProperty (ids::scoreSlurs, "").toString().toStdString());
        for (auto& group : groups)
        {
            auto mapped = std::find_if (groupMap.begin(), groupMap.end(), [group] (const auto& pair)
            {
                return pair.first == group;
            });
            if (mapped == groupMap.end())
            {
                groupMap.push_back ({ group,
                    Random::getSystemRandom().nextInt (0x7ffffffe) + 1 });
                mapped = std::prev (groupMap.end());
            }
            group = mapped->second;
        }
        const auto encoded = notation::encodePositiveGroupIds (std::move (groups));
        if (encoded.empty()) note.removeProperty (ids::scoreSlurs, &undo);
        else note.setProperty (ids::scoreSlurs, String (encoded), &undo);
    }

    ScoreEditor::ScoreEditor (ProjectModel& projectModel) : model (projectModel)
    {
        setWantsKeyboardFocus (true);
        setMouseClickGrabsKeyboardFocus (true);
        setTitle ("Score editor");
        model.state.addListener (this);
        updateAccessibleDescription();
    }

    ScoreEditor::~ScoreEditor()
    {
        model.state.removeListener (this);
        removeSourceListener();
    }

    void ScoreEditor::removeSourceListener()
    {
        if (midiSource.isValid())
            midiSource.removeListener (this);
    }

    void ScoreEditor::setClip (ValueTree nextClip)
    {
        removeSourceListener();
        clip = nextClip;
        midiSource = model.getSourceById (clip[ids::contentRef]);
        if (midiSource.isValid())
            midiSource.addListener (this);
        selection.clear();
        drag = Drag::none;
        viewStartQuarter = 0.0;
        voiceAssignmentDirty = true;
        updateAccessibleDescription();
        repaint();
    }

    double ScoreEditor::projectQuarterForSourceQuarter (double sourceQuarter) const
    {
        if (! clip.isValid()) return juce::jmax (0.0, sourceQuarter);
        return juce::jmax (0.0,
            (double) clip.getProperty (ids::start, 0.0) + sourceQuarter
            - (double) clip.getProperty (ids::contentOffset, 0.0));
    }

    music::TimeSignatureMap ScoreEditor::sourceMeterMap() const
    {
        const auto projectMap = model.timeSignatureMap();
        if (! clip.isValid()) return projectMap;
        const double sourceAtProjectZero = (double) clip.getProperty (ids::contentOffset, 0.0)
                                         - (double) clip.getProperty (ids::start, 0.0);
        const double projectAtSourceZero = -sourceAtProjectZero;
        std::vector<music::TimeSignaturePoint> points {
            { 0.0, projectMap.atQuarter (projectAtSourceZero) }
        };
        for (const auto& point : projectMap.points)
        {
            const double sourceQuarter = point.quarter + sourceAtProjectZero;
            if (sourceQuarter > 1.0e-9)
                points.push_back ({ sourceQuarter, point.signature });
        }
        return music::TimeSignatureMap (std::move (points));
    }

    music::KeySignatureMap ScoreEditor::sourceKeyMap() const
    {
        const auto projectMap = model.keySignatureMap();
        if (! clip.isValid()) return projectMap;
        const double sourceAtProjectZero = (double) clip.getProperty (ids::contentOffset, 0.0)
                                         - (double) clip.getProperty (ids::start, 0.0);
        const double projectAtSourceZero = -sourceAtProjectZero;
        std::vector<music::KeySignaturePoint> points {
            { 0.0, projectMap.atQuarter (projectAtSourceZero) }
        };
        for (const auto& point : projectMap.points)
        {
            const double sourceQuarter = point.quarter + sourceAtProjectZero;
            if (sourceQuarter > 1.0e-9)
                points.push_back ({ sourceQuarter, point.signature });
        }
        return music::KeySignatureMap (std::move (points));
    }

    music::KeySignature ScoreEditor::keyAtQuarter (double sourceQuarter) const
    {
        return sourceKeyMap().atQuarter (juce::jmax (0.0, sourceQuarter));
    }

    String ScoreEditor::keyDescription (music::KeySignature key)
    {
        static constexpr std::array<const char*, 8> modes {
            "no key", "major", "minor", "Dorian", "Phrygian", "Lydian",
            "Mixolydian", "pentatonic"
        };
        key = music::KeySignatureMap::sanitise (key);
        if (key.mode == 0) return "No key";
        return String (music::noteName (key.root)) + " " + modes[(size_t) key.mode];
    }

    void ScoreEditor::writeCurrentKeyAtPlayhead()
    {
        if (! clip.isValid()) return;
        const double sourceQuarter = snapped (playheadQuarter >= 0.0
            ? playheadQuarter : viewStartQuarter);
        model.addKeySignaturePoint (projectQuarterForSourceQuarter (sourceQuarter),
                                    keyRoot, keyMode);
        voiceAssignmentDirty = true;
        repaint();
        AccessibilityHandler::postAnnouncement (
            keyDescription ({ keyRoot, keyMode }) + " written to the project key map",
            AccessibilityHandler::AnnouncementPriority::medium);
    }

    void ScoreEditor::removeKeyAtPlayhead()
    {
        if (! clip.isValid()) return;
        const double requested = projectQuarterForSourceQuarter (snapped (
            playheadQuarter >= 0.0 ? playheadQuarter : viewStartQuarter));
        const auto meters = model.timeSignatureMap();
        const double before = meters.barStartAtOrBefore (requested);
        const double after = meters.nextBarAtOrAfter (requested + 1.0e-8);
        const double target = requested - before <= after - requested ? before : after;
        for (auto point : model.keySignaturePoints())
            if (std::abs ((double) point.getProperty (ids::time, 0.0) - target) < 1.0e-7)
            {
                model.removeKeySignaturePoint (point);
                voiceAssignmentDirty = true;
                repaint();
                return;
            }
    }

    void ScoreEditor::showInterchangeMenu (Component* target)
    {
        PopupMenu menu;
        int commonVoice = -2;
        for (const auto& note : selection)
        {
            const int noteVoice = note.hasProperty (ids::scoreVoice)
                ? juce::jlimit (0, 3, (int) note.getProperty (ids::scoreVoice)) : -1;
            if (commonVoice == -2) commonVoice = noteVoice;
            else if (commonVoice != noteVoice) { commonVoice = -3; break; }
        }
        menu.addSectionHeader ("Engraving voice");
        menu.addItem (10, "Auto", ! selection.isEmpty(), commonVoice == -1);
        for (int voice = 0; voice < 4; ++voice)
            menu.addItem (11 + voice, "Voice " + String (voice + 1),
                          ! selection.isEmpty(), commonVoice == voice);
        menu.addSeparator();
        int commonStaff = -2;
        bool anyBeamGroup = false;
        bool anyTuplet = false;
        bool anySlur = false;
        bool anyScoreText = false;
        for (const auto& note : selection)
        {
            const int noteStaff = note.hasProperty (ids::scoreStaff)
                ? juce::jlimit (0, 1, (int) note.getProperty (ids::scoreStaff)) : -1;
            if (commonStaff == -2) commonStaff = noteStaff;
            else if (commonStaff != noteStaff) commonStaff = -3;
            anyBeamGroup = anyBeamGroup
                || (int) note.getProperty (ids::scoreBeamGroup, 0) > 0;
            anyTuplet = anyTuplet
                || note.getProperty (ids::scoreTuplets, "").toString().isNotEmpty();
            anySlur = anySlur
                || note.getProperty (ids::scoreSlurs, "").toString().isNotEmpty();
            anyScoreText = anyScoreText
                || note.getProperty (ids::scoreText, "").toString().isNotEmpty();
        }
        menu.addSectionHeader ("Staff placement");
        menu.addItem (40, "Automatic", ! selection.isEmpty(), commonStaff == -1);
        menu.addItem (41, "Treble staff", ! selection.isEmpty(), commonStaff == 0);
        menu.addItem (42, "Bass staff", ! selection.isEmpty(), commonStaff == 1);
        menu.addItem (43, "Beam selected notes across staves",
                      selection.size() >= 2);
        menu.addItem (44, "Clear manual beam group", anyBeamGroup);
        menu.addSeparator();
        menu.addSectionHeader ("Explicit tuplets");
        menu.addItem (50, "Create 3:2 triplet", selection.size() >= 2);
        menu.addItem (51, "Create 5:4 quintuplet", selection.size() >= 2);
        menu.addItem (52, "Create 7:4 septuplet", selection.size() >= 2);
        menu.addItem (53, juce::String::fromUTF8 ("Create custom ratio…"), selection.size() >= 2);
        menu.addItem (54, "Clear explicit tuplets", anyTuplet);
        menu.addSeparator();
        menu.addSectionHeader ("Phrasing and score text");
        menu.addItem (55, "Create slur from selected notes", selection.size() >= 2);
        menu.addItem (56, "Clear selected slur groups", anySlur);
        menu.addItem (57, juce::String::fromUTF8 ("Set score text…"), ! selection.isEmpty());
        menu.addItem (58, "Clear score text", anyScoreText);
        menu.addSeparator();
        String commonArticulation = "__unset__";
        for (const auto& note : selection)
        {
            const auto value = note.getProperty (ids::scoreArticulation, "").toString();
            if (commonArticulation == "__unset__") commonArticulation = value;
            else if (commonArticulation != value) { commonArticulation = "__mixed__"; break; }
        }
        menu.addSectionHeader ("Articulation (notation only)");
        const std::array<String, 5> articulations { "", "staccato", "tenuto", "accent", "marcato" };
        const std::array<String, 5> articulationNames { "None", "Staccato", "Tenuto", "Accent", "Marcato" };
        for (int index = 0; index < (int) articulations.size(); ++index)
            menu.addItem (20 + index, articulationNames[(size_t) index],
                          ! selection.isEmpty(), commonArticulation == articulations[(size_t) index]);
        menu.addSeparator();
        const auto dynamicLevel = [] (const String& value)
        {
            if (value == "pp") return 0;
            if (value == "p")  return 1;
            if (value == "mp") return 2;
            if (value == "mf") return 3;
            if (value == "f")  return 4;
            if (value == "ff") return 5;
            return -1;
        };
        int commonDynamic = -2;
        for (const auto& note : selection)
        {
            const int value = dynamicLevel (
                note.getProperty (ids::scoreDynamic, "").toString());
            if (commonDynamic == -2) commonDynamic = value;
            else if (commonDynamic != value) { commonDynamic = -3; break; }
        }
        menu.addSectionHeader ("Dynamics");
        menu.addItem (30, "Auto from velocity", ! selection.isEmpty(), commonDynamic == -1);
        const std::array<String, 6> dynamicNames { "pp", "p", "mp", "mf", "f", "ff" };
        for (int level = 0; level < (int) dynamicNames.size(); ++level)
            menu.addItem (31 + level, dynamicNames[(size_t) level],
                          ! selection.isEmpty(), commonDynamic == level);
        menu.addSeparator();
        menu.addSectionHeader ("Project key map");
        menu.addItem (4, "Write " + keyDescription ({ keyRoot, keyMode })
                         + " at playhead", clip.isValid());
        menu.addItem (5, "Remove key change at playhead", clip.isValid());
        menu.addSeparator();
        menu.addSectionHeader ("MusicXML 4.0");
        menu.addItem (1, juce::String::fromUTF8 ("Export current MIDI clip…"), midiSource.isValid());
        menu.addSeparator();
        menu.addItem (2, juce::String::fromUTF8 ("Import and replace notes…"), midiSource.isValid());
        menu.addItem (3, juce::String::fromUTF8 ("Import at playhead…"), midiSource.isValid());
        menu.addSeparator();
        menu.addSectionHeader ("Page layout and printing");
        menu.addItem (60, juce::String::fromUTF8 ("Page setup…"), midiSource.isValid());
        menu.addItem (61, juce::String::fromUTF8 ("Export print-ready PDF…"), midiSource.isValid());
        menu.addItem (62, juce::String::fromUTF8 ("Export PDF and open for printing…"), midiSource.isValid());
        menu.showMenuAsync (PopupMenu::Options().withTargetComponent (target),
            [safe = Component::SafePointer<ScoreEditor> (this)] (int result)
            {
                if (safe == nullptr) return;
                if (result == 1) safe->chooseMusicXmlExport();
                if (result == 2) safe->chooseMusicXmlImport (false);
                if (result == 3) safe->chooseMusicXmlImport (true);
                if (result == 4) safe->writeCurrentKeyAtPlayhead();
                if (result == 5) safe->removeKeyAtPlayhead();
                if (result == 60) safe->showScorePageSetup();
                if (result == 61) safe->chooseScorePdfExport (false);
                if (result == 62) safe->chooseScorePdfExport (true);
                if (result == 10) safe->setSelectionScoreVoice (-1);
                if (result >= 11 && result <= 14)
                    safe->setSelectionScoreVoice (result - 11);
                if (result >= 40 && result <= 42)
                    safe->setSelectionScoreStaff (result - 41);
                if (result == 43) safe->setSelectionBeamGroup (true);
                if (result == 44) safe->setSelectionBeamGroup (false);
                if (result == 50) safe->setSelectionTuplet (3, 2);
                if (result == 51) safe->setSelectionTuplet (5, 4);
                if (result == 52) safe->setSelectionTuplet (7, 4);
                if (result == 53) safe->showCustomTupletDialog();
                if (result == 54) safe->clearSelectionTuplets();
                if (result == 55) safe->setSelectionSlur (true);
                if (result == 56) safe->setSelectionSlur (false);
                if (result == 57) safe->showScoreTextDialog();
                if (result == 58) safe->clearSelectionScoreText();
                if (result >= 20 && result <= 24)
                {
                    static const std::array<String, 5> values {
                        "", "staccato", "tenuto", "accent", "marcato" };
                    safe->setSelectionArticulation (values[(size_t) (result - 20)]);
                }
                if (result == 30) safe->setSelectionDynamic (-1);
                if (result >= 31 && result <= 36)
                    safe->setSelectionDynamic (result - 31);
            });
    }

    void ScoreEditor::showScorePageSetup()
    {
        auto window = std::make_shared<AlertWindow> (
            "Score page setup", "Choose the paper and system density used by PDF export.",
            MessageBoxIconType::NoIcon);
        window->addComboBox ("paper", { "A4", "US Letter" }, "Paper size");
        window->getComboBoxComponent ("paper")->setSelectedId (
            scorePdfOptions.paper == scorepdf::Paper::a4 ? 1 : 2);
        window->addComboBox ("orientation", { "Portrait", "Landscape" }, "Orientation");
        window->getComboBoxComponent ("orientation")->setSelectedId (
            scorePdfOptions.landscape ? 2 : 1);
        window->addComboBox ("density", { "2 measures", "3 measures", "4 measures",
                                           "5 measures", "6 measures", "8 measures" },
                             "Measures per system");
        static constexpr std::array<int, 6> densities { 2, 3, 4, 5, 6, 8 };
        int densityId = 3;
        for (size_t index = 0; index < densities.size(); ++index)
            if (densities[index] == scorePdfOptions.measuresPerSystem)
                densityId = (int) index + 1;
        window->getComboBoxComponent ("density")->setSelectedId (densityId);
        window->addButton ("Apply", 1, KeyPress (KeyPress::returnKey));
        window->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        window->enterModalState (true, ModalCallbackFunction::create (
            [safe = Component::SafePointer<ScoreEditor> (this), window] (int result)
            {
                if (safe == nullptr || result != 1) return;
                safe->scorePdfOptions.paper = window->getComboBoxComponent ("paper")->getSelectedId() == 2
                    ? scorepdf::Paper::letter : scorepdf::Paper::a4;
                safe->scorePdfOptions.landscape =
                    window->getComboBoxComponent ("orientation")->getSelectedId() == 2;
                static constexpr std::array<int, 6> values { 2, 3, 4, 5, 6, 8 };
                const int selected = juce::jlimit (1, 6,
                    window->getComboBoxComponent ("density")->getSelectedId());
                safe->scorePdfOptions.measuresPerSystem = values[(size_t) (selected - 1)];
                AccessibilityHandler::postAnnouncement (
                    "Score page setup updated", AccessibilityHandler::AnnouncementPriority::medium);
            }), false);
    }

    void ScoreEditor::setSelectionScoreVoice (int voice)
    {
        if (selection.isEmpty()) return;
        voice = voice < 0 ? -1 : juce::jlimit (0, 3, voice);
        model.undo.beginNewTransaction (voice < 0
            ? "Use automatic score voices" : "Assign score voice");
        for (auto note : selection)
            if (voice < 0) note.removeProperty (ids::scoreVoice, &model.undo);
            else           note.setProperty (ids::scoreVoice, voice, &model.undo);
        voiceAssignmentDirty = true;
        updateAccessibleDescription();
        repaint();
        AccessibilityHandler::postAnnouncement (
            voice < 0 ? "Selected notes use automatic score voices"
                      : "Selected notes assigned to score voice " + String (voice + 1),
            AccessibilityHandler::AnnouncementPriority::medium);
    }

    void ScoreEditor::setSelectionScoreStaff (int staff)
    {
        if (selection.isEmpty()) return;
        staff = staff < 0 ? -1 : juce::jlimit (0, 1, staff);
        model.undo.beginNewTransaction (staff < 0
            ? "Use automatic score staff" : "Assign score staff");
        for (auto note : selection)
            if (staff < 0) note.removeProperty (ids::scoreStaff, &model.undo);
            else           note.setProperty (ids::scoreStaff, staff, &model.undo);
        voiceAssignmentDirty = true;
        updateAccessibleDescription();
        repaint();
        AccessibilityHandler::postAnnouncement (staff < 0
            ? "Selected notes use automatic staff placement"
            : "Selected notes assigned to the "
                + String (staff == 0 ? "treble" : "bass") + " staff",
            AccessibilityHandler::AnnouncementPriority::medium);
    }

    void ScoreEditor::setSelectionBeamGroup (bool grouped)
    {
        if (selection.isEmpty()) return;
        model.undo.beginNewTransaction (grouped
            ? "Create cross-staff beam group" : "Clear manual beam group");
        const int group = grouped
            ? Random::getSystemRandom().nextInt (0x7ffffffe) + 1 : 0;
        for (auto note : selection)
            if (grouped) note.setProperty (ids::scoreBeamGroup, group, &model.undo);
            else         note.removeProperty (ids::scoreBeamGroup, &model.undo);
        voiceAssignmentDirty = true;
        updateAccessibleDescription();
        repaint();
        AccessibilityHandler::postAnnouncement (grouped
            ? "Selected notes assigned to one manual beam group"
            : "Manual beam group cleared from selected notes",
            AccessibilityHandler::AnnouncementPriority::medium);
    }

    void ScoreEditor::setSelectionTuplet (int number, int inTimeOf)
    {
        if (selection.size() < 2) return;
        notation::TupletMembership requested { 1, number, inTimeOf };
        if (! notation::validTupletMembership (requested))
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Invalid tuplet ratio", "Use values from 1 to 32, with different numbers.");
            return;
        }
        std::vector<double> onsets;
        for (const auto& note : selection)
            onsets.push_back ((double) note.getProperty (ids::start, 0.0));
        std::sort (onsets.begin(), onsets.end());
        onsets.erase (std::unique (onsets.begin(), onsets.end(), [] (double a, double b)
        {
            return std::abs (a - b) < 1.0e-7;
        }), onsets.end());
        if ((int) onsets.size() != number)
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Tuplet selection does not match",
                "A " + String (number) + ":" + String (inTimeOf)
                    + " tuplet needs exactly " + String (number)
                    + " distinct note onsets. Chord tones may share an onset.");
            return;
        }

        requested.group = Random::getSystemRandom().nextInt (0x7ffffffe) + 1;
        model.undo.beginNewTransaction ("Create explicit tuplet");
        for (auto note : selection)
        {
            auto memberships = notation::parseTupletMemberships (
                note.getProperty (ids::scoreTuplets, "").toString().toStdString());
            memberships.push_back (requested);
            note.setProperty (ids::scoreTuplets,
                String (notation::encodeTupletMemberships (std::move (memberships))),
                &model.undo);
        }
        repaint();
        updateAccessibleDescription();
        AccessibilityHandler::postAnnouncement (
            "Created explicit " + String (number) + ":" + String (inTimeOf)
                + " tuplet on selected notes",
            AccessibilityHandler::AnnouncementPriority::medium);
    }

    void ScoreEditor::clearSelectionTuplets()
    {
        if (selection.isEmpty()) return;
        std::vector<int> clearingGroups;
        for (const auto& selected : selection)
            for (const auto& membership : notation::parseTupletMemberships (
                     selected.getProperty (ids::scoreTuplets, "").toString().toStdString()))
                if (std::find (clearingGroups.begin(), clearingGroups.end(), membership.group)
                    == clearingGroups.end())
                    clearingGroups.push_back (membership.group);
        if (clearingGroups.empty()) return;
        model.undo.beginNewTransaction ("Clear explicit tuplets");
        for (auto note : notes())
        {
            auto memberships = notation::parseTupletMemberships (
                note.getProperty (ids::scoreTuplets, "").toString().toStdString());
            memberships.erase (std::remove_if (memberships.begin(), memberships.end(),
                [&clearingGroups] (const auto& membership)
                {
                    return std::find (clearingGroups.begin(), clearingGroups.end(),
                                     membership.group) != clearingGroups.end();
                }), memberships.end());
            const auto encoded = notation::encodeTupletMemberships (std::move (memberships));
            if (encoded.empty()) note.removeProperty (ids::scoreTuplets, &model.undo);
            else note.setProperty (ids::scoreTuplets, String (encoded), &model.undo);
        }
        repaint();
        updateAccessibleDescription();
        AccessibilityHandler::postAnnouncement (
            "Cleared explicit tuplet groups from the score",
            AccessibilityHandler::AnnouncementPriority::medium);
    }

    void ScoreEditor::showCustomTupletDialog()
    {
        std::vector<double> onsets;
        for (const auto& note : selection)
            onsets.push_back ((double) note.getProperty (ids::start, 0.0));
        std::sort (onsets.begin(), onsets.end());
        onsets.erase (std::unique (onsets.begin(), onsets.end(), [] (double a, double b)
        {
            return std::abs (a - b) < 1.0e-7;
        }), onsets.end());
        auto window = std::make_shared<AlertWindow> (
            "Custom tuplet", "Enter the performed-note ratio.",
            MessageBoxIconType::NoIcon);
        window->addTextEditor ("number", String ((int) onsets.size()), juce::String::fromUTF8 ("Notes in group (2–32)"));
        window->addTextEditor ("timeOf", "4", juce::String::fromUTF8 ("In the time of (1–32)"));
        window->addButton ("Create", 1, KeyPress (KeyPress::returnKey));
        window->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        window->enterModalState (true, ModalCallbackFunction::create (
            [safe = Component::SafePointer<ScoreEditor> (this), window] (int result)
            {
                if (safe == nullptr || result != 1) return;
                safe->setSelectionTuplet (
                    window->getTextEditorContents ("number").getIntValue(),
                    window->getTextEditorContents ("timeOf").getIntValue());
            }), false);
    }

    void ScoreEditor::setSelectionSlur (bool grouped)
    {
        if (selection.isEmpty()) return;
        if (grouped)
        {
            std::vector<double> onsets;
            for (const auto& note : selection)
                onsets.push_back ((double) note.getProperty (ids::start, 0.0));
            std::sort (onsets.begin(), onsets.end());
            onsets.erase (std::unique (onsets.begin(), onsets.end(), [] (double a, double b)
            {
                return std::abs (a - b) < 1.0e-7;
            }), onsets.end());
            if (onsets.size() < 2)
            {
                AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                    "Slur selection does not span notes",
                    "Select notes at two or more distinct onsets.");
                return;
            }
            const int group = Random::getSystemRandom().nextInt (0x7ffffffe) + 1;
            model.undo.beginNewTransaction ("Create score slur");
            for (auto note : selection)
            {
                auto groups = notation::parsePositiveGroupIds (
                    note.getProperty (ids::scoreSlurs, "").toString().toStdString());
                groups.push_back (group);
                note.setProperty (ids::scoreSlurs,
                    String (notation::encodePositiveGroupIds (std::move (groups))), &model.undo);
            }
            repaint();
            updateAccessibleDescription();
            return;
        }

        std::vector<int> clearingGroups;
        for (const auto& selected : selection)
            for (const int group : notation::parsePositiveGroupIds (
                     selected.getProperty (ids::scoreSlurs, "").toString().toStdString()))
                if (std::find (clearingGroups.begin(), clearingGroups.end(), group)
                    == clearingGroups.end())
                    clearingGroups.push_back (group);
        if (clearingGroups.empty()) return;
        model.undo.beginNewTransaction ("Clear score slurs");
        for (auto note : notes())
        {
            auto groups = notation::parsePositiveGroupIds (
                note.getProperty (ids::scoreSlurs, "").toString().toStdString());
            groups.erase (std::remove_if (groups.begin(), groups.end(), [&] (int group)
            {
                return std::find (clearingGroups.begin(), clearingGroups.end(), group)
                    != clearingGroups.end();
            }), groups.end());
            const auto encoded = notation::encodePositiveGroupIds (std::move (groups));
            if (encoded.empty()) note.removeProperty (ids::scoreSlurs, &model.undo);
            else note.setProperty (ids::scoreSlurs, String (encoded), &model.undo);
        }
        repaint();
        updateAccessibleDescription();
    }

    void ScoreEditor::showScoreTextDialog()
    {
        if (selection.isEmpty()) return;
        const auto first = selection.getFirst();
        auto window = std::make_shared<AlertWindow> (
            "Score text", "Attach an expression or lyric to the selected note onsets.",
            MessageBoxIconType::NoIcon);
        window->addTextEditor ("text", first.getProperty (ids::scoreText, "").toString(),
                               "Text (up to 80 characters)");
        window->addComboBox ("placement", { "Expression above", "Lyric below" }, "Placement");
        if (auto* placement = window->getComboBoxComponent ("placement"))
            placement->setSelectedId (
                first.getProperty (ids::scoreTextPlacement, "below").toString() == "above" ? 1 : 2,
                dontSendNotification);
        window->addButton ("Apply", 1, KeyPress (KeyPress::returnKey));
        window->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        window->enterModalState (true, ModalCallbackFunction::create (
            [safe = Component::SafePointer<ScoreEditor> (this), window] (int result)
            {
                if (safe == nullptr || result != 1) return;
                auto textValue = window->getTextEditorContents ("text")
                    .replaceCharacters ("\r\n", "  ").trim().substring (0, 80);
                const auto placement = window->getComboBoxComponent ("placement") != nullptr
                    && window->getComboBoxComponent ("placement")->getSelectedId() == 1
                    ? String ("above") : String ("below");
                safe->model.undo.beginNewTransaction (textValue.isEmpty()
                    ? "Clear score text" : "Set score text");
                for (auto note : safe->selection)
                {
                    if (textValue.isEmpty())
                    {
                        note.removeProperty (ids::scoreText, &safe->model.undo);
                        note.removeProperty (ids::scoreTextPlacement, &safe->model.undo);
                    }
                    else
                    {
                        note.setProperty (ids::scoreText, textValue, &safe->model.undo);
                        note.setProperty (ids::scoreTextPlacement, placement, &safe->model.undo);
                    }
                }
                safe->repaint();
                safe->updateAccessibleDescription();
            }), false);
    }

    void ScoreEditor::clearSelectionScoreText()
    {
        if (selection.isEmpty()) return;
        model.undo.beginNewTransaction ("Clear score text");
        for (auto note : selection)
        {
            note.removeProperty (ids::scoreText, &model.undo);
            note.removeProperty (ids::scoreTextPlacement, &model.undo);
        }
        repaint();
        updateAccessibleDescription();
    }

    void ScoreEditor::setSelectionArticulation (const String& requested)
    {
        if (selection.isEmpty()) return;
        const String value = requested == "staccato" || requested == "tenuto"
            || requested == "accent" || requested == "marcato" ? requested : String();
        model.undo.beginNewTransaction (value.isEmpty()
            ? "Clear score articulation" : "Set score articulation");
        for (auto note : selection)
            if (value.isEmpty()) note.removeProperty (ids::scoreArticulation, &model.undo);
            else                 note.setProperty (ids::scoreArticulation, value, &model.undo);
        updateAccessibleDescription();
        repaint();
        AccessibilityHandler::postAnnouncement (
            value.isEmpty() ? "Selected score articulations cleared"
                            : "Selected notes marked " + value,
            AccessibilityHandler::AnnouncementPriority::medium);
    }

    void ScoreEditor::setSelectionDynamic (int level)
    {
        if (selection.isEmpty()) return;
        static constexpr std::array<const char*, 6> names { "pp", "p", "mp", "mf", "f", "ff" };
        level = level < 0 ? -1 : juce::jlimit (0, 5, level);
        model.undo.beginNewTransaction (level < 0
            ? "Use velocity-derived dynamics" : "Set score dynamic");
        for (auto note : selection)
            if (level < 0) note.removeProperty (ids::scoreDynamic, &model.undo);
            else           note.setProperty (ids::scoreDynamic, names[(size_t) level], &model.undo);
        updateAccessibleDescription();
        repaint();
        AccessibilityHandler::postAnnouncement (
            level < 0 ? "Selected notes use velocity-derived dynamics"
                      : "Selected notes marked " + String (names[(size_t) level]),
            AccessibilityHandler::AnnouncementPriority::medium);
    }

    void ScoreEditor::chooseMusicXmlExport()
    {
        if (! midiSource.isValid()) return;
        auto name = clip.getProperty (ids::name, "MIDI part").toString().trim();
        if (name.isEmpty()) name = "MIDI part";
        auto defaultFile = File::getSpecialLocation (File::userDocumentsDirectory)
            .getChildFile (File::createLegalFileName (name) + ".musicxml");
        fileChooser = std::make_unique<FileChooser> (
            "Export score as MusicXML", defaultFile, "*.musicxml");
        fileChooser->launchAsync (FileBrowserComponent::saveMode
                                | FileBrowserComponent::canSelectFiles
                                | FileBrowserComponent::warnAboutOverwriting,
            [safe = Component::SafePointer<ScoreEditor> (this), name] (const FileChooser& chooser)
            {
                if (safe == nullptr) return;
                const auto file = chooser.getResult();
                if (file == File()) return;
                musicxml::Document document;
                document.title = name;
                document.bpm = safe->model.getBpm();
                const auto signature = safe->model.getTimeSig();
                document.numerator = signature.num;
                document.denominator = signature.den;
                document.notes.reserve ((size_t) safe->notes().getNumChildren());
                for (const auto note : safe->notes())
                    document.notes.push_back ({
                        (int) note.getProperty (ids::note, 60),
                        (double) note.getProperty (ids::start, 0.0),
                        (double) note.getProperty (ids::length, 1.0),
                        (float) note.getProperty (ids::velocity, 0.8f),
                        ProjectModel::getNoteChannel (note) });
                const auto xml = musicxml::write (document);
                if (xml.isEmpty() || ! file.replaceWithText (xml))
                {
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                        "MusicXML export failed",
                        "The score could not be encoded or written. Check the destination and score size.");
                    return;
                }
                AccessibilityHandler::postAnnouncement (
                    "MusicXML export complete", AccessibilityHandler::AnnouncementPriority::medium);
            });
    }

    void ScoreEditor::chooseScorePdfExport (bool openForPrinting)
    {
        if (! midiSource.isValid()) return;
        auto name = clip.getProperty (ids::name, "MIDI part").toString().trim();
        if (name.isEmpty()) name = "MIDI part";
        auto defaultFile = File::getSpecialLocation (File::userDocumentsDirectory)
            .getChildFile (File::createLegalFileName (name) + ".pdf");
        fileChooser = std::make_unique<FileChooser> (
            openForPrinting ? "Create PDF to print" : "Export score as PDF",
            defaultFile, "*.pdf");
        fileChooser->launchAsync (FileBrowserComponent::saveMode
                                | FileBrowserComponent::canSelectFiles
                                | FileBrowserComponent::warnAboutOverwriting,
            [safe = Component::SafePointer<ScoreEditor> (this), name, openForPrinting]
            (const FileChooser& chooser)
            {
                if (safe == nullptr) return;
                auto file = chooser.getResult();
                if (file == File()) return;
                if (file.getFileExtension().isEmpty()) file = file.withFileExtension ("pdf");

                auto options = safe->scorePdfOptions;
                options.title = name.toStdString();
                options.subtitle = "Dish Soap score - "
                    + String (safe->model.getBpm(), 2).toStdString() + " BPM";
                std::vector<scorepdf::Note> printableNotes;
                printableNotes.reserve ((size_t) safe->notes().getNumChildren());
                for (const auto note : safe->notes())
                {
                    scorepdf::Note printable;
                    printable.midi = (int) note.getProperty (ids::note, 60);
                    printable.startQuarter = (double) note.getProperty (ids::start, 0.0);
                    printable.lengthQuarters = (double) note.getProperty (ids::length, 1.0);
                    printable.velocity = (float) note.getProperty (ids::velocity, 0.8f);
                    printable.staff = note.hasProperty (ids::scoreStaff)
                        ? juce::jlimit (0, 1, (int) note.getProperty (ids::scoreStaff)) : -1;
                    printable.articulation = note.getProperty (
                        ids::scoreArticulation, "").toString().toStdString();
                    printable.dynamic = note.getProperty (
                        ids::scoreDynamic, "").toString().toStdString();
                    printable.text = note.getProperty (
                        ids::scoreText, "").toString().toStdString();
                    printable.textAbove = note.getProperty (
                        ids::scoreTextPlacement, "below").toString() == "above";
                    printable.tuplets = note.getProperty (
                        ids::scoreTuplets, "").toString().toStdString();
                    printable.slurs = note.getProperty (
                        ids::scoreSlurs, "").toString().toStdString();
                    printableNotes.push_back (std::move (printable));
                }
                const auto rendered = scorepdf::render (printableNotes,
                    safe->sourceMeterMap(), safe->sourceKeyMap(), options);
                if (! rendered.ok() || ! file.replaceWithData (
                        rendered.bytes.data(), rendered.bytes.size()))
                {
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                        "PDF export failed", rendered.error.empty()
                            ? "The print-ready score could not be written. Check the destination."
                            : String (rendered.error));
                    return;
                }
                AccessibilityHandler::postAnnouncement (
                    "Score PDF export complete, " + String (rendered.layout.pageCount)
                        + (rendered.layout.pageCount == 1 ? " page" : " pages"),
                    AccessibilityHandler::AnnouncementPriority::medium);
                if (openForPrinting && ! file.startAsProcess())
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::InfoIcon,
                        "PDF ready to print",
                        "The PDF was saved, but no system PDF viewer could be opened automatically.");
            });
    }

    void ScoreEditor::chooseMusicXmlImport (bool mergeAtPlayhead)
    {
        if (! midiSource.isValid()) return;
        fileChooser = std::make_unique<FileChooser> (
            mergeAtPlayhead ? "Import MusicXML at playhead" : "Replace notes from MusicXML",
            File::getSpecialLocation (File::userDocumentsDirectory), "*.musicxml;*.xml");
        fileChooser->launchAsync (FileBrowserComponent::openMode
                                | FileBrowserComponent::canSelectFiles,
            [safe = Component::SafePointer<ScoreEditor> (this), mergeAtPlayhead]
            (const FileChooser& chooser)
            {
                if (safe == nullptr) return;
                const auto file = chooser.getResult();
                if (! file.existsAsFile()) return;
                if (file.getSize() < 0 || (uint64) file.getSize() > musicxml::maxXmlBytes)
                {
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                        "MusicXML import rejected", "The file exceeds the 16 MiB safety limit.");
                    return;
                }
                const auto parsed = musicxml::parse (file.loadFileAsString());
                if (! parsed.ok())
                {
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                        "MusicXML import rejected", parsed.error);
                    return;
                }
                safe->applyImportedMusicXml (parsed.document, mergeAtPlayhead);
            });
    }

    void ScoreEditor::applyImportedMusicXml (const musicxml::Document& document,
                                              bool mergeAtPlayhead)
    {
        if (! midiSource.isValid()) return;
        double first = 0.0;
        if (! document.notes.empty())
        {
            first = document.notes.front().startQuarter;
            for (const auto& note : document.notes) first = juce::jmin (first, note.startQuarter);
        }
        const double anchor = mergeAtPlayhead
            ? (playheadQuarter >= 0.0 ? snapped (playheadQuarter) : snapped (viewStartQuarter))
            : first;
        const double offset = mergeAtPlayhead ? anchor - first : 0.0;
        const int firstAdded = mergeAtPlayhead ? notes().getNumChildren() : 0;
        const auto applied = musicxml::applyToMidiSource (model, midiSource, document,
            offset, ! mergeAtPlayhead, mergeAtPlayhead
                ? "Import MusicXML at playhead" : "Replace notes from MusicXML");
        if (! applied.ok())
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "MusicXML import rejected", applied.error);
            return;
        }
        selection.clear();
        auto importedNotes = notes();
        for (int index = firstAdded; index < importedNotes.getNumChildren(); ++index)
            selection.add (importedNotes.getChild (index));
        if (applied.endQuarter > 0.0)
        {
            const double current = (double) clip.getProperty (ids::length, 0.0);
            const double next = mergeAtPlayhead
                ? juce::jmax (current, applied.endQuarter) : applied.endQuarter;
            model.setMidiClipSourceLengthSeconds (clip,
                music::TempoMap (model.getBpm()).toSeconds (next), &model.undo);
        }
        updateAccessibleDescription();
        repaint();
        AccessibilityHandler::postAnnouncement (
            "Imported " + String (applied.notesAdded)
                + " MusicXML notes. Project tempo and meter were retained.",
            AccessibilityHandler::AnnouncementPriority::medium);
    }

    ValueTree ScoreEditor::notes() const
    {
        return ProjectModel::getNotes (midiSource);
    }

    ScoreEditor::Geometry ScoreEditor::geometry() const
    {
        Geometry result;
        const float available = juce::jmax (120.0f, (float) getHeight() - rulerHeight - 24.0f);
        result.lineSpacing = juce::jlimit (8.0f, 13.0f, available / 13.0f);
        const float total = result.lineSpacing * 12.0f;
        const float top = rulerHeight + juce::jmax (10.0f, (available - total) * 0.5f);
        result.trebleTop = top;
        result.trebleBottom = top + result.lineSpacing * 4.0f;
        result.bassTop = top + result.lineSpacing * 8.0f;
        result.bassBottom = top + result.lineSpacing * 12.0f;
        return result;
    }

    float ScoreEditor::xForQuarter (double quarter) const
    {
        return leftMargin + (float) ((quarter - viewStartQuarter) * pixelsPerQuarter);
    }

    double ScoreEditor::quarterForX (float x) const
    {
        return juce::jmax (0.0, viewStartQuarter
            + ((double) x - (double) leftMargin) / (double) pixelsPerQuarter);
    }

    float ScoreEditor::yForPitch (int midiNote, notation::Clef clef,
                                  double sourceQuarter) const
    {
        const auto g = geometry();
        const float bottom = clef == notation::Clef::treble ? g.trebleBottom : g.bassBottom;
        const auto key = sourceQuarter >= 0.0
            ? keyAtQuarter (sourceQuarter) : music::KeySignature { keyRoot, keyMode };
        return bottom - (float) notation::staffStep (
            notation::spellPitch (midiNote,
                notation::keyPrefersFlats (key.root, key.mode)), clef)
            * g.lineSpacing * 0.5f;
    }

    notation::Clef ScoreEditor::clefForNote (const ValueTree& note, int pitch,
                                              double sourceQuarter) const
    {
        if (note.hasProperty (ids::scoreStaff))
            return (int) note.getProperty (ids::scoreStaff, 0) == 1
                ? notation::Clef::bass : notation::Clef::treble;
        const auto key = keyAtQuarter (sourceQuarter);
        return notation::spellPitch (pitch,
            notation::keyPrefersFlats (key.root, key.mode)).clef;
    }

    int ScoreEditor::pitchForY (float y) const
    {
        const auto g = geometry();
        int bestPitch = 60;
        float bestDistance = std::numeric_limits<float>::max();
        for (const auto clef : { notation::Clef::treble, notation::Clef::bass })
        {
            const float bottom = clef == notation::Clef::treble ? g.trebleBottom : g.bassBottom;
            const int step = roundToInt ((bottom - y) * 2.0f / g.lineSpacing);
            const int pitch = notation::naturalMidiForStaffStep (step, clef);
            const float distance = std::abs (yForPitch (pitch, clef) - y);
            if (distance < bestDistance)
            {
                bestDistance = distance;
                bestPitch = pitch;
            }
        }
        return bestPitch;
    }

    Rectangle<float> ScoreEditor::noteHeadBoundsAt (int pitch, double quarter) const
    {
        pitch = juce::jlimit (0, 127, pitch);
        const auto key = keyAtQuarter (quarter);
        const auto spelled = notation::spellPitch (
            pitch, notation::keyPrefersFlats (key.root, key.mode));
        return noteHeadBoundsAtClef (pitch, quarter, spelled.clef);
    }

    Rectangle<float> ScoreEditor::noteHeadBoundsAtClef (
        int pitch, double quarter, notation::Clef clef) const
    {
        pitch = juce::jlimit (0, 127, pitch);
        const float x = xForQuarter (quarter);
        const float y = yForPitch (pitch, clef, quarter);
        return { x - 6.0f, y - 4.5f, 12.0f, 9.0f };
    }

    Rectangle<float> ScoreEditor::noteHeadBounds (const ValueTree& note) const
    {
        const int pitch = (int) note.getProperty (ids::note, 60);
        const double start = (double) note.getProperty (ids::start, 0.0);
        return noteHeadBoundsAtClef (pitch, start, clefForNote (note, pitch, start));
    }

    Rectangle<float> ScoreEditor::noteHitBounds (const ValueTree& note) const
    {
        auto head = noteHeadBounds (note).expanded (4.0f, 5.0f);
        const float end = xForQuarter ((double) note.getProperty (ids::start, 0.0)
                                     + (double) note.getProperty (ids::length, 1.0));
        return head.getUnion ({ head.getCentreX(), head.getY(),
                                juce::jmax (1.0f, end - head.getCentreX()), head.getHeight() });
    }

    ValueTree ScoreEditor::noteAt (Point<float> point) const
    {
        const auto list = notes();
        for (int i = list.getNumChildren(); --i >= 0;)
            if (noteHitBounds (list.getChild (i)).contains (point))
                return list.getChild (i);
        return {};
    }

    bool ScoreEditor::onDurationHandle (const ValueTree& note, Point<float> point) const
    {
        const double end = (double) note.getProperty (ids::start, 0.0)
                         + (double) note.getProperty (ids::length, 1.0);
        const float y = noteHeadBounds (note).getCentreY();
        return Rectangle<float> (xForQuarter (end) - 7.0f, y - 8.0f, 14.0f, 16.0f)
            .contains (point);
    }

    double ScoreEditor::snapped (double quarter, bool floorToCell) const
    {
        return snapOn ? notation::snappedQuarter (quarter, gridDivisor, floorToCell)
                      : juce::jmax (0.0, quarter);
    }

    double ScoreEditor::contentEndQuarter() const
    {
        double end = viewStartQuarter + juce::jmax (1.0, ((double) getWidth() - leftMargin)
                                                          / (double) pixelsPerQuarter);
        for (const auto note : notes())
            end = juce::jmax (end, (double) note.getProperty (ids::start, 0.0)
                                   + (double) note.getProperty (ids::length, 0.0));
        return end;
    }

    void ScoreEditor::drawStaff (Graphics& graphics, notation::Clef clef,
                                 float top, float bottom)
    {
        const auto g = geometry();
        graphics.setColour (c::text.withAlpha (0.72f));
        for (int line = 0; line < 5; ++line)
        {
            const float y = top + (float) line * g.lineSpacing;
            graphics.drawHorizontalLine (roundToInt (y), leftMargin - 8.0f,
                                         (float) getWidth() - 12.0f);
        }
        graphics.setFont (theme::type::ui (
            clef == notation::Clef::treble ? 28.0f : 24.0f, true));
        graphics.drawText (clef == notation::Clef::treble ? "G" : "F",
                           30, roundToInt (top - g.lineSpacing), 34,
                           roundToInt (bottom - top + g.lineSpacing * 2.0f),
                           Justification::centred);
    }

    void ScoreEditor::drawLedgerLines (Graphics& graphics, float x, int step,
                                       notation::Clef, float bottom)
    {
        const auto g = geometry();
        graphics.setColour (c::text.withAlpha (0.80f));
        if (step < 0)
            for (int ledger = -2; ledger >= step; ledger -= 2)
                graphics.drawLine (x - 9.0f, bottom - (float) ledger * g.lineSpacing * 0.5f,
                                   x + 9.0f, bottom - (float) ledger * g.lineSpacing * 0.5f, 1.1f);
        else if (step > 8)
            for (int ledger = 10; ledger <= step; ledger += 2)
                graphics.drawLine (x - 9.0f, bottom - (float) ledger * g.lineSpacing * 0.5f,
                                   x + 9.0f, bottom - (float) ledger * g.lineSpacing * 0.5f, 1.1f);
    }

    void ScoreEditor::drawTie (Graphics& graphics, float startX, float endX, float y,
                               Colour ink, bool above)
    {
        if (endX <= startX + 5.0f) return;
        const float direction = above ? -1.0f : 1.0f;
        const float depth = juce::jlimit (4.0f, 11.0f, (endX - startX) * 0.16f);
        Path outer, inner;
        outer.startNewSubPath (startX, y);
        outer.cubicTo (startX + (endX - startX) * 0.28f, y + direction * depth,
                       startX + (endX - startX) * 0.72f, y + direction * depth,
                       endX, y);
        inner.startNewSubPath (startX + 1.0f, y + direction * 1.6f);
        inner.cubicTo (startX + (endX - startX) * 0.30f, y + direction * (depth - 2.1f),
                       startX + (endX - startX) * 0.70f, y + direction * (depth - 2.1f),
                       endX - 1.0f, y + direction * 1.6f);
        graphics.setColour (ink.withAlpha (0.92f));
        graphics.strokePath (outer, PathStrokeType (1.45f));
        graphics.strokePath (inner, PathStrokeType (0.8f));
    }

    void ScoreEditor::drawArticulation (Graphics& graphics, const ValueTree& note,
                                        Rectangle<float> head, bool stemUp, Colour ink)
    {
        const auto articulation = note.getProperty (ids::scoreArticulation, "").toString();
        if (articulation.isEmpty()) return;
        const float direction = stemUp ? 1.0f : -1.0f;
        const float x = head.getCentreX();
        const float y = head.getCentreY() + direction * 13.0f;
        graphics.setColour (ink);
        if (articulation == "staccato")
            graphics.fillEllipse (x - 2.1f, y - 2.1f, 4.2f, 4.2f);
        else if (articulation == "tenuto")
            graphics.drawLine (x - 5.0f, y, x + 5.0f, y, 1.8f);
        else if (articulation == "accent")
        {
            Path accent;
            accent.startNewSubPath (x - 6.0f, y - 3.5f * direction);
            accent.lineTo (x + 5.0f, y);
            accent.lineTo (x - 6.0f, y + 3.5f * direction);
            graphics.strokePath (accent, PathStrokeType (1.7f,
                PathStrokeType::curved, PathStrokeType::rounded));
        }
        else if (articulation == "marcato")
        {
            Path marcato;
            marcato.startNewSubPath (x - 5.0f, y + direction * 3.5f);
            marcato.lineTo (x, y - direction * 4.0f);
            marcato.lineTo (x + 5.0f, y + direction * 3.5f);
            graphics.strokePath (marcato, PathStrokeType (1.8f,
                PathStrokeType::curved, PathStrokeType::rounded));
        }
    }

    void ScoreEditor::drawRhythmicNoteGlyph (
        Graphics& graphics, const ValueTree& note,
        const notation::RhythmicFragment& fragment, bool selected, bool showAccidental,
        const notation::Duration& writtenDuration, bool drawOwnStem, bool stemUp,
        float voiceOffset, notation::Clef clef, float accidentalOffset)
    {
        const int pitch = juce::jlimit (0, 127, (int) note.getProperty (ids::note, 60));
        const auto key = keyAtQuarter (fragment.startQuarter);
        const auto spelled = notation::spellPitch (
            pitch, notation::keyPrefersFlats (key.root, key.mode));
        const auto geom = geometry();
        const float bottom = clef == notation::Clef::treble
            ? geom.trebleBottom : geom.bassBottom;
        const int step = notation::staffStep (spelled, clef);
        const auto head = noteHeadBoundsAtClef (pitch, fragment.startQuarter, clef)
            .translated (voiceOffset, 0.0f);
        const float x = head.getCentreX(), y = head.getCentreY();
        const Colour ink = selected ? c::accent2 : c::text;

        drawLedgerLines (graphics, x, step, clef, bottom);
        graphics.setColour (ink);
        Path oval;
        oval.addEllipse (head);
        oval.applyTransform (AffineTransform::rotation (-0.22f, x, y));
        if (writtenDuration.openHead())
        {
            graphics.strokePath (oval, PathStrokeType (1.8f));
            graphics.setColour (c::surface);
            graphics.fillEllipse (head.reduced (3.2f, 2.4f));
        }
        else
            graphics.fillPath (oval);

        if (showAccidental && spelled.accidental != 0)
        {
            graphics.setColour (ink);
            graphics.setFont (theme::type::ui (15.0f));
            graphics.drawText (spelled.accidental > 0 ? "#" : "b",
                               roundToInt (x - 20.0f + accidentalOffset),
                               roundToInt (y - 10.0f),
                               10, 20, Justification::centred);
        }

        if (writtenDuration.hasStem() && drawOwnStem)
        {
            const float stemX = stemUp ? head.getRight() - 1.0f : head.getX() + 1.0f;
            const float stemEndY = y + (stemUp ? -30.0f : 30.0f);
            graphics.setColour (ink);
            graphics.drawLine (stemX, y, stemX, stemEndY, 1.5f);
            for (int flag = 0; flag < writtenDuration.flags(); ++flag)
            {
                Path curve;
                const float flagOffset = (float) flag * 6.0f;
                curve.startNewSubPath (stemX, stemEndY + (stemUp ? flagOffset : -flagOffset));
                curve.cubicTo (stemX + 12.0f, stemEndY + (stemUp ? 5.0f : -5.0f),
                               stemX + 11.0f, stemEndY + (stemUp ? 13.0f : -13.0f),
                               stemX + 5.0f, stemEndY + (stemUp ? 17.0f : -17.0f));
                graphics.strokePath (curve, PathStrokeType (1.8f));
            }
        }
        if (writtenDuration.dots > 0)
            graphics.fillEllipse (head.getRight() + 4.0f, y - 1.8f, 3.6f, 3.6f);
        if (showAccidental)
            drawArticulation (graphics, note, head, stemUp, ink);
    }

    void ScoreEditor::drawRest (Graphics& graphics,
                                const notation::RhythmicFragment& fragment,
                                notation::Clef clef, int voice, int voiceCount)
    {
        const auto geom = geometry();
        const float top = clef == notation::Clef::treble ? geom.trebleTop : geom.bassTop;
        float y = top + geom.lineSpacing * 2.0f;
        if (voiceCount > 1)
            y += (voice % 2 == 0 ? -1.0f : 1.0f)
                * geom.lineSpacing * (1.0f + 0.35f * (float) (voice / 2));
        const float x = xForQuarter (fragment.startQuarter);
        const auto duration = fragment.duration;
        graphics.setColour (c::text.withAlpha (0.54f));

        if (duration.denominator == 1)
            graphics.fillRect (x - 6.0f, y - geom.lineSpacing * 0.5f,
                               12.0f, juce::jmax (3.0f, geom.lineSpacing * 0.32f));
        else if (duration.denominator == 2)
            graphics.fillRect (x - 6.0f, y - juce::jmax (3.0f, geom.lineSpacing * 0.32f),
                               12.0f, juce::jmax (3.0f, geom.lineSpacing * 0.32f));
        else if (duration.denominator == 4)
        {
            Path rest;
            rest.startNewSubPath (x + 3.0f, y - 13.0f);
            rest.lineTo (x - 3.0f, y - 4.0f);
            rest.lineTo (x + 3.0f, y + 2.0f);
            rest.lineTo (x - 3.0f, y + 10.0f);
            rest.cubicTo (x + 5.0f, y + 8.0f, x + 7.0f, y + 14.0f, x + 1.0f, y + 15.0f);
            graphics.strokePath (rest, PathStrokeType (2.3f,
                PathStrokeType::curved, PathStrokeType::rounded));
        }
        else
        {
            const int flags = juce::jmax (1, duration.flags());
            graphics.drawLine (x + 3.0f, y - 12.0f, x + 3.0f, y + 11.0f, 1.6f);
            for (int flag = 0; flag < flags; ++flag)
            {
                const float flagY = y - 11.0f + (float) flag * 5.2f;
                graphics.fillEllipse (x - 2.0f, flagY - 2.5f, 6.0f, 5.0f);
                Path tail;
                tail.startNewSubPath (x + 3.0f, flagY);
                tail.cubicTo (x + 11.0f, flagY + 2.0f, x + 10.0f, flagY + 8.0f,
                              x + 6.0f, flagY + 10.0f);
                graphics.strokePath (tail, PathStrokeType (1.5f));
            }
        }
        if (duration.dots > 0)
            graphics.fillEllipse (x + 9.0f, y - 1.8f, 3.6f, 3.6f);
    }

    void ScoreEditor::rebuildEngravingMarks (
        double visibleEnd, const music::TimeSignatureMap& meterMap)
    {
        engravingMarks.clear();
        engravingBeamGroups.clear();
        engravingTupletGroups.clear();
        engravingSlurGroups.clear();
        std::vector<notation::EngravingEvent> events;
        std::vector<notation::TupletAssignment> manualTupletAssignments;
        std::vector<notation::SlurAssignment> slurAssignments;
        const auto fallbackSignature = meterMap.atQuarter (viewStartQuarter);
        const auto keyMap = sourceKeyMap();
        std::size_t fingerprint = 1469598103934665603ull;
        const auto mix = [&fingerprint] (std::size_t value)
        {
            fingerprint ^= value + 0x9e3779b97f4a7c15ull
                         + (fingerprint << 6) + (fingerprint >> 2);
        };
        for (const auto& point : meterMap.points)
        {
            mix (std::hash<double>{} (point.quarter));
            mix ((std::size_t) point.signature.num);
            mix ((std::size_t) point.signature.den);
        }
        for (const auto& point : keyMap.points)
        {
            mix (std::hash<double>{} (point.quarter));
            mix ((std::size_t) point.signature.root);
            mix ((std::size_t) point.signature.mode);
        }
        if (fingerprint != notationMapFingerprint)
        {
            notationMapFingerprint = fingerprint;
            voiceAssignmentDirty = true;
        }
        const double margin = 4.0 / (double) juce::jmax (1, fallbackSignature.den);
        const double first = juce::jmax (0.0, viewStartQuarter - margin);
        const double last = visibleEnd + margin;

        const auto sourceNotes = notes();
        struct TupletRange
        {
            int group = 0;
            double start = std::numeric_limits<double>::max();
            double end = -std::numeric_limits<double>::max();
        };
        std::vector<TupletRange> tupletRanges;
        for (const auto note : sourceNotes)
        {
            const double start = (double) note.getProperty (ids::start, 0.0);
            const double end = start + (double) note.getProperty (ids::length, 1.0);
            for (const auto& membership : notation::parseTupletMemberships (
                     note.getProperty (ids::scoreTuplets, "").toString().toStdString()))
            {
                auto range = std::find_if (tupletRanges.begin(), tupletRanges.end(),
                    [&membership] (const TupletRange& item)
                    {
                        return item.group == membership.group;
                    });
                if (range == tupletRanges.end())
                {
                    tupletRanges.push_back ({ membership.group, start, end });
                    continue;
                }
                range->start = std::min (range->start, start);
                range->end = std::max (range->end, end);
            }
        }
        std::vector<int> visibleTupletGroups;
        for (const auto& range : tupletRanges)
            if (range.end >= first && range.start <= last)
                visibleTupletGroups.push_back (range.group);
        std::vector<TupletRange> slurRanges;
        for (const auto note : sourceNotes)
        {
            const double start = (double) note.getProperty (ids::start, 0.0);
            const double end = start + (double) note.getProperty (ids::length, 1.0);
            for (const int group : notation::parsePositiveGroupIds (
                     note.getProperty (ids::scoreSlurs, "").toString().toStdString()))
            {
                auto range = std::find_if (slurRanges.begin(), slurRanges.end(), [group] (const auto& item)
                {
                    return item.group == group;
                });
                if (range == slurRanges.end()) slurRanges.push_back ({ group, start, end });
                else
                {
                    range->start = std::min (range->start, start);
                    range->end = std::max (range->end, end);
                }
            }
        }
        std::vector<int> visibleSlurGroups;
        for (const auto& range : slurRanges)
            if (range.end >= first && range.start <= last)
                visibleSlurGroups.push_back (range.group);
        if (voiceAssignmentDirty
            || engravingSourceVoices.size() != (size_t) sourceNotes.getNumChildren())
        {
            std::vector<notation::EngravingEvent> sourceEvents;
            std::vector<notation::DynamicCandidate> dynamicCandidates;
            sourceEvents.reserve ((size_t) sourceNotes.getNumChildren());
            dynamicCandidates.reserve ((size_t) sourceNotes.getNumChildren());
            for (int noteIndex = 0; noteIndex < sourceNotes.getNumChildren(); ++noteIndex)
            {
                const auto note = sourceNotes.getChild (noteIndex);
                const int pitch = juce::jlimit (0, 127,
                    (int) note.getProperty (ids::note, 60));
                const double start = (double) note.getProperty (ids::start, 0.0);
                const auto key = keyMap.atQuarter (start);
                const auto spelled = notation::spellPitch (
                    pitch, notation::keyPrefersFlats (key.root, key.mode));
                const auto clef = note.hasProperty (ids::scoreStaff)
                    ? ((int) note.getProperty (ids::scoreStaff, 0) == 1
                        ? notation::Clef::bass : notation::Clef::treble)
                    : spelled.clef;
                const auto barBeat = meterMap.toBarBeatAtQuarter (start);
                sourceEvents.push_back ({ start,
                    (double) note.getProperty (ids::length, 1.0),
                    juce::jmax (0, barBeat.bar - 1),
                    clef == notation::Clef::treble ? 0 : 1,
                    notation::staffStep (spelled, clef), 0, 0, 1,
                    note.hasProperty (ids::scoreVoice)
                        ? juce::jlimit (0, 3, (int) note.getProperty (ids::scoreVoice)) : -1 });
                const auto dynamic = note.getProperty (ids::scoreDynamic, "").toString();
                int overrideLevel = -1;
                if (dynamic == "pp") overrideLevel = 0;
                else if (dynamic == "p")  overrideLevel = 1;
                else if (dynamic == "mp") overrideLevel = 2;
                else if (dynamic == "mf") overrideLevel = 3;
                else if (dynamic == "f")  overrideLevel = 4;
                else if (dynamic == "ff") overrideLevel = 5;
                dynamicCandidates.push_back ({ start,
                    clef == notation::Clef::treble ? 0 : 1,
                    (float) note.getProperty (ids::velocity, 0.8f), overrideLevel });
            }
            const auto assignment = notation::assignVoices (sourceEvents);
            engravingSourceVoices = assignment.voices;
            engravingStaffVoiceCounts = assignment.voiceCounts;
            engravingDynamicChanges = notation::deriveDynamicChanges (
                std::move (dynamicCandidates));
            voiceAssignmentDirty = false;
        }

        for (int noteIndex = 0; noteIndex < sourceNotes.getNumChildren(); ++noteIndex)
        {
            const auto note = sourceNotes.getChild (noteIndex);
            const int pitch = juce::jlimit (0, 127,
                (int) note.getProperty (ids::note, 60));
            const double start = (double) note.getProperty (ids::start, 0.0);
            const auto key = keyMap.atQuarter (start);
            const auto spelled = notation::spellPitch (
                pitch, notation::keyPrefersFlats (key.root, key.mode));
            const auto clef = note.hasProperty (ids::scoreStaff)
                ? ((int) note.getProperty (ids::scoreStaff, 0) == 1
                    ? notation::Clef::bass : notation::Clef::treble)
                : spelled.clef;
            const int staff = clef == notation::Clef::treble ? 0 : 1;
            const int voice = (size_t) noteIndex < engravingSourceVoices.size()
                ? engravingSourceVoices[(size_t) noteIndex] : 0;
            const int voiceCount = juce::jmax (1,
                engravingStaffVoiceCounts[(size_t) staff]);
            const auto noteTuplets = notation::parseTupletMemberships (
                note.getProperty (ids::scoreTuplets, "").toString().toStdString());
            const auto noteSlurs = notation::parsePositiveGroupIds (
                note.getProperty (ids::scoreSlurs, "").toString().toStdString());
            const bool includeWholeTuplet = std::any_of (
                noteTuplets.begin(), noteTuplets.end(), [&visibleTupletGroups] (const auto& membership)
                {
                    return std::find (visibleTupletGroups.begin(), visibleTupletGroups.end(),
                                     membership.group) != visibleTupletGroups.end();
                });
            const bool includeWholeSlur = std::any_of (
                noteSlurs.begin(), noteSlurs.end(), [&visibleSlurGroups] (int group)
                {
                    return std::find (visibleSlurGroups.begin(), visibleSlurGroups.end(), group)
                        != visibleSlurGroups.end();
                });
            const auto fragments = notation::decomposeRhythmMapped (
                start,
                (double) note.getProperty (ids::length, 1.0),
                meterMap);
            for (const auto& fragment : fragments)
            {
                if (! includeWholeTuplet && ! includeWholeSlur
                    && (fragment.startQuarter + fragment.lengthQuarters < first
                        || fragment.startQuarter > last))
                    continue;
                engravingMarks.push_back ({ note, noteIndex, fragment, fragment.duration,
                                             voice, voiceCount, 0.0f, 0.0f, clef });
                const size_t eventIndex = events.size();
                events.push_back ({ fragment.startQuarter, fragment.lengthQuarters,
                    fragment.measureIndex,
                    staff,
                    notation::staffStep (spelled, clef),
                    fragment.duration.flags(), voice, voiceCount, -1,
                    fragment.beatQuarters, fragment.barStartQuarter,
                    fragment.barEndQuarter,
                    std::abs (fragment.startQuarter - start) < 1.0e-7
                        ? spelled.accidental : 0,
                    std::abs (fragment.startQuarter - start) < 1.0e-7
                        ? (int) note.getProperty (ids::scoreBeamGroup, 0) : 0 });
                if (std::abs (fragment.startQuarter - start) < 1.0e-7)
                {
                    for (const auto& membership : noteTuplets)
                        manualTupletAssignments.push_back ({ eventIndex, membership });
                    for (const int group : noteSlurs)
                        slurAssignments.push_back ({ eventIndex, group });
                }
            }
        }

        const auto collisionOffsets = notation::chordCollisionOffsets (events);
        for (size_t index = 0; index < engravingMarks.size(); ++index)
            engravingMarks[index].collisionOffsetX = collisionOffsets[index];
        const auto accidentalOffsets = notation::accidentalCollisionOffsets (events);
        for (size_t index = 0; index < engravingMarks.size(); ++index)
            engravingMarks[index].accidentalOffsetX = accidentalOffsets[index];

        engravingTupletGroups = notation::detectTuplets (
            events, fallbackSignature.num, fallbackSignature.den);
        auto manualTuplets = notation::buildManualTuplets (
            events, manualTupletAssignments);
        std::vector<bool> manualMembers (events.size(), false);
        for (const auto& group : manualTuplets)
            for (const auto member : group.members)
                if (member < manualMembers.size()) manualMembers[member] = true;
        engravingTupletGroups.erase (std::remove_if (
            engravingTupletGroups.begin(), engravingTupletGroups.end(),
            [&manualMembers] (const notation::TupletGroup& group)
            {
                return std::any_of (group.members.begin(), group.members.end(),
                    [&manualMembers] (size_t member)
                    {
                        return member < manualMembers.size() && manualMembers[member];
                    });
            }), engravingTupletGroups.end());
        for (const auto& group : engravingTupletGroups)
            for (const auto member : group.members)
                if (member < engravingMarks.size())
                {
                    engravingMarks[member].writtenDuration = group.writtenDuration;
                    events[member].flags = group.writtenDuration.flags();
                }
        std::vector<double> manualRatios (events.size(), 1.0);
        for (const auto& assignment : manualTupletAssignments)
            if (assignment.eventIndex < manualRatios.size()
                && std::any_of (manualTuplets.begin(), manualTuplets.end(),
                    [&assignment] (const notation::TupletGroup& group)
                    {
                        return group.manualGroup == assignment.membership.group;
                    }))
                manualRatios[assignment.eventIndex]
                    *= (double) assignment.membership.number
                     / (double) assignment.membership.inTimeOf;
        for (size_t index = 0; index < events.size(); ++index)
            if (std::abs (manualRatios[index] - 1.0) > 1.0e-9)
            {
                engravingMarks[index].writtenDuration = notation::classifyDuration (
                    events[index].lengthQuarters * manualRatios[index]);
                events[index].flags = engravingMarks[index].writtenDuration.flags();
            }
        engravingTupletGroups.insert (engravingTupletGroups.end(),
            std::make_move_iterator (manualTuplets.begin()),
            std::make_move_iterator (manualTuplets.end()));
        engravingSlurGroups = notation::buildSlurGroups (events, slurAssignments);

        engravingBeamGroups = notation::groupBeams (
            events, fallbackSignature.num, fallbackSignature.den);
        for (const auto& group : engravingBeamGroups)
            for (const auto member : group.members)
                if (member < engravingMarks.size())
                {
                    engravingMarks[member].beamed = true;
                    engravingMarks[member].beamStemsUp = group.crossStaff
                        ? engravingMarks[member].clef == notation::Clef::bass
                        : group.stemsUp;
                }
    }

    const ScoreEditor::EngravingMark* ScoreEditor::engravingMarkFor (
        int sourceNoteIndex, double start) const
    {
        const auto first = std::lower_bound (engravingMarks.begin(), engravingMarks.end(),
            sourceNoteIndex, [] (const EngravingMark& mark, int index)
            {
                return mark.sourceNoteIndex < index;
            });
        for (auto cursor = first;
             cursor != engravingMarks.end() && cursor->sourceNoteIndex == sourceNoteIndex;
             ++cursor)
            if (std::abs (cursor->fragment.startQuarter - start) < 1.0e-7)
                return &*cursor;
        return nullptr;
    }

    float ScoreEditor::voiceOffsetX (int voice, int voiceCount) noexcept
    {
        if (voiceCount <= 1) return 0.0f;
        const float distance = 2.2f + 0.65f * (float) (voice / 2);
        return voice % 2 == 0 ? -distance : distance;
    }

    Rectangle<float> ScoreEditor::noteHeadBoundsFor (const EngravingMark& mark) const
    {
        return noteHeadBoundsAtClef ((int) mark.note.getProperty (ids::note, 60),
                                     mark.fragment.startQuarter, mark.clef)
            .translated (voiceOffsetX (mark.voice, mark.voiceCount)
                         + mark.collisionOffsetX, 0.0f);
    }

    void ScoreEditor::drawBeamGroups (Graphics& graphics)
    {
        struct Onset { float x = 0.0f; int flags = 1; bool stemsUp = true; };
        for (const auto& group : engravingBeamGroups)
        {
            if (group.members.empty()) continue;
            float minX = std::numeric_limits<float>::max();
            float maxX = -std::numeric_limits<float>::max();
            float beamY = group.stemsUp ? std::numeric_limits<float>::max()
                                        : -std::numeric_limits<float>::max();
            if (group.crossStaff)
            {
                const auto geom = geometry();
                beamY = (geom.trebleBottom + geom.bassTop) * 0.5f;
            }
            bool selected = false;
            std::vector<Onset> onsets;
            for (const auto member : group.members)
            {
                if (member >= engravingMarks.size()) continue;
                const auto& mark = engravingMarks[member];
                const auto head = noteHeadBoundsFor (mark);
                const bool stemsUp = mark.beamStemsUp;
                const float stemX = stemsUp ? head.getRight() - 1.0f
                                            : head.getX() + 1.0f;
                minX = juce::jmin (minX, stemX);
                maxX = juce::jmax (maxX, stemX);
                if (! group.crossStaff)
                    beamY = stemsUp
                        ? juce::jmin (beamY, head.getCentreY() - 30.0f)
                        : juce::jmax (beamY, head.getCentreY() + 30.0f);
                selected = selected || selection.contains (mark.note);
                auto onset = std::find_if (onsets.begin(), onsets.end(), [stemX] (const Onset& item)
                {
                    return std::abs (item.x - stemX) < 0.5f;
                });
                if (onset == onsets.end())
                    onsets.push_back ({ stemX, mark.writtenDuration.flags(), stemsUp });
                else
                    onset->flags = juce::jmax (onset->flags, mark.writtenDuration.flags());
            }
            if (maxX <= minX + 1.0f) continue;
            std::sort (onsets.begin(), onsets.end(), [] (const Onset& a, const Onset& b)
            {
                return a.x < b.x;
            });
            const Colour ink = selected ? c::accent2 : c::text;
            graphics.setColour (ink);
            for (const auto member : group.members)
            {
                if (member >= engravingMarks.size()) continue;
                const auto& mark = engravingMarks[member];
                const auto head = noteHeadBoundsFor (mark);
                const float stemX = mark.beamStemsUp ? head.getRight() - 1.0f
                                                     : head.getX() + 1.0f;
                graphics.drawLine (stemX, head.getCentreY(), stemX, beamY, 1.55f);
            }
            graphics.drawLine (minX, beamY, maxX, beamY, 4.2f);

            for (int level = 2; level <= group.maxFlags; ++level)
            {
                for (size_t index = 0; index < onsets.size(); ++index)
                {
                    if (onsets[index].flags < level) continue;
                    const float y = beamY + (onsets[index].stemsUp ? 6.0f : -6.0f)
                                        * (float) (level - 1);
                    if (index + 1 < onsets.size() && onsets[index + 1].flags >= level)
                    {
                        const float nextY = beamY
                            + (onsets[index + 1].stemsUp ? 6.0f : -6.0f)
                                * (float) (level - 1);
                        graphics.drawLine (onsets[index].x, y,
                                           onsets[index + 1].x, nextY, 3.5f);
                    }
                    else if (index == 0 || onsets[index - 1].flags < level)
                    {
                        const float direction = index + 1 < onsets.size() ? 1.0f : -1.0f;
                        graphics.drawLine (onsets[index].x, y,
                                           onsets[index].x + direction * 10.0f, y, 3.5f);
                    }
                }
            }
        }
    }

    void ScoreEditor::drawTupletGroups (Graphics& graphics)
    {
        for (const auto& group : engravingTupletGroups)
        {
            if (group.members.empty()) continue;
            float minX = std::numeric_limits<float>::max();
            float maxX = -std::numeric_limits<float>::max();
            float minY = std::numeric_limits<float>::max();
            float maxY = -std::numeric_limits<float>::max();
            bool stemsUp = true;
            bool beamed = false;
            double stepTotal = 0.0;
            int stepSamples = 0, groupVoice = 0, groupVoiceCount = 1;
            for (const auto member : group.members)
            {
                if (member >= engravingMarks.size()) continue;
                const auto& mark = engravingMarks[member];
                const auto head = noteHeadBoundsFor (mark);
                minX = juce::jmin (minX, head.getCentreX());
                maxX = juce::jmax (maxX, head.getCentreX());
                minY = juce::jmin (minY, head.getCentreY());
                maxY = juce::jmax (maxY, head.getCentreY());
                beamed = beamed || mark.beamed;
                if (mark.beamed) stemsUp = mark.beamStemsUp;
                const auto key = keyAtQuarter (mark.fragment.startQuarter);
                const auto spelled = notation::spellPitch (
                    (int) mark.note.getProperty (ids::note, 60),
                    notation::keyPrefersFlats (key.root, key.mode));
                stepTotal += notation::staffStep (spelled, mark.clef);
                ++stepSamples;
                groupVoice = mark.voice;
                groupVoiceCount = mark.voiceCount;
            }
            if (maxX <= minX + 1.0f) continue;
            if (! beamed)
                stemsUp = groupVoiceCount > 1 ? groupVoice % 2 == 0
                    : stepTotal / (double) juce::jmax (1, stepSamples) < 4.0;
            const float nestingOffset = (float) group.nestingLevel * 15.0f;
            const float labelY = stemsUp ? minY - 45.0f - nestingOffset
                                         : maxY + 31.0f + nestingOffset;
            const String labelText = group.manual
                ? String (group.number) + ":" + String (group.inTimeOf)
                : String (group.number);
            const float labelWidth = group.manual ? 29.0f : 16.0f;
            const auto label = Rectangle<float> ((minX + maxX) * 0.5f - labelWidth * 0.5f,
                                                  labelY, labelWidth, 15.0f);
            graphics.setColour (c::surface.withAlpha (0.94f));
            graphics.fillRoundedRectangle (label, 3.0f);
            graphics.setColour (c::text);
            if (group.forceBracket || ! beamed)
            {
                const float bracketY = label.getCentreY();
                const float left = minX - 5.0f, right = maxX + 5.0f;
                graphics.drawLine (left, bracketY, label.getX() - 2.0f, bracketY, 1.2f);
                graphics.drawLine (label.getRight() + 2.0f, bracketY, right, bracketY, 1.2f);
                const float hook = stemsUp ? 5.0f : -5.0f;
                graphics.drawLine (left, bracketY, left, bracketY + hook, 1.2f);
                graphics.drawLine (right, bracketY, right, bracketY + hook, 1.2f);
            }
            graphics.setFont (theme::type::mono (10.5f));
            graphics.drawText (labelText, label, Justification::centred);
        }
    }

    void ScoreEditor::drawSlurGroups (Graphics& graphics)
    {
        for (const auto& group : engravingSlurGroups)
        {
            if (group.members.size() < 2) continue;
            float minX = std::numeric_limits<float>::max();
            float maxX = -std::numeric_limits<float>::max();
            float minY = std::numeric_limits<float>::max();
            float maxY = -std::numeric_limits<float>::max();
            Rectangle<float> firstHead, lastHead;
            bool selected = false;
            double firstStart = std::numeric_limits<double>::max();
            double lastStart = -std::numeric_limits<double>::max();
            for (const auto member : group.members)
                if (member < engravingMarks.size())
                {
                    firstStart = std::min (firstStart,
                        engravingMarks[member].fragment.startQuarter);
                    lastStart = std::max (lastStart,
                        engravingMarks[member].fragment.startQuarter);
                }
            for (const auto member : group.members)
            {
                if (member >= engravingMarks.size()) continue;
                const auto& mark = engravingMarks[member];
                const auto head = noteHeadBoundsFor (mark);
                const auto prefer = [&] (Rectangle<float> current)
                {
                    return current.isEmpty() || (group.above
                        ? head.getCentreY() < current.getCentreY()
                        : head.getCentreY() > current.getCentreY());
                };
                if (std::abs (mark.fragment.startQuarter - firstStart) < 1.0e-7
                    && prefer (firstHead))
                    firstHead = head;
                if (std::abs (mark.fragment.startQuarter - lastStart) < 1.0e-7
                    && prefer (lastHead))
                    lastHead = head;
                minX = juce::jmin (minX, head.getCentreX());
                maxX = juce::jmax (maxX, head.getCentreX());
                minY = juce::jmin (minY, head.getY());
                maxY = juce::jmax (maxY, head.getBottom());
                selected = selected || selection.contains (mark.note);
            }
            if (maxX <= minX + 3.0f || firstHead.isEmpty() || lastHead.isEmpty()) continue;
            const float lane = (float) group.nestingLevel * 11.0f;
            const float startY = group.above ? firstHead.getY() - 4.0f
                                             : firstHead.getBottom() + 4.0f;
            const float endY = group.above ? lastHead.getY() - 4.0f
                                           : lastHead.getBottom() + 4.0f;
            const float controlY = group.above ? minY - 19.0f - lane
                                                : maxY + 19.0f + lane;
            Path slur;
            slur.startNewSubPath (firstHead.getCentreX() + 2.0f, startY);
            slur.cubicTo (minX + (maxX - minX) * 0.30f, controlY,
                          minX + (maxX - minX) * 0.70f, controlY,
                          lastHead.getCentreX() - 2.0f, endY);
            graphics.setColour ((selected ? c::accent2 : c::text).withAlpha (0.82f));
            graphics.strokePath (slur, PathStrokeType (1.65f,
                PathStrokeType::curved, PathStrokeType::rounded));
        }
    }

    void ScoreEditor::drawScoreTexts (Graphics& graphics)
    {
        struct Item
        {
            ValueTree note;
            String text;
            notation::Clef clef = notation::Clef::treble;
            notation::TextCandidate candidate;
            float width = 40.0f;
        };
        std::vector<Item> items;
        std::vector<notation::TextCandidate> candidates;
        const double visibleEnd = quarterForX ((float) getWidth());
        for (const auto note : notes())
        {
            const auto textValue = note.getProperty (ids::scoreText, "").toString().trim();
            if (textValue.isEmpty()) continue;
            const double start = (double) note.getProperty (ids::start, 0.0);
            const float width = juce::jlimit (30.0f, 220.0f,
                12.0f + (float) textValue.length() * 7.0f);
            const double end = start + (double) width / (double) pixelsPerQuarter;
            if (end < viewStartQuarter || start > visibleEnd) continue;
            const int pitch = (int) note.getProperty (ids::note, 60);
            const auto clef = clefForNote (note, pitch, start);
            const bool above = note.getProperty (
                ids::scoreTextPlacement, "below").toString() == "above";
            const notation::TextCandidate candidate { start, end,
                clef == notation::Clef::treble ? 0 : 1, above };
            const bool duplicate = std::any_of (items.begin(), items.end(), [&] (const Item& item)
            {
                return std::abs (item.candidate.startQuarter - start) < 1.0e-7
                    && item.candidate.staff == candidate.staff
                    && item.candidate.above == candidate.above
                    && item.text == textValue;
            });
            if (duplicate) continue; // collapse chord-wide copies of one marking
            items.push_back ({ note, textValue, clef, candidate, width });
            candidates.push_back (candidate);
        }
        const auto lanes = notation::assignTextCollisionLanes (candidates);
        const auto geom = geometry();
        for (size_t index = 0; index < items.size(); ++index)
        {
            const auto& item = items[index];
            const bool treble = item.clef == notation::Clef::treble;
            const float laneOffset = (float) lanes[index] * 16.0f;
            float y = 0.0f;
            if (item.candidate.above)
                y = (treble ? geom.trebleTop : geom.bassTop) - 21.0f - laneOffset;
            else
                y = (treble ? geom.trebleBottom + 32.0f : geom.bassBottom + 23.0f)
                    + laneOffset;
            const Rectangle<float> bounds (
                xForQuarter (item.candidate.startQuarter) + 7.0f,
                y, item.width, 15.0f);
            graphics.setColour (c::surface.withAlpha (0.88f));
            graphics.fillRoundedRectangle (bounds, 3.0f);
            graphics.setColour ((selection.contains (item.note) ? c::accent2 : c::text)
                .withAlpha (item.candidate.above ? 0.82f : 0.72f));
            graphics.setFont (theme::type::ui (10.5f, item.candidate.above));
            graphics.drawText (item.text, bounds.reduced (4.0f, 0.0f),
                               Justification::centredLeft, true);
        }
    }

    void ScoreEditor::drawDynamicChanges (Graphics& graphics)
    {
        const auto geom = geometry();
        std::array<const notation::DynamicChange*, 2> carried { nullptr, nullptr };
        const auto draw = [&] (const notation::DynamicChange& change, float x, bool courtesy)
        {
            const float y = change.staff == 0
                ? geom.trebleBottom + geom.lineSpacing * 1.25f
                : geom.bassBottom + 3.0f;
            const String label (notation::dynamicText (change.level));
            const float width = label.length() > 1 ? 24.0f : 18.0f;
            const Rectangle<float> bounds (x - width * 0.5f, y, width, 17.0f);
            graphics.setColour (c::surface.withAlpha (courtesy ? 0.78f : 0.94f));
            graphics.fillRoundedRectangle (bounds, 3.0f);
            graphics.setColour ((change.manual ? c::accent2 : c::text)
                .withAlpha (courtesy ? 0.58f : 0.86f));
            graphics.setFont (theme::type::ui (12.0f, true));
            graphics.drawText (label, bounds, Justification::centred);
        };

        for (const auto& change : engravingDynamicChanges)
        {
            if (change.startQuarter < viewStartQuarter - 1.0e-7)
            {
                carried[(size_t) juce::jlimit (0, 1, change.staff)] = &change;
                continue;
            }
            const float x = xForQuarter (change.startQuarter);
            if (x >= leftMargin - 8.0f && x <= (float) getWidth() + 8.0f)
                draw (change, x, false);
        }
        for (int staff = 0; staff < 2; ++staff)
            if (carried[(size_t) staff] != nullptr)
                draw (*carried[(size_t) staff], leftMargin + 7.0f, true);
    }

    void ScoreEditor::drawNote (Graphics& graphics, const ValueTree& note,
                                int sourceNoteIndex)
    {
        const int pitch = juce::jlimit (0, 127, (int) note.getProperty (ids::note, 60));
        const double start = (double) note.getProperty (ids::start, 0.0);
        const double length = (double) note.getProperty (ids::length, 1.0);
        const auto fragments = notation::decomposeRhythmMapped (
            start, length, sourceMeterMap());
        if (fragments.empty()) return;

        const auto key = keyAtQuarter (start);
        const auto spelled = notation::spellPitch (
            pitch, notation::keyPrefersFlats (key.root, key.mode));
        const auto clef = clefForNote (note, pitch, start);
        const float y = yForPitch (pitch, clef, start);
        const bool selected = selection.contains (note);
        const Colour ink = selected ? c::accent2 : c::text;
        const float startX = xForQuarter (start);
        const float endX = xForQuarter (start + length);

        // The quiet rail keeps the exact MIDI duration obvious and editable;
        // the glyphs above it are a display-only engraving decomposition.
        if (endX > startX + 9.0f)
        {
            graphics.setColour (ink.withAlpha (selected ? 0.46f : 0.16f));
            graphics.drawLine (startX + 6.0f, y, endX, y, selected ? 2.0f : 1.0f);
            graphics.fillEllipse (endX - 3.0f, y - 3.0f, 6.0f, 6.0f);
        }

        for (size_t index = 0; index < fragments.size(); ++index)
        {
            const auto& fragment = fragments[index];
            const float x = xForQuarter (fragment.startQuarter);
            const auto* mark = engravingMarkFor (sourceNoteIndex, fragment.startQuarter);
            const float offset = mark != nullptr
                ? voiceOffsetX (mark->voice, mark->voiceCount) + mark->collisionOffsetX
                : 0.0f;
            const float displayX = x + offset;
            if (displayX >= leftMargin - 28.0f && displayX <= (float) getWidth() + 28.0f)
            {
                const auto& written = mark != nullptr ? mark->writtenDuration : fragment.duration;
                const bool beamed = mark != nullptr && mark->beamed;
                const bool stemUp = beamed ? mark->beamStemsUp
                    : mark != nullptr && mark->voiceCount > 1 ? mark->voice % 2 == 0
                    : notation::staffStep (spelled, clef) < 4;
                drawRhythmicNoteGlyph (graphics, note, fragment, selected, index == 0,
                                       written, ! beamed, stemUp, offset,
                                       mark != nullptr ? mark->clef : clef,
                                       mark != nullptr ? mark->accidentalOffsetX : 0.0f);
            }

            if (fragment.tiedToNext && index + 1 < fragments.size())
            {
                const float nextX = xForQuarter (fragments[index + 1].startQuarter);
                const auto* nextMark = engravingMarkFor (
                    sourceNoteIndex, fragments[index + 1].startQuarter);
                const float nextOffset = nextMark != nullptr
                    ? voiceOffsetX (nextMark->voice, nextMark->voiceCount)
                        + nextMark->collisionOffsetX
                    : offset;
                if (nextX >= leftMargin - 24.0f && x <= (float) getWidth() + 24.0f)
                    drawTie (graphics, displayX + 5.0f, nextX + nextOffset - 5.0f,
                             y + (notation::staffStep (spelled, clef) < 4 ? 5.5f : -5.5f),
                             ink, notation::staffStep (spelled, clef) >= 4);
            }
        }

        if (selected)
        {
            graphics.setColour (c::accent.withAlpha (0.75f));
            graphics.drawRoundedRectangle (noteHitBounds (note).expanded (1.0f), 4.0f, 1.2f);
        }
    }

    void ScoreEditor::paint (Graphics& graphics)
    {
        graphics.fillAll (c::surface);
        const auto geom = geometry();

        graphics.setColour (c::surface2);
        graphics.fillRect (0.0f, 0.0f, (float) getWidth(), rulerHeight);
        graphics.setColour (c::line);
        graphics.drawHorizontalLine ((int) rulerHeight - 1, 0.0f, (float) getWidth());
        graphics.fillRect (0.0f, rulerHeight, leftMargin - 12.0f,
                           (float) getHeight() - rulerHeight);

        const auto meterMap = sourceMeterMap();
        const auto keyMap = sourceKeyMap();
        const auto signature = meterMap.atQuarter (viewStartQuarter);
        const double visibleEnd = quarterForX ((float) getWidth());
        for (size_t segmentIndex = 0; segmentIndex < meterMap.points.size(); ++segmentIndex)
        {
            const auto& point = meterMap.points[segmentIndex];
            const double segmentEnd = segmentIndex + 1 < meterMap.points.size()
                ? meterMap.points[segmentIndex + 1].quarter : visibleEnd + 2.0;
            if (segmentEnd < viewStartQuarter - 1.0e-8 || point.quarter > visibleEnd + 1.0)
                continue;
            const double beatStep = 4.0 / (double) point.signature.den;
            const double barStep = beatStep * (double) point.signature.num;
            double beat = point.quarter + std::floor (
                (viewStartQuarter - point.quarter) / beatStep + 1.0e-9) * beatStep;
            beat = juce::jmax (point.quarter, beat);
            for (; beat <= std::min (segmentEnd, visibleEnd + beatStep) + 1.0e-8;
                 beat += beatStep)
            {
                const float x = xForQuarter (beat);
                const double bars = (beat - point.quarter) / barStep;
                const bool bar = std::abs (bars - std::round (bars)) < 1.0e-6;
                graphics.setColour ((bar ? c::text : c::line)
                    .withAlpha (bar ? 0.34f : 0.20f));
                graphics.drawVerticalLine (roundToInt (x), geom.trebleTop, geom.bassBottom);
                if (bar)
                {
                    graphics.setColour (c::dim);
                    graphics.setFont (theme::type::mono (10.0f));
                    const auto position = meterMap.toBarBeatAtQuarter (beat + 1.0e-8);
                    graphics.drawText (String (position.bar), roundToInt (x + 4.0f), 3,
                                       40, 14, Justification::centredLeft);
                }
            }
        }

        if (loopOn)
        {
            const float left = juce::jmax (leftMargin, xForQuarter (loopStartQuarter));
            const float right = xForQuarter (loopEndQuarter);
            if (right > left)
            {
                graphics.setColour (c::accent.withAlpha (0.08f));
                graphics.fillRect (Rectangle<float> (left, rulerHeight,
                    right - left, (float) getHeight() - rulerHeight));
            }
        }

        drawStaff (graphics, notation::Clef::treble, geom.trebleTop, geom.trebleBottom);
        drawStaff (graphics, notation::Clef::bass, geom.bassTop, geom.bassBottom);
        graphics.setColour (c::text.withAlpha (0.6f));
        graphics.drawVerticalLine (roundToInt (leftMargin - 8.0f),
                                   geom.trebleTop, geom.bassBottom);

        graphics.setFont (theme::type::ui (15.0f, true));
        graphics.setColour (c::text);
        graphics.drawText (String (signature.num) + "\n" + String (signature.den),
                           7, roundToInt ((geom.trebleTop + geom.trebleBottom) * 0.5f - 18.0f),
                           22, 36, Justification::centred);
        graphics.drawText (String (signature.num) + "\n" + String (signature.den),
                           7, roundToInt ((geom.bassTop + geom.bassBottom) * 0.5f - 18.0f),
                           22, 36, Justification::centred);

        graphics.setFont (theme::type::ui (11.0f));
        graphics.setColour (c::dim);
        graphics.drawText (keyDescription (keyMap.atQuarter (viewStartQuarter)),
                           30, 3, 120, 22,
                           Justification::centredLeft);

        // Meter and key events are arrangement data, translated into the MIDI
        // source domain of this clip. Their ruler badges make changes visible
        // without modifying the underlying performance.
        for (const auto& point : meterMap.points)
            if (point.quarter > viewStartQuarter + 1.0e-7
                && point.quarter <= visibleEnd + 1.0e-7)
            {
                const float x = xForQuarter (point.quarter);
                graphics.setColour (c::accent.withAlpha (0.7f));
                graphics.drawVerticalLine (roundToInt (x), rulerHeight, geom.bassBottom);
                graphics.setFont (theme::type::mono (9.5f));
                graphics.drawText (String (point.signature.num) + "/"
                    + String (point.signature.den), roundToInt (x + 4.0f), 17,
                    40, 13, Justification::centredLeft);
            }
        for (const auto& point : keyMap.points)
            if (point.quarter > viewStartQuarter + 1.0e-7
                && point.quarter <= visibleEnd + 1.0e-7)
            {
                const float x = xForQuarter (point.quarter);
                graphics.setColour (c::accent2.withAlpha (0.72f));
                graphics.drawVerticalLine (roundToInt (x), rulerHeight, geom.bassBottom);
                graphics.setFont (theme::type::ui (9.5f, true));
                graphics.drawText (keyDescription (point.signature),
                    roundToInt (x + 4.0f), 3, 92, 13, Justification::centredLeft);
            }

        rebuildEngravingMarks (visibleEnd, meterMap);
        if (midiSource.isValid())
        {
            std::array<std::vector<std::vector<notation::TimeSpan>>, 2> sounding;
            for (int staff = 0; staff < 2; ++staff)
                sounding[(size_t) staff].resize ((size_t) juce::jmax (
                    1, engravingStaffVoiceCounts[(size_t) staff]));
            const auto sourceNotesForRests = notes();
            for (int noteIndex = 0; noteIndex < sourceNotesForRests.getNumChildren(); ++noteIndex)
            {
                const auto note = sourceNotesForRests.getChild (noteIndex);
                const int pitch = juce::jlimit (0, 127,
                    (int) note.getProperty (ids::note, 60));
                const double start = (double) note.getProperty (ids::start, 0.0);
                const auto key = keyMap.atQuarter (start);
                const auto naturalClef = notation::spellPitch (
                    pitch, notation::keyPrefersFlats (key.root, key.mode)).clef;
                const auto clef = note.hasProperty (ids::scoreStaff)
                    ? ((int) note.getProperty (ids::scoreStaff, 0) == 1
                        ? notation::Clef::bass : notation::Clef::treble)
                    : naturalClef;
                const int staff = clef == notation::Clef::treble ? 0 : 1;
                const int voice = (size_t) noteIndex < engravingSourceVoices.size()
                    ? engravingSourceVoices[(size_t) noteIndex] : 0;
                sounding[(size_t) staff][(size_t) juce::jlimit (
                    0, (int) sounding[(size_t) staff].size() - 1, voice)].push_back ({
                        start,
                        (double) note.getProperty (ids::length, 1.0) });
            }
            const double restStart = juce::jmax (0.0,
                meterMap.barStartAtOrBefore (viewStartQuarter));
            const double restEnd = juce::jmax (
                meterMap.nextBarAtOrAfter (restStart + 1.0e-8),
                meterMap.nextBarAtOrAfter (visibleEnd + 1.0e-8));
            for (int staff = 0; staff < 2; ++staff)
            {
                const int voiceCount = (int) sounding[(size_t) staff].size();
                for (int voice = 0; voice < voiceCount; ++voice)
                {
                    double voiceRestStart = restStart, voiceRestEnd = restEnd;
                    const auto& spans = sounding[(size_t) staff][(size_t) voice];
                    if (voiceCount > 1 && spans.empty()) continue;
                    if (voiceCount > 1 && ! spans.empty())
                    {
                        double firstSound = spans.front().startQuarter;
                        double lastSound = spans.front().startQuarter
                                         + spans.front().lengthQuarters;
                        for (const auto& span : spans)
                        {
                            firstSound = juce::jmin (firstSound, span.startQuarter);
                            lastSound = juce::jmax (lastSound,
                                span.startQuarter + span.lengthQuarters);
                        }
                        voiceRestStart = juce::jmax (restStart,
                            meterMap.barStartAtOrBefore (firstSound));
                        voiceRestEnd = juce::jmin (restEnd,
                            meterMap.nextBarAtOrAfter (lastSound - 1.0e-8));
                    }
                    for (const auto& rest : notation::deriveRestFragmentsMapped (
                             spans, voiceRestStart, voiceRestEnd, meterMap, 1024))
                        if (xForQuarter (rest.startQuarter) >= leftMargin - 18.0f
                            && xForQuarter (rest.startQuarter) <= (float) getWidth() + 18.0f)
                            drawRest (graphics, rest,
                                staff == 0 ? notation::Clef::treble : notation::Clef::bass,
                                voice, voiceCount);
                }
            }
        }

        const auto sourceNotes = notes();
        for (int noteIndex = 0; noteIndex < sourceNotes.getNumChildren(); ++noteIndex)
        {
            const auto note = sourceNotes.getChild (noteIndex);
            if (noteHitBounds (note).getRight() >= leftMargin
                && noteHitBounds (note).getX() <= (float) getWidth())
                drawNote (graphics, note, noteIndex);
        }
        drawBeamGroups (graphics);
        drawSlurGroups (graphics);
        drawTupletGroups (graphics);
        drawDynamicChanges (graphics);
        drawScoreTexts (graphics);

        if (playheadQuarter >= 0.0)
        {
            const float px = xForQuarter (playheadQuarter);
            if (px >= leftMargin && px <= (float) getWidth())
                theme::chrome::playhead (graphics, px,
                                         rulerHeight, (float) getHeight());
        }

        if (! midiSource.isValid())
        {
            graphics.setColour (c::dim);
            graphics.setFont (theme::type::ui (14.0f));
            graphics.drawText ("Open a MIDI clip to edit notation", getLocalBounds(),
                               Justification::centred);
        }
    }

    void ScoreEditor::mouseDown (const MouseEvent& event)
    {
        grabKeyboardFocus();
        drag = Drag::none;
        if (! midiSource.isValid() || event.position.x < leftMargin
            || event.position.y < rulerHeight)
            return;

        auto hit = noteAt (event.position);
        if (event.mods.isPopupMenu() || tool == Tool::eraser)
        {
            if (hit.isValid())
            {
                model.undo.beginNewTransaction ("Delete score note");
                selection.removeFirstMatchingValue (hit);
                model.removeNote (hit);
                updateAccessibleDescription();
            }
            return;
        }

        if (hit.isValid())
        {
            if (event.mods.isCommandDown())
            {
                if (selection.contains (hit)) selection.removeFirstMatchingValue (hit);
                else                          selection.add (hit);
                updateAccessibleDescription();
                repaint();
                return;
            }
            if (! selection.contains (hit))
            {
                if (! event.mods.isShiftDown()) selection.clear();
                selection.add (hit);
            }
            dragNote = hit;
            dragAnchor = event.position;
            dragAnchorQuarter = quarterForX (event.position.x);
            dragAnchorPitch = pitchForY (event.position.y);
            dragOrigLength = (double) hit.getProperty (ids::length, 1.0);
            dragOrigins.clear();
            for (const auto& selected : selection)
                dragOrigins.push_back ({ selected,
                    (double) selected.getProperty (ids::start, 0.0),
                    (int) selected.getProperty (ids::note, 60) });
            if (onDurationHandle (hit, event.position))
            {
                model.undo.beginNewTransaction ("Resize score note");
                drag = Drag::resize;
            }
            else
            {
                model.undo.beginNewTransaction ("Move score notes");
                drag = Drag::move;
            }
            if (onPreviewNote) onPreviewNote ((int) hit[ids::note], 0.8f);
            updateAccessibleDescription();
            repaint();
            return;
        }

        if (tool == Tool::select)
        {
            selection.clear();
            updateAccessibleDescription();
            repaint();
            return;
        }

        model.undo.beginNewTransaction ("Draw score note");
        const double start = snapped (quarterForX (event.position.x), true);
        const int pitch = pitchForY (event.position.y);
        dragNote = model.addNoteBeats (midiSource, pitch, start, gridStep(), 0.8f);
        selection.clear();
        selection.add (dragNote);
        dragAnchor = event.position;
        dragOrigLength = gridStep();
        drag = Drag::resize;
        if (onPreviewNote) onPreviewNote (pitch, 0.8f);
        updateAccessibleDescription();
        repaint();
    }

    void ScoreEditor::mouseDrag (const MouseEvent& event)
    {
        if (drag == Drag::move && dragNote.isValid())
        {
            const double pointerQuarter = quarterForX (event.position.x);
            const double deltaQuarter = snapped (pointerQuarter) - snapped (dragAnchorQuarter);
            const int deltaPitch = pitchForY (event.position.y) - dragAnchorPitch;
            double earliest = std::numeric_limits<double>::max();
            for (const auto& origin : dragOrigins) earliest = juce::jmin (earliest, origin.start);
            const double safeDelta = juce::jmax (-earliest, deltaQuarter);
            for (const auto& origin : dragOrigins)
                model.moveNoteBeats (origin.note, origin.pitch + deltaPitch,
                                     origin.start + safeDelta);
        }
        else if (drag == Drag::resize && dragNote.isValid())
        {
            const double start = (double) dragNote.getProperty (ids::start, 0.0);
            const double length = juce::jmax (gridStep(), snapped (quarterForX (event.position.x)) - start);
            model.resizeNoteBeats (dragNote, length);
        }
        repaint();
    }

    void ScoreEditor::mouseUp (const MouseEvent&)
    {
        drag = Drag::none;
        dragNote = {};
    }

    void ScoreEditor::mouseDoubleClick (const MouseEvent& event)
    {
        if (auto hit = noteAt (event.position); hit.isValid())
        {
            model.undo.beginNewTransaction ("Delete score note");
            selection.removeFirstMatchingValue (hit);
            model.removeNote (hit);
            updateAccessibleDescription();
        }
    }

    void ScoreEditor::mouseWheelMove (const MouseEvent& event,
                                      const MouseWheelDetails& wheel)
    {
        if (event.mods.isCommandDown())
        {
            const double anchor = quarterForX (event.position.x);
            pixelsPerQuarter = juce::jlimit (42.0f, 240.0f,
                pixelsPerQuarter * (wheel.deltaY > 0.0f ? 1.16f : 1.0f / 1.16f));
            viewStartQuarter = juce::jmax (0.0, anchor
                - ((double) event.position.x - leftMargin) / pixelsPerQuarter);
        }
        else
            viewStartQuarter = juce::jlimit (0.0, contentEndQuarter(),
                viewStartQuarter - (double) (wheel.deltaX != 0.0f ? wheel.deltaX : wheel.deltaY) * 2.0);
        repaint();
    }

    void ScoreEditor::zoomIn() { pixelsPerQuarter = juce::jmin (240.0f, pixelsPerQuarter * 1.25f); repaint(); }
    void ScoreEditor::zoomOut() { pixelsPerQuarter = juce::jmax (42.0f, pixelsPerQuarter / 1.25f); repaint(); }
    void ScoreEditor::zoomReset() { pixelsPerQuarter = 92.0f; viewStartQuarter = 0.0; repaint(); }

    void ScoreEditor::setPlayheadSeconds (double songSeconds)
    {
        if (! clip.isValid() || songSeconds < 0.0)
            playheadQuarter = -1.0;
        else
            playheadQuarter = music::TempoMap (model.getBpm()).toQuarters (
                model.songSecondsToMidiSourceSeconds (clip, songSeconds));
        repaint();
    }

    void ScoreEditor::setLoopRegion (bool on, double startSeconds, double endSeconds)
    {
        loopOn = on && clip.isValid();
        if (loopOn)
        {
            const music::TempoMap sourceScale (model.getBpm());
            loopStartQuarter = sourceScale.toQuarters (
                model.songSecondsToMidiSourceSeconds (clip, startSeconds));
            loopEndQuarter = sourceScale.toQuarters (
                model.songSecondsToMidiSourceSeconds (clip, endSeconds));
        }
        repaint();
    }

    void ScoreEditor::selectAll()
    {
        selection.clear();
        for (const auto note : notes()) selection.add (note);
        updateAccessibleDescription();
        repaint();
    }

    void ScoreEditor::deleteSelection()
    {
        if (selection.isEmpty()) return;
        model.undo.beginNewTransaction ("Delete score notes");
        auto removing = selection;
        selection.clear();
        for (auto note : removing) if (note.isValid()) model.removeNote (note);
        updateAccessibleDescription();
    }

    void ScoreEditor::duplicateSelection()
    {
        if (selection.isEmpty()) return;
        model.undo.beginNewTransaction ("Duplicate score notes");
        Array<ValueTree> copies;
        std::vector<std::pair<int, int>> beamGroups;
        std::vector<std::pair<int, int>> tupletGroups;
        std::vector<std::pair<int, int>> slurGroups;
        for (const auto& note : selection)
        {
            auto copy = model.duplicateNoteBeats (midiSource, note,
                (double) note.getProperty (ids::start, 0.0) + gridStep());
            const int oldGroup = (int) note.getProperty (ids::scoreBeamGroup, 0);
            if (oldGroup > 0)
            {
                auto mapped = std::find_if (beamGroups.begin(), beamGroups.end(),
                    [oldGroup] (const auto& pair) { return pair.first == oldGroup; });
                if (mapped == beamGroups.end())
                {
                    beamGroups.push_back ({ oldGroup,
                        Random::getSystemRandom().nextInt (0x7ffffffe) + 1 });
                    mapped = std::prev (beamGroups.end());
                }
                copy.setProperty (ids::scoreBeamGroup, mapped->second, &model.undo);
            }
            remapCopiedTuplets (copy, tupletGroups, model.undo);
            remapCopiedSlurs (copy, slurGroups, model.undo);
            copies.add (copy);
        }
        selection = copies;
        updateAccessibleDescription();
    }

    void ScoreEditor::nudgeSelection (int timeSteps, int semitones)
    {
        if (selection.isEmpty()) return;
        model.undo.beginNewTransaction ("Nudge score notes");
        double earliest = std::numeric_limits<double>::max();
        for (const auto& note : selection)
            earliest = juce::jmin (earliest, (double) note.getProperty (ids::start, 0.0));
        const double delta = juce::jmax (-earliest, timeSteps * gridStep());
        for (auto note : selection)
            model.moveNoteBeats (note, (int) note.getProperty (ids::note, 60) + semitones,
                (double) note.getProperty (ids::start, 0.0) + delta);
    }

    void ScoreEditor::transposeSelection (int semitones) { nudgeSelection (0, semitones); }

    void ScoreEditor::selectAdjacentNote (int direction)
    {
        Array<ValueTree> ordered;
        for (const auto note : notes()) ordered.add (note);
        std::sort (ordered.begin(), ordered.end(), [] (const ValueTree& a, const ValueTree& b)
        {
            const double sa = (double) a.getProperty (ids::start, 0.0);
            const double sb = (double) b.getProperty (ids::start, 0.0);
            return juce::approximatelyEqual (sa, sb) ? (int) a[ids::note] < (int) b[ids::note]
                                                     : sa < sb;
        });
        if (ordered.isEmpty()) return;
        int index = selection.size() == 1 ? ordered.indexOf (selection.getFirst()) : -1;
        index = index < 0 ? (direction >= 0 ? 0 : ordered.size() - 1)
                          : juce::jlimit (0, ordered.size() - 1, index + direction);
        selection.clear();
        selection.add (ordered[index]);
        const double start = (double) ordered[index].getProperty (ids::start, 0.0);
        const double visible = juce::jmax (1.0, ((double) getWidth() - leftMargin) / pixelsPerQuarter);
        if (start < viewStartQuarter) viewStartQuarter = start;
        if (start > viewStartQuarter + visible) viewStartQuarter = juce::jmax (0.0, start - visible * 0.5);
        if (onPreviewNote) onPreviewNote ((int) ordered[index][ids::note], 0.8f);
        updateAccessibleDescription();
        repaint();
    }

    void ScoreEditor::quantizeSelection()
    {
        Array<ValueTree> targets = selection;
        if (targets.isEmpty()) for (const auto note : notes()) targets.add (note);
        if (targets.isEmpty()) return;
        model.undo.beginNewTransaction ("Quantize score notes");
        for (auto note : targets)
            model.moveNoteBeats (note, (int) note[ids::note],
                notation::snappedQuarter ((double) note.getProperty (ids::start, 0.0), gridDivisor));
    }

    void ScoreEditor::splitAtPlayhead()
    {
        if (playheadQuarter < 0.0) return;
        Array<ValueTree> targets = selection;
        if (targets.isEmpty()) for (const auto note : notes()) targets.add (note);
        model.undo.beginNewTransaction ("Split score notes");
        const double atSeconds = music::TempoMap (model.getBpm()).toSeconds (playheadQuarter);
        for (auto note : targets)
            if (note.isValid()) model.splitNote (note, atSeconds);
    }

    void ScoreEditor::copySelection()
    {
        clipboard.clear();
        for (const auto& note : selection)
            clipboard.push_back ({ (int) note.getProperty (ids::note, 60),
                (double) note.getProperty (ids::start, 0.0),
                (double) note.getProperty (ids::length, 1.0),
                (float) note.getProperty (ids::velocity, 0.8f),
                ProjectModel::getNoteChannel (note), note.createCopy() });
    }

    void ScoreEditor::cutSelection() { copySelection(); deleteSelection(); }
    void ScoreEditor::pasteClipboard() { paste (false); }
    void ScoreEditor::pasteClipboardInPlace() { paste (true); }

    void ScoreEditor::paste (bool inPlace)
    {
        if (clipboard.empty() || ! midiSource.isValid()) return;
        double base = clipboard.front().start;
        for (const auto& note : clipboard) base = juce::jmin (base, note.start);
        const double anchor = inPlace ? base : (playheadQuarter >= 0.0 ? snapped (playheadQuarter)
                                                                       : snapped (viewStartQuarter));
        model.undo.beginNewTransaction ("Paste score notes");
        selection.clear();
        std::vector<std::pair<int, int>> beamGroups;
        std::vector<std::pair<int, int>> tupletGroups;
        std::vector<std::pair<int, int>> slurGroups;
        for (const auto& item : clipboard)
        {
            const double start = juce::jmax (0.0, anchor + item.start - base);
            auto note = item.templateNote.isValid()
                ? model.duplicateNoteBeats (midiSource, item.templateNote, start)
                : model.addNoteBeats (midiSource, item.pitch, start,
                                      item.length, item.velocity);
            if (! item.templateNote.isValid()) model.setNoteChannel (note, item.channel);
            const int oldGroup = item.templateNote.isValid()
                ? (int) item.templateNote.getProperty (ids::scoreBeamGroup, 0) : 0;
            if (oldGroup > 0)
            {
                auto mapped = std::find_if (beamGroups.begin(), beamGroups.end(),
                    [oldGroup] (const auto& pair) { return pair.first == oldGroup; });
                if (mapped == beamGroups.end())
                {
                    beamGroups.push_back ({ oldGroup,
                        Random::getSystemRandom().nextInt (0x7ffffffe) + 1 });
                    mapped = std::prev (beamGroups.end());
                }
                note.setProperty (ids::scoreBeamGroup, mapped->second, &model.undo);
            }
            remapCopiedTuplets (note, tupletGroups, model.undo);
            remapCopiedSlurs (note, slurGroups, model.undo);
            selection.add (note);
        }
        updateAccessibleDescription();
    }

    bool ScoreEditor::keyPressed (const KeyPress& key)
    {
        if (key == KeyPress::deleteKey || key == KeyPress::backspaceKey)
        { deleteSelection(); return true; }
        if (key == KeyPress ('a', ModifierKeys::commandModifier, 0))
        { selectAll(); return true; }
        if (key == KeyPress::leftKey)  { nudgeSelection (-1, 0); return true; }
        if (key == KeyPress::rightKey) { nudgeSelection (1, 0); return true; }
        if (key == KeyPress::upKey)    { nudgeSelection (0, 1); return true; }
        if (key == KeyPress::downKey)  { nudgeSelection (0, -1); return true; }
        return false;
    }

    void ScoreEditor::valueTreeChildRemoved (ValueTree&, ValueTree& child, int)
    {
        if ((clip.isValid() && (child == clip || ! clip.isAChildOf (model.state)))
            || (midiSource.isValid() && (child == midiSource || ! midiSource.isAChildOf (model.state))))
        {
            setClip ({});
            return;
        }
        voiceAssignmentDirty = true;
        for (int i = selection.size(); --i >= 0;)
            if (selection.getReference (i) == child
                || selection.getReference (i).isAChildOf (child))
                selection.remove (i);
        if (dragNote.isValid()
            && (dragNote == child || dragNote.isAChildOf (child)))
        {
            drag = Drag::none;
            dragNote = {};
            dragOrigins.clear();
        }
        updateAccessibleDescription();
        repaint();
    }

    void ScoreEditor::updateAccessibleDescription()
    {
        String description = "Grand-staff notation for the open MIDI clip. Time runs left to right. "
            "Independent voices, rests, tied continuations, beams, and common tuplets are derived "
            "without changing MIDI. ";
        if (selection.isEmpty())
            description += String (notes().getNumChildren()) + " notes; none selected.";
        else if (selection.size() == 1)
        {
            const auto note = selection.getFirst();
            description += MidiMessage::getMidiNoteName ((int) note.getProperty (ids::note, 60),
                true, true, 3) + " selected at quarter "
                + String ((double) note.getProperty (ids::start, 0.0), 2) + ".";
            if (note.hasProperty (ids::scoreVoice))
                description += " Manual score voice "
                    + String (juce::jlimit (0, 3,
                        (int) note.getProperty (ids::scoreVoice)) + 1) + ".";
            if (note.hasProperty (ids::scoreStaff))
                description += " Assigned to the "
                    + String ((int) note.getProperty (ids::scoreStaff, 0) == 1
                        ? "bass" : "treble") + " staff.";
            if ((int) note.getProperty (ids::scoreBeamGroup, 0) > 0)
                description += " Manual beam group.";
            const auto tuplets = notation::parseTupletMemberships (
                note.getProperty (ids::scoreTuplets, "").toString().toStdString());
            if (! tuplets.empty())
                description += " Member of " + String ((int) tuplets.size())
                    + " explicit tuplet " + (tuplets.size() == 1 ? "group." : "groups.");
            const auto slurs = notation::parsePositiveGroupIds (
                note.getProperty (ids::scoreSlurs, "").toString().toStdString());
            if (! slurs.empty())
                description += " Member of " + String ((int) slurs.size())
                    + " slur " + (slurs.size() == 1 ? "group." : "groups.");
            const auto scoreText = note.getProperty (ids::scoreText, "").toString();
            if (scoreText.isNotEmpty())
                description += " Score text: " + scoreText + ".";
            const auto articulation = note.getProperty (
                ids::scoreArticulation, "").toString();
            if (articulation.isNotEmpty())
                description += " " + articulation + " articulation.";
            const auto manualDynamic = note.getProperty (ids::scoreDynamic, "").toString();
            const auto dynamic = manualDynamic.isNotEmpty() ? manualDynamic
                : String (notation::dynamicText (notation::dynamicForVelocity (
                    (float) note.getProperty (ids::velocity, 0.8f))));
            description += " Dynamic " + dynamic
                + (manualDynamic.isNotEmpty() ? " override." : " from velocity.");
        }
        else
            description += String (selection.size()) + " notes selected.";
        setDescription (description);
    }

    std::unique_ptr<AccessibilityHandler> ScoreEditor::createAccessibilityHandler()
    {
        updateAccessibleDescription();
        return std::make_unique<AccessibilityHandler> (*this, AccessibilityRole::group);
    }
}
