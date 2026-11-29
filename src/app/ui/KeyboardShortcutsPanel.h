#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>
#include "theme/Tokens.h"

namespace dishsoap
{
    // A keyboard-shortcut cheat-sheet: the real bindings (from
    // MainComponent::keyPressed, the launcher, and musical typing), grouped and
    // scrollable. Shown as a floating window; opened by the '?' key or the
    // transport's help button. The modifier label follows the platform
    // (Cmd on macOS, Ctrl elsewhere).
    class KeyboardShortcutsPanel : public juce::Component
    {
    public:
        KeyboardShortcutsPanel()
        {
            addAndMakeVisible (view);
            view.setViewedComponent (&content, false);
            view.setScrollBarsShown (true, false);
            setSize (560, 560);
        }

        void resized() override
        {
            view.setBounds (getLocalBounds());
            content.setSize (view.getMaximumVisibleWidth(), content.preferredHeight());
        }

    private:
       #if JUCE_MAC
        static constexpr const char* kCmd = "Cmd";
       #else
        static constexpr const char* kCmd = "Ctrl";
       #endif

        struct Entry { juce::String keys, desc; bool header = false; };

        static std::vector<Entry> makeEntries()
        {
            const juce::String cmd = kCmd;
            // "Option" is what the key is CALLED on a Mac keyboard; printing
            // "Alt" there would send people looking for a key they do not have.
           #if JUCE_MAC
            const juce::String alt = "Option";
           #else
            const juce::String alt = "Alt";
           #endif
            std::vector<Entry> e;
            auto head = [&] (const char* t)          { e.push_back ({ {}, t, true }); };
            auto row  = [&] (juce::String k, const char* d) { e.push_back ({ std::move (k), d, false }); };

            head ("Transport");
            row ("Space",  "Play / Stop");
            row ("R",      "Record");
            row ("Shift+R", "Capture MIDI you just played (last 60 s)");
            row ("L",      "Loop on / off");
            row ("Shift+T", "Tap the project tempo");
            row ("Home",   "Move playhead to start");
            row ("M",      "Drop a marker at the playhead");

            head ("Edit");
            row (cmd + "+Z",       "Undo");
            row (cmd + "+Shift+Z", "Redo");
            row (cmd + "+S",       "Save project");
            row (cmd + "+Shift+S", "Save project as...");
            row (cmd + "+,",       "Settings");
            row (cmd + "+C",       "Copy (clips, or notes in the MIDI editor)");
            row (cmd + "+X",       "Cut");
            row (cmd + "+V",       "Paste at the playhead");
            row (cmd + "+D",       "Duplicate selection");
            row (cmd + "+E",       "Split clip / notes at the playhead");
            row ("Delete",         "Delete selection");
            row ("Left / Right",   "Nudge the selected clip");
            row (alt + "+Left / Right", "Select the previous / next clip (or note, in the MIDI editor)");
            row (alt + "+Up / Down",    "Select the track above / below");

            head ("Arrangement tools");
            row ("1", "Select - the normal timeline (drag, trim, fade, marquee)");
            row ("2", "Cut - click a clip to split it at the pointer");
            row ("3", "Pen - click an empty MIDI lane to draw a clip");
            row ("4", "Erase - click a clip to delete it");
            row ("5", "Mute - click a clip to mute or unmute it");
            row ("Drag clip gain line", "Adjust audio clip gain (-24 to +12 dB)");
            row ("Shift+drag gain line", "Fine gain adjustment (0.1 dB per pixel)");
            row ("Double-click gain line", "Reset clip gain to unity");
            row (juce::String::fromUTF8 ("Audio clip · Clip envelopes"), "Edit local gain/pan curves; double-click adds or removes points");
            row ("Right-click envelope point", "Delete it or set straight, ease-in, or ease-out shape");
            row ("Automation lane menu", "Simplify ordinary points with light, medium, or strong tolerance");
            row (juce::String::fromUTF8 ("Audio clip · Slice menu"), "Chop into samples, split in place, distribute to tracks, feed Sampler, or save a groove");
            row (juce::String::fromUTF8 ("Chop to samples · waveform"), "Click a slice to hear it, double-click to add a cut, drag a cut to move it, right-click a cut to remove it");
            row (juce::String::fromUTF8 ("Chop to samples · keys"), "Left/Right select, Space plays, S splits, Delete joins, Ctrl+Left/Right nudges (Shift: finer)");
            row (juce::String::fromUTF8 ("Chop to samples · zoom"), "Ctrl+wheel or + and - zoom, the wheel scrolls, 0 shows all, Z fits the selected slice");
            row (juce::String::fromUTF8 ("Clip Editor · Process"), "Render the selected waveform region in place (clip processing only)");
            row ("Sampler / Drum waveform A-D-S", "Drag envelope nodes directly; knobs remain the keyboard-accessible controls");
            row (juce::String::fromUTF8 ("Sampler · Granular + Advanced"), "Shape freeze/scan clouds; the waveform shows position, spray, and grain width");

            head ("View");
            row (cmd + "+=",  "Zoom in");
            row (cmd + "+-",  "Zoom out");
            row (cmd + "+0",  "Zoom to fit");
            row (cmd + "+Shift+D", "Distraction-free (hide the panels)");
            row (cmd + "+Shift+F", "Zoom to the selection (or the loop region)");
            row (cmd + "+K",       "Command palette (type to run any command)");
            row (cmd + "+Ctrl+F",  "Full screen");
            row (cmd + "+Shift+=", "Taller tracks / taller MIDI rows");
            row (cmd + "+Shift+-", "Shorter tracks / shorter MIDI rows");
            row (cmd + "+Shift+0", "Reset track height zoom");
            row ("Drag header edge", "Resize one track (double-click resets)");
            row ("Right-click ruler",  "Bars+beats or minutes+seconds; markers");
            row ("Drag ruler",          "Set the purple transport loop region");
            row ("Shift+drag ruler",    "Set the independent cyan time selection");
            row (cmd + "+drag ruler",  "Scrub the playhead");
            row ("Transient magnets",   "Right-click ruler; detected audio hits become snap targets");
            row ("Double-click CHORDS lane", "Add a project harmony region; drag its body or edges to edit");
            row ("Alt while dragging", "Temporarily bypass grid, edge, transient and zero-cross snap");
            row ("Shift+drag clip",     "Slip content inside stationary clip bounds");
            row ("Shift+drag shared edge", "Roll the boundary between neighboring clips");

            head ("Tracks");
            row ("Double-click name", "Rename the track");
            row ("Drag header",       "Reorder tracks");
            row ("S",                 "Solo the selected track");
            row ("Shift+M",           "Mute the selected track");

            head ("MIDI note editor (Piano or Score open)");
            row ("Left / Right",       "Nudge notes in time");
            row ("Up / Down",          "Nudge notes by a semitone");
            row (cmd + "+Up / Down",   "Transpose an octave");
            row (cmd + "+A",           "Select all notes");
            row (cmd + "+C / X / V",   "Copy / Cut / Paste notes");
            row (cmd + "+Shift+V",     "Paste notes in place");
            row ("Shift+click",        "Add a note to the selection");
            row ("Alt+drag a note",    "Drag a copy, leave the original");
            row ("Open selected MIDI clips", "Edit their colour-coded notes together; View toggles Multi");
            row ("Right-click Quantize", "Project grooves, logical transform, chord conform, and quantize feel");
            row ("Chord menu",           "Insert project harmony, detect selected notes, or conform pitches");
            row ("Step + play notes",  "Step record (arrows move the cursor)");
            row ("Drum: Groove/Euclid/Fill", "Generate full-kit rhythms in the drum editor");

            head ("Clip launcher (Dumpster focused)");
            row ("Arrows", "Move the selection");
            row ("Return", "Launch the selected cell");
            row ("Delete", "Clear the selected cell");

            head ("Musical typing (when enabled)");
            row ("A .. L row", "Play notes like piano keys");
            row ("Z / X",      "Shift octave down / up");
            return e;
        }

        struct Content : juce::Component
        {
            Content() : entries (makeEntries()) {}

            int preferredHeight() const
            {
                int h = pad;
                for (const auto& e : entries)
                    h += e.header ? headerH : rowH;
                return h + pad;
            }

            void paint (juce::Graphics& g) override
            {
                namespace c = theme::colour;
                theme::chrome::studioBed (g, getLocalBounds().toFloat());

                const int keyCol = 200;   // width of the key column
                int y = pad;
                int rowIndex = 0;
                for (const auto& e : entries)
                {
                    if (e.header)
                    {
                        g.setColour (c::accent2);
                        g.setFont (theme::type::ui (13.0f, true));
                        g.drawText (e.desc, pad, y + headerH - 20, getWidth() - 2 * pad, 18,
                                    juce::Justification::bottomLeft);
                        g.setGradientFill ({ c::accent2.withAlpha (0.62f), (float) pad, (float) y,
                                             c::accent.withAlpha (0.18f), (float) (getWidth() - pad),
                                             (float) y, false });
                        g.fillRect (pad, y + headerH - 1, getWidth() - 2 * pad, 1);
                        y += headerH;
                        rowIndex = 0;
                    }
                    else
                    {
                        if ((rowIndex & 1) != 0)
                        {
                            g.setColour (c::surface2.withAlpha (0.24f));
                            g.fillRect (pad - 4, y, getWidth() - 2 * pad + 8, rowH);
                        }

                        // Key chip.
                        juce::Rectangle<int> chip (pad, y + 3, keyCol - 12, rowH - 6);
                        auto chipF = chip.toFloat();
                        g.setColour (juce::Colours::black.withAlpha (0.28f));
                        g.fillRoundedRectangle (chipF.translated (0.0f, 1.0f), 3.0f);
                        g.setGradientFill ({ c::surface3.brighter (0.055f), chipF.getX(), chipF.getY(),
                                             c::surface2, chipF.getX(), chipF.getBottom(), false });
                        g.fillRoundedRectangle (chipF, 3.0f);
                        g.setColour (c::line);
                        g.drawRoundedRectangle (chipF.reduced (0.5f), 3.0f, 1.0f);
                        g.setColour (c::text);
                        g.setFont (theme::type::mono (12.0f));
                        g.drawText (e.keys, chip.reduced (8, 0), juce::Justification::centredLeft);
                        // Description.
                        g.setColour (c::dim);
                        g.setFont (theme::type::ui (13.0f));
                        g.drawText (e.desc, pad + keyCol, y, getWidth() - pad - keyCol - pad, rowH,
                                    juce::Justification::centredLeft);
                        y += rowH;
                        ++rowIndex;
                    }
                }
            }

            static constexpr int pad = 16, rowH = 26, headerH = 34;
            std::vector<Entry> entries;
        };

        juce::Viewport view;
        Content        content;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KeyboardShortcutsPanel)
    };
}
