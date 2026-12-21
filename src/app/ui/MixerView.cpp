#include "MixerView.h"
#include "EmptyState.h"
#include "MixerDevicePresentation.h"
#include "MixerResponsiveLayout.h"
#include "TextFit.h"
#include "theme/Tokens.h"
#include "../model/Automation.h"   // curve-aware read-back of automation lanes
#include <vector>

namespace dishsoap
{
    using namespace juce;
    namespace c = theme::colour;
    namespace s = theme::space;


    // The master modules' power buttons: a filled dot on, a ring off.
    static String powerOnGlyph()  { return String::fromUTF8 ("\xE2\x97\x8F"); }
    static String powerOffGlyph() { return String::fromUTF8 ("\xE2\x97\x8B"); }

    // A compact dB readout: "-3.1", or "-∞" at the floor.
    static String dbText (float db, float floor = -60.0f)
    {
        return db <= floor + 0.1f ? String::fromUTF8 ("-\xE2\x88\x9E") : String (db, 1);
    }

    static Colour kindTint (const ValueTree& track)
    {
        // Explicit per-track colour, else auto-by-index (matches the timeline).
        if (track.hasProperty (ids::colour))
            return Colour ((juce::uint32) (int) track[ids::colour]);
        return theme::trackDefaultColour (track.getParent().indexOf (track));
    }

    // ── Meter ───────────────────────────────────────────────────────────────────
    namespace
    {
        // Map dB (over a -60..+6 window) to 0..1 of the meter height.
        float meterFrac (float dB)  { return jlimit (0.0f, 1.0f, (dB + 60.0f) / 66.0f); }
        Colour meterColour (float dB)
        {
            if (dB > -1.0f)  return c::rec;
            if (dB > -6.0f)  return c::warning;
            return c::good;
        }
        const int kMeterTicks[] = { 0, -6, -12, -24, -48 };
    }

    void MixerView::Goniometer::paint (Graphics& g)
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (c::bg);
        g.fillRoundedRectangle (r, 3.0f);

        // Guides: vertical = mono (L and R equal), horizontal = fully
        // out-of-phase. Faint, because the dots are the content.
        g.setColour (c::line.withAlpha (0.5f));
        g.drawVerticalLine ((int) r.getCentreX(), r.getY(), r.getBottom());
        g.drawHorizontalLine ((int) r.getCentreY(), r.getX(), r.getRight());

        const float cx = r.getCentreX(), cy = r.getCentreY();
        const float scale = jmin (r.getWidth(), r.getHeight()) * 0.5f;

        g.setColour (c::good.withAlpha (0.75f));
        for (int i = 0; i < count; ++i)
        {
            // Rotate 45 degrees: mid on the vertical axis, side on the
            // horizontal. That is the convention every goniometer uses, and it
            // is what makes "tall and narrow = mono" readable at a glance.
            const float mid  = (pts[(size_t) i].x + pts[(size_t) i].y) * 0.7071f;
            const float side = (pts[(size_t) i].x - pts[(size_t) i].y) * 0.7071f;
            const float x = cx + jlimit (-1.0f, 1.0f, side) * scale;
            const float y = cy - jlimit (-1.0f, 1.0f, mid)  * scale;
            g.fillRect (x - 0.6f, y - 0.6f, 1.2f, 1.2f);
        }
    }

    void MixerView::PhaseBar::paint (Graphics& g)
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (c::bg);
        g.fillRoundedRectangle (r, 2.0f);

        // Centre line = 0 (uncorrelated). The needle runs right toward +1
        // (mono-safe) and left toward -1 (mono sum will cancel), and turns
        // warning-red past the centre into negative territory.
        const float cx = r.getCentreX();
        g.setColour (c::line);
        g.drawVerticalLine ((int) cx, r.getY(), r.getBottom());

        const float x = cx + disp * (r.getWidth() * 0.5f - 1.0f);
        g.setColour (disp < 0.0f ? c::rec : c::good);
        if (x >= cx) g.fillRoundedRectangle (cx, r.getY() + 1.0f, jmax (1.5f, x - cx), r.getHeight() - 2.0f, 1.5f);
        else         g.fillRoundedRectangle (x,  r.getY() + 1.0f, jmax (1.5f, cx - x), r.getHeight() - 2.0f, 1.5f);
    }

    void MixerView::VuMeter::paint (Graphics& g)
    {
        auto area = getLocalBounds().toFloat().reduced (1.0f);
        auto header = area.removeFromTop (9.0f);
        g.setFont (theme::type::meta());
        g.setColour (c::faint);
        g.drawText ("VU", header.removeFromLeft (18.0f), Justification::centredLeft);
        g.drawText ("-18 = 0", header, Justification::centredRight);

        const auto vuFor = [] (float level)
        {
            return Decibels::gainToDecibels (level, -38.0f)
                   - PlaybackEngine::masterVuReferenceDbfs;
        };
        const auto xFor = [] (Rectangle<float> bar, float vu)
        {
            return jmap (jlimit (-20.0f, 3.0f, vu), -20.0f, 3.0f,
                         bar.getX(), bar.getRight());
        };
        const float levels[] = { levelL, levelR };
        const char* names[] = { "L", "R" };
        for (int ch = 0; ch < 2; ++ch)
        {
            auto row = area.removeFromTop (area.getHeight() / (float) (2 - ch));
            auto name = row.removeFromLeft (9.0f);
            g.setColour (c::faint);
            g.drawText (names[ch], name, Justification::centredLeft);

            auto bar = row.reduced (0.0f, 1.0f);
            g.setColour (c::bg);
            g.fillRoundedRectangle (bar, 2.0f);
            const float zeroX = xFor (bar, 0.0f);

            const float vu = vuFor (levels[ch]);
            const float endX = xFor (bar, vu);
            if (vu > -20.0f)
            {
                g.setColour (vu > 2.0f ? c::rec : vu > 0.0f ? c::warning : c::good);
                g.fillRoundedRectangle (bar.withRight (endX), 2.0f);
            }
            g.setColour (c::line);
            g.drawVerticalLine ((int) zeroX, bar.getY(), bar.getBottom());
        }
    }

    void MixerView::Meter::paint (Graphics& g)
    {
        if (getWidth() < 3 || getHeight() < 8)
            return;
        auto area = getLocalBounds().toFloat();

        // The master reserves a strip for the dB ruler labels.
        Rectangle<float> ruler;
        if (showRuler)
            ruler = area.removeFromRight (20.0f);

        // Clip LED: a lozenge at the very top of the meter, above the scale, so
        // it never covers level information. Stays lit until clicked.
        auto clipLed = area.removeFromTop (6.0f);
        g.setColour (clipped ? c::rec : c::line.withAlpha (0.35f));
        g.fillRoundedRectangle (clipLed.reduced (1.0f, 1.0f), 2.0f);

        const float bottom = area.getBottom(), height = area.getHeight();
        auto yFor = [&] (float frac) { return bottom - frac * height; };

        g.setColour (c::bg);
        g.fillRoundedRectangle (area, 3.0f);

        g.setColour (c::line.withAlpha (0.5f));
        for (int t : kMeterTicks)
            if (mixer_layout::showMeterTick (t, (int) height))
                g.drawHorizontalLine ((int) yFor (meterFrac ((float) t)), area.getX(), area.getRight());

        auto drawBar = [&] (Rectangle<float> col, float fillLin, float holdLin)
        {
            // Static green→amber→red gradient over the FULL bar height; the fill
            // reveals it up to the current level, so a quiet bar reads green and a
            // hot one runs into amber/red (the classic pro meter look).
            const float fillDb = Decibels::gainToDecibels (fillLin, -60.0f);
            ColourGradient grad (c::good, col.getX(), bottom,
                                 c::rec,  col.getX(), yFor (1.0f), false);
            grad.addColour (0.80, c::good);
            grad.addColour (0.86, c::warning);
            grad.addColour (0.92, c::rec);
            g.setGradientFill (grad);
            g.fillRect (col.withTop (yFor (meterFrac (fillDb))));

            // Peak-hold: a rounded cap with a slight glow-bright tint.
            const float holdDb = Decibels::gainToDecibels (holdLin, -60.0f);
            g.setColour (meterColour (holdDb).brighter (0.25f));
            g.fillRoundedRectangle (col.getX(), yFor (meterFrac (holdDb)) - 1.25f,
                                    col.getWidth(), 2.5f, 1.0f);
        };

        if (stereo)
        {
            auto a = area.reduced (1.0f);
            auto colL = a.removeFromLeft ((a.getWidth() - 2.0f) * 0.5f);
            a.removeFromLeft (2.0f);
            drawBar (colL, fL, hL);
            drawBar (a,    fR, hR);
        }
        else
        {
            drawBar (area.reduced (1.0f), rmsDisp, peakHold);
        }

        if (showRuler)
        {
            g.setColour (c::faint);
            g.setFont (theme::type::meta());
            for (int t : kMeterTicks)
                if (mixer_layout::showMeterTick (t, (int) height))
                    g.drawText (String (t), (int) ruler.getX() + 1,
                                (int) (yFor (meterFrac ((float) t)) - 6.0f),
                                (int) ruler.getWidth() - 2, 12, Justification::centredLeft);
        }

        // Pre-fader badge: an accent underline at the meter's base. Subtle, but
        // on EVERY meter at once, which is what makes the mode legible.
        if (preBadge)
        {
            g.setColour (c::accent);
            g.fillRect (area.getX(), bottom - 2.0f, area.getWidth(), 2.0f);
        }
    }

    void MixerView::NativeDeviceButton::paintButton (Graphics& g,
                                                      bool highlighted, bool down)
    {
        TextButton::paintButton (g, highlighted, down);
        auto graph = getLocalBounds().toFloat().reduced (3.0f, 1.0f);
        graph = graph.withTrimmedTop (graph.getHeight() - 8.0f);

        if (module == ProjectModel::NativeModule::eq && telemetry.spectrumPoints > 1)
        {
            Path spectrumFill;
            spectrumFill.startNewSubPath (graph.getX(), graph.getBottom());
            for (int i = 0; i < telemetry.spectrumPoints; ++i)
            {
                const float x = jmap ((float) i, 0.0f,
                                      (float) (telemetry.spectrumPoints - 1),
                                      graph.getX(), graph.getRight());
                const float y = graph.getBottom()
                    - jlimit (0.0f, 1.0f, telemetry.spectrum[(size_t) i])
                        * graph.getHeight();
                spectrumFill.lineTo (x, y);
            }
            spectrumFill.lineTo (graph.getRight(), graph.getBottom());
            spectrumFill.closeSubPath();
            g.setColour (c::accent2.withAlpha (0.24f));
            g.fillPath (spectrumFill);

            Path response;
            for (int i = 0; i < telemetry.spectrumPoints; ++i)
            {
                const float x = jmap ((float) i, 0.0f,
                                      (float) (telemetry.spectrumPoints - 1),
                                      graph.getX(), graph.getRight());
                const float y = graph.getBottom()
                    - jlimit (0.0f, 1.0f, telemetry.response[(size_t) i])
                        * graph.getHeight();
                if (i == 0) response.startNewSubPath (x, y);
                else        response.lineTo (x, y);
            }
            g.setColour (c::accent.withAlpha (0.95f));
            g.strokePath (response, PathStrokeType (1.0f));
        }
        else if (module == ProjectModel::NativeModule::compressor)
        {
            const float threshold = jlimit (0.0f, 1.0f,
                                             (telemetry.thresholdDb + 60.0f) / 60.0f);
            const float outputAtTop = threshold + (1.0f - threshold)
                / jmax (1.0f, telemetry.ratio);
            Path transfer;
            transfer.startNewSubPath (graph.getX(), graph.getBottom());
            transfer.lineTo (graph.getX() + graph.getWidth() * threshold,
                             graph.getBottom() - graph.getHeight() * threshold);
            transfer.lineTo (graph.getRight(),
                             graph.getBottom() - graph.getHeight() * outputAtTop);
            g.setColour (c::accent.withAlpha (0.75f));
            g.strokePath (transfer, PathStrokeType (1.0f));

            const float amount = jlimit (0.0f, 1.0f,
                                         -telemetry.gainReductionDb / 18.0f);
            if (amount > 0.002f)
            {
                g.setColour (c::good.withAlpha (0.85f));
                g.fillRoundedRectangle (graph.withWidth (graph.getWidth() * amount), 1.0f);
            }
        }
        else
        {
            const float input = jlimit (0.0f, 1.0f, telemetry.inputLevel);
            const float output = jlimit (0.0f, 1.0f, telemetry.outputLevel);
            const float reduction = jlimit (0.0f, 1.0f,
                                             -telemetry.gainReductionDb / 18.0f);
            auto inputBar = graph.withHeight (3.0f).withWidth (graph.getWidth() * input);
            auto outputBar = graph.withTrimmedTop (4.0f).withHeight (3.0f)
                                  .withWidth (graph.getWidth() * output);
            g.setColour (c::warning.withAlpha (0.72f));
            g.fillRoundedRectangle (inputBar, 1.0f);
            g.setColour (c::good.withAlpha (0.9f));
            g.fillRoundedRectangle (outputBar, 1.0f);
            if (reduction > 0.002f)
            {
                // Reduction grows inward from the right edge so it remains
                // distinct from the left-to-right input/output level bars.
                auto reductionBar = graph.withTrimmedLeft (
                    graph.getWidth() * (1.0f - reduction));
                g.setColour (c::accent.withAlpha (0.9f));
                g.fillRoundedRectangle (reductionBar.withHeight (1.0f), 0.5f);
            }
        }
    }

    // ── ChannelStrip ────────────────────────────────────────────────────────────
    MixerView::ChannelStrip::ChannelStrip (MixerView& ownerView, ValueTree t)
        : track (t), owner (ownerView), model (ownerView.model)
    {
        track.addListener (this);

        addAndMakeVisible (nameLabel);
        nameLabel.setJustificationType (Justification::centredLeft);
        nameLabel.setFont (theme::type::heading());
        nameLabel.setInterceptsMouseClicks (false, false);   // drag the strip by its name
        // Double-click the strip name (opened by the strip's mouseDoubleClick,
        // since the label passes clicks through) to rename the track.
        nameLabel.onTextChange = [this]
        {
            if (track.isValid() && nameLabel.getText() != track[ids::name].toString())
            {
                model.undo.beginNewTransaction ("Rename track");
                model.setTrackName (track, nameLabel.getText());
            }
        };

        addAndMakeVisible (optionsButton);
        optionsButton.setTooltip ("Track options: rename, listen and pan modes, sends, delete");
        optionsButton.draw = [this] (Graphics& g, Rectangle<float> area, bool active)
        {
            const auto tint = kindTint (track);
            const auto box = area.reduced (1.0f);
            g.setColour (tint.withAlpha (active ? 0.30f : 0.16f));
            g.fillRoundedRectangle (box, theme::radius::md);
            g.setColour (tint.withAlpha (active ? 0.75f : 0.40f));
            g.drawRoundedRectangle (box, theme::radius::md, 1.0f);
            if (optionsButton.hasKeyboardFocus (true))
            {
                g.setColour (c::focusRing);
                g.drawRoundedRectangle (box.reduced (1.0f), theme::radius::md, 2.0f);
            }
            paintKindGlyph (g, area.withSizeKeepingCentre (14.0f, 14.0f));
        };
        optionsButton.onClick = [this]
        {
            if (owner.onSelectTrack) owner.onSelectTrack (track);
            if (folderStrip) showFolderMenu (&optionsButton);
            else             showStripMenu (&optionsButton);
        };

        folderStrip = track[ids::kind].toString() == "folder";
        if (folderStrip)
        {
            addAndMakeVisible (collapseButton);
            collapseButton.setTooltip ("Collapse or expand this visual folder");
            collapseButton.onClick = [this]
            {
                owner.toggleBusCollapse (track[ids::id].toString());
            };
            applyColours();
            refreshFromModel();
            applyStripVisibility();
            return;
        }

        // Input stage: trim + polarity. Sits above pan because that is the
        // signal order - it hits the inserts, the fader does not.
        addAndMakeVisible (trimKnob);
        trimKnob.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
        trimKnob.setTextBoxStyle (Slider::NoTextBox, true, 0, 0);
        trimKnob.setRange (ProjectModel::minTrimDb, ProjectModel::maxTrimDb, 0.1);
        trimKnob.setDoubleClickReturnValue (true, 0.0);
        trimKnob.setTooltip ("Input trim, before the insert chain (double-click for 0 dB)");
        trimKnob.textFromValueFunction = [] (double v)
        {
            return (v > 0.0 ? "+" : "") + String (v, 1) + " dB";
        };
        trimKnob.setPopupDisplayEnabled (true, true, nullptr);
        trimKnob.onDragStart   = [this] { model.undo.beginNewTransaction ("Input trim"); };
        trimKnob.onValueChange = [this] { model.setTrackTrimDb (track, (float) trimKnob.getValue()); };

        addAndMakeVisible (trimCaption);
        trimCaption.setJustificationType (Justification::centredLeft);
        trimCaption.setBorderSize ({});
        trimCaption.setFont (theme::type::caption());
        trimCaption.setColour (Label::textColourId, c::dim);
        trimCaption.setInterceptsMouseClicks (false, false);

        // Input high-pass. The button IS the read-out ("HP" off, "80" at 80 Hz),
        // because a filter you cannot see is a mix you cannot explain later.
        addAndMakeVisible (hpButton);
        hpButton.setTooltip ("Input high-pass filter (rumble filter), before the inserts");
        hpButton.setColour (TextButton::buttonOnColourId, c::accent);
        hpButton.onClick = [this] { showHighPassMenu(); };

        addAndMakeVisible (polarityButton);
        polarityButton.setClickingTogglesState (true);
        polarityButton.setTooltip ("Invert polarity (phase flip)");
        polarityButton.onClick = [this]
        {
            model.undo.beginNewTransaction ("Polarity");
            model.setTrackPolarity (track, polarityButton.getToggleState());
        };

        addAndMakeVisible (panKnob);
        panKnob.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
        panKnob.setTextBoxStyle (Slider::NoTextBox, true, 0, 0);
        panKnob.setRange (-1.0, 1.0, 0.01);
        panKnob.setDoubleClickReturnValue (true, 0.0);
        refreshPanTooltip();
        panKnob.textFromValueFunction = [] (double v)
        {
            const int p = (int) std::round (std::abs (v) * 100.0);
            return p == 0 ? String ("C") : (v < 0 ? "L" : "R") + String (p);
        };
        panKnob.setPopupDisplayEnabled (true, true, nullptr);   // live value while dragging
        panKnob.addMouseListener (this, false);   // right-click mode menu
        panKnob.onDragStart   = [this] { model.undo.beginNewTransaction ("Pan"); };
        panKnob.onValueChange = [this]
        {
            const bool trimming = autoMode() == ProjectModel::AutoMode::trim;
            if (ProjectModel::getTrackDualPan (track))
            {
                if (! trimming)
                    model.setTrackPanLeft (track, (float) panKnob.getValue());
                maybeWriteAutomation (ids::panLeft, (float) panKnob.getValue());
            }
            else
            {
                if (! trimming)
                    model.setTrackPan (track, (float) panKnob.getValue());
                maybeWriteAutomation (ids::pan, (float) panKnob.getValue());
            }
        };

        addAndMakeVisible (panRightKnob);
        panRightKnob.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
        panRightKnob.setTextBoxStyle (Slider::NoTextBox, true, 0, 0);
        panRightKnob.setRange (-1.0, 1.0, 0.01);
        panRightKnob.setDoubleClickReturnValue (true, 1.0);
        panRightKnob.textFromValueFunction = panKnob.textFromValueFunction;
        panRightKnob.setPopupDisplayEnabled (true, true, nullptr);
        panRightKnob.addMouseListener (this, false);
        panRightKnob.onDragStart = [this]
        { model.undo.beginNewTransaction ("Right channel pan"); };
        panRightKnob.onValueChange = [this]
        {
            if (autoMode() != ProjectModel::AutoMode::trim)
                model.setTrackPanRight (track, (float) panRightKnob.getValue());
            maybeWriteAutomation (ids::panRight, (float) panRightKnob.getValue());
        };

        addAndMakeVisible (panCaption);
        panCaption.setJustificationType (Justification::centredLeft);
        panCaption.setBorderSize ({});
        panCaption.setFont (theme::type::caption());
        panCaption.setColour (Label::textColourId, c::dim);
        panCaption.setInterceptsMouseClicks (false, false);

        addAndMakeVisible (fader);
        fader.setSliderStyle (Slider::LinearVertical);
        fader.setTextBoxStyle (Slider::NoTextBox, true, 0, 0);
        fader.setRange (-60.0, 6.0, 0.1);
        fader.setSkewFactorFromMidPoint (-12.0);   // finer travel where mixes live
        fader.setDoubleClickReturnValue (true, 0.0);
        fader.setTooltip ("Track volume (double-click for 0 dB)");
        fader.textFromValueFunction = [] (double v) { return dbText ((float) v) + " dB"; };
        fader.setPopupDisplayEnabled (true, true, nullptr);   // live value while dragging
        fader.onDragStart   = [this] { model.undo.beginNewTransaction ("Fader"); };
        fader.onValueChange = [this]
        {
            if (autoMode() != ProjectModel::AutoMode::trim)
                model.setTrackGainDb (track, (float) fader.getValue());
            dbReadout.setText (dbText ((float) fader.getValue()), dontSendNotification);
            maybeWriteAutomation (ids::gainDb, (float) fader.getValue());
        };

        meter.setShowRuler (true);   // labelled dB scale on every strip, not master-only
        addAndMakeVisible (dbReadout);
        dbReadout.setJustificationType (Justification::centred);
        dbReadout.setFont (theme::type::mono (15.0f));
        dbReadout.setColour (Label::textColourId, c::text);
        // Double-click the number to type an exact level.
        // A press on the number types an exact level.
        dbReadout.setEditable (true, true, false);
        dbReadout.setTooltip ("Press to type a level in dB");
        dbReadout.onTextChange = [this]
        {
            const auto typed = dbReadout.getText().retainCharacters ("0123456789.-+");
            if (typed.isEmpty()) { dbReadout.setText (dbText ((float) fader.getValue()), dontSendNotification); return; }
            model.undo.beginNewTransaction ("Fader");
            fader.setValue (jlimit (fader.getMinimum(), fader.getMaximum(), typed.getDoubleValue()),
                            sendNotificationSync);
            dbReadout.setText (dbText ((float) fader.getValue()), dontSendNotification);
        };

        addAndMakeVisible (fxButton);
        fxButton.onClick = [this]
        {
            if (owner.onSelectTrack) owner.onSelectTrack (track);
            if (owner.onOpenPluginChain) owner.onOpenPluginChain (track);
        };

        // MIDI tracks get a first-class instrument slot on the strip. Effects
        // remain in the compact rack around it, so the whole stack still reads
        // top-to-bottom in signal order without showing the instrument twice.
        addAndMakeVisible (instrumentButton);
        instrumentButton.setVisible (track[ids::kind].toString() == "midi");
        instrumentButton.addMouseListener (this, false);
        instrumentButton.onClick = [this]
        {
            if (owner.onSelectTrack) owner.onSelectTrack (track);
            const auto instrument = ProjectModel::getInstrument (track);
            if (instrument.isValid())
            {
                if (owner.onOpenPluginEditor)
                    owner.onOpenPluginEditor (instrument[ids::id].toString());
            }
            else if (owner.onChooseInstrument)
            {
                owner.onChooseInstrument (track);
            }
        };

        // Output as a flat "-> Master" / "-> Bus" link that opens the routing menu.
        addAndMakeVisible (outputButton);
        outputButton.setColour (TextButton::buttonColourId, Colours::transparentBlack);
        outputButton.setColour (TextButton::textColourOffId, c::dim);
        outputButton.onClick = [this] { showOutputMenu(); };

        // Record input is a compact link beside output routing. It is visible
        // on audio tracks only; MIDI input selection is a separate concern.
        addAndMakeVisible (inputButton);
        inputButton.setColour (TextButton::buttonColourId, Colours::transparentBlack);
        inputButton.setColour (TextButton::textColourOffId, c::dim);
        inputButton.setVisible (track[ids::kind].toString() == "audio");
        inputButton.onClick = [this] { showInputMenu(); };

        fxButton.setTooltip ("Show this track in the Devices sidebar");
        outputButton.setTooltip ("Where this track's audio goes - click to re-route");
        muteButton.setTooltip ("Mute");
        soloButton.setTooltip ("Solo");
        writeButton.setTooltip ("Automation mode for this track - click to change");
        armButton.setTooltip ("Arm for recording");

        addAndMakeVisible (muteButton);
        muteButton.setClickingTogglesState (true);
        muteButton.onClick = [this]
        {
            model.undo.beginNewTransaction ("Mute");
            model.setTrackMute (track, muteButton.getToggleState());
            // Mute is a switch, so its lane holds 0 or 1 and the engine reads
            // it as a threshold - a curve between them would be meaningless.
            maybeWriteAutomation (ids::mute, muteButton.getToggleState() ? 1.0f : 0.0f);
        };

        addAndMakeVisible (soloButton);
        soloButton.setClickingTogglesState (true);
        soloButton.onClick = [this]
        {
            // Alt-click toggles SOLO-SAFE instead of soloing. A Button's
            // onClick carries no modifiers, so the flag is set by the strip's
            // mouseDown (below) and this just puts the toggle back.
            if (soloSafeClickPending)
            {
                soloSafeClickPending = false;
                soloButton.setToggleState (ProjectModel::getTrackSolo (track), dontSendNotification);
                model.undo.beginNewTransaction ("Solo safe");
                model.setTrackSoloSafe (track, ! ProjectModel::getTrackSoloSafe (track));
                repaint();
                return;
            }
            model.undo.beginNewTransaction ("Solo");
            model.setTrackSolo (track, soloButton.getToggleState());
        };
        soloButton.addMouseListener (this, false);
        soloButton.setTooltip ("Solo. Alt-click for solo-safe: this track keeps playing "
                               "while other tracks are soloed (use it on reverb returns).");

        // Single-character labels ("M", "S", "0", "*") are meaningless read
        // aloud, and the track's own name is not in the button - so each one
        // says what it does AND which track it belongs to. Refreshed with the
        // name in refreshFromModel.
        applyAccessibleNames();

        // W is pure UI state — whether live moves get recorded as automation.
        addAndMakeVisible (writeButton);
        writeButton.onClick = [this] { showAutoModeMenu(); };

        // R arms the track for recording (audio and MIDI tracks only; the
        // layout shows it for those when the strip is tall enough).
        addChildComponent (armButton);
        armButton.setClickingTogglesState (true);
        const auto trackKind = track[ids::kind].toString();
        armButton.onClick = [this]
        {
            model.undo.beginNewTransaction ("Arm track");
            model.setTrackArmed (track, armButton.getToggleState());
        };

        addAndMakeVisible (meter);

        // Buses/returns can collapse their routed feeder group.
        if (trackKind == "bus" || trackKind == "return")
        {
            addChildComponent (collapseButton);
            collapseButton.onClick = [this] { owner.toggleBusCollapse (track[ids::id].toString()); };
        }

        addChildComponent (addSendButton);
        addSendButton.setTooltip ("Send some of this track to a return or a bus");
        addSendButton.onClick = [this] { showAddSendMenu(); };

        applyColours();
        rebuildSendRows();
        refreshDeviceButtons();
        refreshFromModel();
        applyStripVisibility();
    }

    void MixerView::ChannelStrip::refreshDeviceButtons()
    {
        const int effectCount = mixer_devices::userEffectCount (track);
        fxButton.setButtonText (mixer_devices::fxLabel (track));
        fxButton.setTitle (mixer_devices::fxAccessibilityTitle (track));
        fxButton.setDescription ("Opens this channel's device chain in the shared Devices sidebar.");
        fxButton.setTooltip (effectCount == 0
            ? "Add effects in the Devices sidebar"
            : "Show " + String (effectCount) + " user effect"
                + (effectCount == 1 ? String() : String ("s")) + " in Devices");
    }

    void MixerView::ChannelStrip::refreshInstrumentButton()
    {
        if (track[ids::kind].toString() != "midi")
            return;

        const auto instrument = ProjectModel::getInstrument (track);
        const auto trackName = track[ids::name].toString();
        if (! instrument.isValid())
        {
            instrumentButton.setButtonText ("+ Instrument");
            instrumentButton.setColour (TextButton::buttonColourId,
                                        c::tSyn.withAlpha (0.12f));
            instrumentButton.setColour (TextButton::textColourOffId, c::tSyn);
            instrumentButton.setTooltip ("Choose an instrument for " + trackName);
            instrumentButton.setTitle ("Choose instrument for " + trackName);
            return;
        }

        const bool enabled = (bool) instrument.getProperty (ids::enabled, true);
        auto label = instrument[ids::name].toString();
        // The slot's colour already says "instrument"; the room goes to its name.
        if (label.length() > 14)
            label = label.substring (0, 13) + ".";
        instrumentButton.setButtonText (label);
        instrumentButton.setColour (TextButton::buttonColourId,
                                    c::tSyn.withAlpha (enabled ? 0.22f : 0.08f));
        instrumentButton.setColour (TextButton::textColourOffId,
                                    enabled ? c::text : c::dim);
        instrumentButton.setTooltip (
            "Instrument: " + instrument[ids::name].toString()
            + (enabled ? "" : " (bypassed)")
            + ". Click to open; right-click for replace, bypass, or remove.");
        instrumentButton.setTitle (
            trackName + " instrument, " + instrument[ids::name].toString()
            + (enabled ? "" : ", bypassed"));
    }

    void MixerView::ChannelStrip::showInstrumentMenu()
    {
        const auto instrument = ProjectModel::getInstrument (track);
        PopupMenu menu;
        if (! instrument.isValid())
        {
            menu.addSectionHeader (track[ids::name].toString() + " instrument");
            menu.addItem (1, "Choose instrument...");
        }
        else
        {
            const bool enabled = (bool) instrument.getProperty (ids::enabled, true);
            menu.addSectionHeader (instrument[ids::name].toString());
            menu.addItem (1, "Open editor");
            menu.addItem (2, "Replace instrument...");
            menu.addItem (3, "Bypass", true, ! enabled);
            menu.addSeparator();
            menu.addItem (4, "Remove instrument");
        }

        menu.showMenuAsync (PopupMenu::Options().withTargetComponent (&instrumentButton),
            [this, instrument, safe = Component::SafePointer<ChannelStrip> (this)] (int result) mutable
            {
                if (safe == nullptr || result <= 0)
                    return;
                if (! instrument.isValid() || result == 2)
                {
                    if (owner.onChooseInstrument) owner.onChooseInstrument (track);
                    return;
                }
                if (result == 1)
                {
                    if (owner.onOpenPluginEditor)
                        owner.onOpenPluginEditor (instrument[ids::id].toString());
                    return;
                }

                model.undo.beginNewTransaction (
                    result == 4 ? "Remove instrument" : "Bypass instrument");
                if (result == 3)
                    model.setPluginEnabled (
                        instrument, ! (bool) instrument.getProperty (ids::enabled, true));
                else if (result == 4)
                    model.removePlugin (instrument);
                safe->refreshDeviceButtons();
                safe->refreshInstrumentButton();
                safe->resized();
            });
    }

    // Cached child colours, re-applied on a live theme switch. nameLabel's tint
    // is also set in refreshFromModel (it's the per-track-kind colour).
    void MixerView::ChannelStrip::applyColours()
    {
        muteButton    .setColour (TextButton::buttonOnColourId, c::rec);
        soloButton    .setColour (TextButton::buttonOnColourId, c::good);
        writeButton   .setColour (TextButton::buttonOnColourId, c::accent);
        armButton     .setColour (TextButton::buttonOnColourId, c::rec);
        collapseButton.setColour (TextButton::buttonColourId,   c::surface3);
        nameLabel     .setColour (Label::textColourId, kindTint (track));
        // The strip is a raised card: the knobs' resting arc is drawn in the
        // secondary text colour, thinned, so it reads on a dark card and on a
        // light one alike.
        for (auto* knob : { &trimKnob, &panKnob, &panRightKnob })
            knob->setColour (Slider::rotarySliderOutlineColourId, c::dim.withAlpha (0.5f));
    }

    void MixerView::ChannelStrip::lookAndFeelChanged()
    {
        applyColours();
    }

    MixerView::ChannelStrip::~ChannelStrip()
    {
        track.removeListener (this);
    }

    void MixerView::ChannelStrip::showAutoModeMenu()
    {
        using AM = ProjectModel::AutoMode;
        const auto cur = autoMode();

        PopupMenu m;
        m.addSectionHeader ("Automation");
        m.addItem (1, "Off - ignore the lanes",             true, cur == AM::off);
        m.addItem (2, "Read - follow the lanes",            true, cur == AM::read);
        m.addItem (3, "Touch - write while you hold",       true, cur == AM::touch);
        m.addItem (4, "Latch - write until the transport stops", true, cur == AM::latch);
        m.addItem (5, "Write - write continuously",         true, cur == AM::write);
        m.addItem (6, "Trim - add an offset without changing the pass", true, cur == AM::trim);
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&writeButton),
            [this, safe = Component::SafePointer<ChannelStrip> (this)] (int r)
            {
                if (safe == nullptr || r <= 0) return;
                model.undo.beginNewTransaction ("Automation mode");
                model.setTrackAutoMode (track, static_cast<AM> (r - 1));
                latchGain = latchPan = latchPanRight = false;
                refreshFromModel();
            });
    }

    void MixerView::ChannelStrip::maybeWriteAutomationRef (const String& paramRef, float value)
    {
        using AM = ProjectModel::AutoMode;
        const auto mode = autoMode();
        if (mode == AM::trim)
            return;   // send trim is not exposed by the compact send row
        if (mode != AM::touch && mode != AM::latch && mode != AM::write)
            return;
        if (owner.engineProbe == nullptr || ! owner.engineProbe->isPlaying())
            return;

        model.writeAutomationPoint (model.getOrCreateLane (track, paramRef),
                                    owner.engineProbe->getPlayheadSeconds(), value);
    }

    void MixerView::ChannelStrip::maybeWriteAutomation (const Identifier& param, float value)
    {
        using AM = ProjectModel::AutoMode;
        const auto mode = autoMode();

        // Trim writes a separate, zero-centred offset layer. It is useful even
        // while stopped: one move at the playhead can nudge an existing pass
        // without first rolling transport over it.
        if (mode == AM::trim)
        {
            if (param == ids::mute)
                return;   // a binary switch has no meaningful additive trim
            const double t = owner.engineProbe != nullptr
                ? owner.engineProbe->getPlayheadSeconds() : 0.0;
            model.writeAutomationPoint (
                model.getOrCreateLane (
                    track, ProjectModel::trimParamRef (param.toString())),
                t, value);
            return;
        }

        // Only the writing modes write, and only while the transport rolls -
        // exactly like riding a fader into a tape of moves.
        if (mode != AM::touch && mode != AM::latch && mode != AM::write)
            return;
        if (owner.engineProbe == nullptr || ! owner.engineProbe->isPlaying())
            return;

        const double t = owner.engineProbe->getPlayheadSeconds();
        float writeValue = value;
        float trim = 0.0f;
        if (param != ids::mute
            && laneValueRef (ProjectModel::trimParamRef (param.toString()), t, trim))
            writeValue -= trim;   // the engine adds Trim back during playback

        auto lane = model.getOrCreateLane (track, param);
        model.writeAutomationPoint (lane, t, writeValue);

        // Latch: the first touch arms a hold that keeps writing until the
        // transport stops (see tickAutomation). Touch writes only while held.
        if (param == ids::gainDb) { lastGain = writeValue; if (mode == AM::latch) latchGain = true; }
        else if (param == ids::pan || param == ids::panLeft)
        {
            lastPan = writeValue;
            if (mode == AM::latch) latchPan = true;
        }
        else if (param == ids::panRight)
        {
            lastPanRight = writeValue;
            if (mode == AM::latch) latchPanRight = true;
        }
    }

    bool MixerView::ChannelStrip::laneValue (const Identifier& param, double t, float& out) const
    {
        return laneValueRef (param.toString(), t, out);
    }

    bool MixerView::ChannelStrip::laneValueRef (const String& paramRef,
                                                 double t, float& out) const
    {
        auto lane = ProjectModel::getLane (track, paramRef);
        if (! lane.isValid() || lane.getNumChildren() == 0)
            return false;

        std::vector<automation::Point> pts;
        pts.reserve ((size_t) lane.getNumChildren());
        for (auto p : lane)
            pts.push_back ({ model.pointTimeSeconds (p), (float) p[ids::value],
                             (float) p.getProperty (ids::curve, 0.0f) });
        out = automation::evaluate (pts, t);
        return true;
    }

    bool MixerView::ChannelStrip::combinedLaneValue (const Identifier& param, double t,
                                                      float staticValue, float& out) const
    {
        float base = staticValue, trim = 0.0f;
        const bool hasBase = laneValue (param, t, base);
        const bool hasTrim = laneValueRef (
            ProjectModel::trimParamRef (param.toString()), t, trim);
        if (! hasBase && ! hasTrim)
            return false;
        out = base + trim;
        return true;
    }

    void MixerView::ChannelStrip::tickAutomation (bool playing, double t)
    {
        using AM = ProjectModel::AutoMode;
        const auto mode = autoMode();

        if (! playing)
        {
            latchGain = latchPan = latchPanRight = false;   // transport stopped
            if (mode != AM::trim)
                return;
        }

        if (mode == AM::off)
            return;   // the lanes are ignored entirely; the fader is yours

        if (mode == AM::trim)
        {
            float v = 0.0f;
            if (! fader.isMouseButtonDown())
            {
                if (! laneValueRef (ProjectModel::trimParamRef ("gainDb"), t, v)) v = 0.0f;
                fader.setValue (v, dontSendNotification);
                dbReadout.setText ((v > 0.0f ? "+" : "") + dbText (v), dontSendNotification);
            }
            if (! panKnob.isMouseButtonDown())
            {
                const auto ref = ProjectModel::getTrackDualPan (track) ? "panLeft" : "pan";
                if (! laneValueRef (ProjectModel::trimParamRef (ref), t, v)) v = 0.0f;
                panKnob.setValue (v, dontSendNotification);
            }
            if (ProjectModel::getTrackDualPan (track) && ! panRightKnob.isMouseButtonDown())
            {
                if (! laneValueRef (ProjectModel::trimParamRef ("panRight"), t, v)) v = 0.0f;
                panRightKnob.setValue (v, dontSendNotification);
            }
            return;
        }

        // Write: keep laying down whatever the controls currently say, touched
        // or not. This is the mode for wiping a pass and replacing it.
        if (mode == AM::write)
        {
            auto withoutTrim = [this, t] (const Identifier& param, float shown)
            {
                float trim = 0.0f;
                if (laneValueRef (ProjectModel::trimParamRef (param.toString()), t, trim))
                    shown -= trim;
                return shown;
            };
            model.writeAutomationPoint (model.getOrCreateLane (track, ids::gainDb),
                                        t, withoutTrim (ids::gainDb, (float) fader.getValue()));
            if (ProjectModel::getTrackDualPan (track))
            {
                model.writeAutomationPoint (model.getOrCreateLane (track, ids::panLeft),
                                            t, withoutTrim (ids::panLeft,
                                                            (float) panKnob.getValue()));
                model.writeAutomationPoint (model.getOrCreateLane (track, ids::panRight),
                                            t, withoutTrim (ids::panRight,
                                                            (float) panRightKnob.getValue()));
            }
            else
                model.writeAutomationPoint (model.getOrCreateLane (track, ids::pan),
                                            t, withoutTrim (ids::pan,
                                                            (float) panKnob.getValue()));
            return;   // never read back while writing - it would fight itself
        }

        // Latch: a touched-then-released control keeps writing its held value.
        if (mode == AM::latch)
        {
            if (latchGain)
                model.writeAutomationPoint (model.getOrCreateLane (track, ids::gainDb), t, lastGain);
            if (latchPan)
                model.writeAutomationPoint (model.getOrCreateLane (
                    track, ProjectModel::getTrackDualPan (track) ? ids::panLeft : ids::pan),
                    t, lastPan);
            if (latchPanRight)
                model.writeAutomationPoint (model.getOrCreateLane (track, ids::panRight),
                                            t, lastPanRight);
        }

        // Read-back: move the controls to the curve, but never fight the user's
        // hand (held) or a latched hold.
        float v = 0.0f;
        if (! fader.isMouseButtonDown() && ! latchGain
            && combinedLaneValue (ids::gainDb, t, ProjectModel::getTrackGainDb (track), v))
        {
            v = jlimit (-60.0f, 6.0f, v);
            fader.setValue (v, dontSendNotification);
            dbReadout.setText (dbText (v), dontSendNotification);
        }
        if (ProjectModel::getTrackDualPan (track))
        {
            if (! panKnob.isMouseButtonDown() && ! latchPan
                && combinedLaneValue (ids::panLeft, t,
                                      ProjectModel::getTrackPanLeft (track), v))
                panKnob.setValue (v, dontSendNotification);
            if (! panRightKnob.isMouseButtonDown() && ! latchPanRight
                && combinedLaneValue (ids::panRight, t,
                                      ProjectModel::getTrackPanRight (track), v))
                panRightKnob.setValue (v, dontSendNotification);
        }
        else if (! panKnob.isMouseButtonDown() && ! latchPan
                 && combinedLaneValue (ids::pan, t, ProjectModel::getTrackPan (track), v))
            panKnob.setValue (v, dontSendNotification);
    }

    void MixerView::ChannelStrip::valueTreePropertyChanged (ValueTree&, const Identifier& property)
    {
        refreshFromModel();
        refreshDeviceButtons();
        if (property == ids::panMode)
            resized();
    }

    void MixerView::ChannelStrip::valueTreeChildAdded (ValueTree& parent, ValueTree&)
    {
        if (parent.hasType (ids::Sends))   { rebuildSendRows(); resized(); }
        if (parent.hasType (ids::Plugins))
        {
            refreshDeviceButtons();
            refreshInstrumentButton();
            resized();
        }
    }

    void MixerView::ChannelStrip::valueTreeChildRemoved (ValueTree& parent, ValueTree&, int)
    {
        if (parent.hasType (ids::Sends))   { rebuildSendRows(); resized(); }
        if (parent.hasType (ids::Plugins))
        {
            refreshDeviceButtons();
            refreshInstrumentButton();
            resized();
        }
    }

    // Accessible names carry the TRACK NAME too: a mixer read out as
    // "mute, solo, mute, solo, mute, solo" tells you nothing about which strip
    // you are on, and the name is the only thing that does.
    void MixerView::ChannelStrip::applyAccessibleNames()
    {
        const auto n = track[ids::name].toString();
        nameLabel     .setTitle (n + " name");
        muteButton    .setTitle ("Mute " + n);
        soloButton    .setTitle ("Solo " + n);
        writeButton   .setTitle ("Automation mode on " + n);
        armButton     .setTitle ("Record-arm " + n);
        fader         .setTitle (n + " level");
        panKnob       .setTitle (n + (ProjectModel::getTrackDualPan (track)
                                      ? " left-channel pan" : " pan"));
        panRightKnob  .setTitle (n + " right-channel pan");
        trimKnob      .setTitle (n + " input trim");
        polarityButton.setTitle ("Invert polarity on " + n);
        hpButton      .setTitle (n + " input high-pass");
        inputButton   .setTitle (n + " recording input");
        outputButton  .setTitle (n + " output routing");
        fxButton      .setTitle (mixer_devices::fxAccessibilityTitle (track));
        meter         .setTitle (n + " level meter");
        collapseButton.setTitle ("Collapse or expand " + n + " group");
        optionsButton .setTitle (n + " options");
        addSendButton .setTitle ("Add a send from " + n);
    }

    void MixerView::ChannelStrip::refreshFromModel()
    {
        applyAccessibleNames();   // the track may have been renamed

        nameLabel.setText (track[ids::name].toString(), dontSendNotification);
        nameLabel.setColour (Label::textColourId, c::text);
        if (const float delay = ProjectModel::getTrackDelayMs (track);
            std::abs (delay) >= 0.05f)
            nameLabel.setTooltip ("Track delay: " + String (delay > 0.0f ? "+" : "")
                                  + String (delay, 1) + " ms");
        else
            nameLabel.setTooltip ({});
        if (folderStrip)
        {
            collapseButton.setButtonText (
                owner.isBusCollapsed (track[ids::id].toString()) ? "Expand" : "Collapse");
            repaint();
            return;
        }
        refreshInstrumentButton();
        using AM = ProjectModel::AutoMode;
        const auto automationMode = autoMode();
        const bool trimming = automationMode == AM::trim;
        const double playhead = owner.engineProbe != nullptr
            ? owner.engineProbe->getPlayheadSeconds() : 0.0;

        fader.setRange (trimming ? -12.0 : -60.0, trimming ? 12.0 : 6.0, 0.1);
        if (trimming) fader.setSkewFactor (1.0);
        else          fader.setSkewFactorFromMidPoint (-12.0);
        fader.setDoubleClickReturnValue (true, 0.0);
        fader.setTooltip (trimming
            ? "Automation Trim: additive level offset (base curve is unchanged)"
            : "Track volume (double-click for 0 dB)");

        float shownGain = ProjectModel::getTrackGainDb (track);
        if (trimming && ! laneValueRef (ProjectModel::trimParamRef ("gainDb"),
                                        playhead, shownGain))
            shownGain = 0.0f;
        fader.setValue (shownGain, dontSendNotification);
        dbReadout.setText ((trimming && shownGain > 0.0f ? "+" : "") + dbText (shownGain),
                           dontSendNotification);
        panKnob.setColour (Slider::rotarySliderFillColourId, kindTint (track));   // conic pan in the track tint
        panRightKnob.setColour (Slider::rotarySliderFillColourId, kindTint (track));
        const bool dual = ProjectModel::getTrackDualPan (track);
        panRightKnob.setVisible (dual);
        panKnob.setDoubleClickReturnValue (true, trimming ? 0.0 : (dual ? -1.0 : 0.0));
        panRightKnob.setDoubleClickReturnValue (true, trimming ? 0.0 : 1.0);
        panCaption.setText (trimming ? (dual ? "dual trim" : "pan trim")
                                     : (dual ? "dual pan" : "pan"),
                            dontSendNotification);
        refreshPanTooltip();
        if (trimming)
        {
            panKnob.setTooltip ("Automation Trim: additive pan offset "
                                "(base curve is unchanged)");
            panRightKnob.setTooltip ("Automation Trim: additive right-input pan offset "
                                     "(base curve is unchanged)");
        }
        float shownPan = dual ? ProjectModel::getTrackPanLeft (track)
                              : ProjectModel::getTrackPan (track);
        if (trimming)
        {
            const auto ref = ProjectModel::trimParamRef (dual ? "panLeft" : "pan");
            if (! laneValueRef (ref, playhead, shownPan)) shownPan = 0.0f;
        }
        panKnob.setValue (shownPan, dontSendNotification);

        float shownRight = ProjectModel::getTrackPanRight (track);
        if (trimming
            && ! laneValueRef (ProjectModel::trimParamRef ("panRight"),
                               playhead, shownRight))
            shownRight = 0.0f;
        panRightKnob.setValue (shownRight, dontSendNotification);
        trimKnob.setValue (ProjectModel::getTrackTrimDb (track), dontSendNotification);
        polarityButton.setToggleState (ProjectModel::getTrackPolarity (track), dontSendNotification);
        {
            const float hz = ProjectModel::getTrackHighPassHz (track);
            hpButton.setButtonText (hz > 0.0f ? String (roundToInt (hz)) : String ("HP"));
            hpButton.setToggleState (hz > 0.0f, dontSendNotification);
        }
        muteButton.setToggleState (ProjectModel::getTrackMute (track), dontSendNotification);
        soloButton.setToggleState (ProjectModel::getTrackSolo (track), dontSendNotification);
        {
            // PFL is a different kind of listening, so the button says so
            // rather than looking like a solo that behaves oddly.
            const bool pfl = ProjectModel::getTrackPfl (track);
            soloButton.setButtonText (pfl ? "P" : "S");
            soloButton.setTooltip (pfl ? "PFL: listening before the fader - right-click to change"
                                       : "Solo (after fader) - right-click for PFL and solo-safe");
        }
        armButton .setToggleState (ProjectModel::getTrackArmed (track), dontSendNotification);
        if (track[ids::kind].toString() == "audio")
        {
            const auto sourceId = ProjectModel::getTrackRecordSource (track);
            if (sourceId.isNotEmpty())
            {
                const auto source = model.getTrackById (sourceId);
                const auto name = sourceId == "master" ? String ("Master")
                                                        : source[ids::name].toString();
                inputButton.setButtonText ("In " + (name.isNotEmpty() ? name : "Missing"));
                inputButton.setTooltip ("Resample " + (name.isNotEmpty() ? name : sourceId)
                                        + " - click to choose");
            }
            else
            {
                const int first = ProjectModel::getTrackInputChannel (track);
                const int width = ProjectModel::getTrackInputChannels (track);
                const auto route = width == 1
                    ? String (first + 1)
                    : String (first + 1) + "/" + String (first + 2);
                inputButton.setButtonText ("In " + route);
                inputButton.setTooltip ("Recording input " + route + " - click to choose");
            }
        }

        // The automation mode button says its mode in a word: it has half the
        // strip to itself, under M and S.
        {
            const auto mode = autoMode();
            writeButton.setButtonText (ProjectModel::autoModeName (mode));
            // Lit for the modes that WRITE, since that is the state worth
            // spotting across a mixer before you hit play.
            writeButton.setToggleState (mode == AM::touch || mode == AM::latch
                                        || mode == AM::write || mode == AM::trim,
                                        dontSendNotification);
            writeButton.setTooltip ("Automation: " + ProjectModel::autoModeName (mode)
                                    + " - click to change");
        }

        // Output link shows where the track flows (Master, or a bus/return),
        // plus an indicator when a MIDI track also targets external MIDI hardware.
        const auto outId = ProjectModel::getTrackOutput (track);
        auto dest = model.getTrackById (outId);
        const auto audioOutName = dest.isValid() ? dest[ids::name].toString() : String ("Master");
        const auto midiOutId = ProjectModel::getTrackMidiOutDevice (track);
        if (midiOutId.isNotEmpty())
        {
            const int midiCh = ProjectModel::getTrackMidiOutChannel (track);
            String midiName = "MIDI";
            if (owner.getMidiOutputs != nullptr)
                for (const auto& dev : owner.getMidiOutputs())
                    if (dev.identifier == midiOutId) { midiName = dev.name; break; }
            outputButton.setButtonText (String::fromUTF8 ("\xE2\x86\x92 ") + audioOutName
                                        + (midiCh > 0 ? " + Ch" + String (midiCh) : " + MIDI"));
            outputButton.setTooltip ("Audio: " + audioOutName + " | Hardware MIDI Out: " + midiName
                                     + (midiCh > 0 ? " (Ch " + String (midiCh) + ")" : " (Original ch)"));
        }
        else
        {
            outputButton.setButtonText (String::fromUTF8 ("\xE2\x86\x92 ") + audioOutName);
            outputButton.setTooltip ("Track output: " + audioOutName + " - click to route");
        }

        for (auto& row : sendRows)
        {
            row.slider->setValue ((float) row.send.getProperty (ids::level, -6.0f),
                                  dontSendNotification);
            if (row.onButton != nullptr)
            {
                const bool on = (bool) row.send.getProperty (ids::on, true);
                const auto sendDest = model.getTrackById (row.send[ids::dest].toString());
                row.onButton->setButtonText (on ? powerOnGlyph() : powerOffGlyph());
                row.onButton->setTitle (String (on ? "Turn off" : "Turn on") + " the send to "
                                        + sendDest[ids::name].toString());
                row.onButton->setColour (TextButton::textColourOffId, on ? c::good : c::dim);
            }
        }
    }

    bool MixerView::ChannelStrip::wouldCreateCycle (const String& destId) const
    {
        // Walk the output chain from the candidate; if it leads back here,
        // routing to it would loop.
        const auto selfId = track[ids::id].toString();
        auto node = model.getTrackById (destId);
        for (int hops = 0; node.isValid() && hops < 256; ++hops)
        {
            if (node[ids::id].toString() == selfId)
                return true;
            node = model.getTrackById (ProjectModel::getTrackOutput (node));
        }
        return false;
    }

    void MixerView::ChannelStrip::showInputMenu()
    {
        const auto inputs = owner.getInputChannels != nullptr
                          ? owner.getInputChannels()
                          : std::vector<MixerView::InputChannelInfo>();
        const int currentFirst = ProjectModel::getTrackInputChannel (track);
        const int currentWidth = ProjectModel::getTrackInputChannels (track);
        const auto currentSource = ProjectModel::getTrackRecordSource (track);

        PopupMenu menu;
        menu.addSectionHeader ("Mono input");
        if (inputs.empty())
            menu.addItem (1, "No active device inputs", false, false);
        for (const auto& input : inputs)
        {
            const auto detail = input.name.isNotEmpty() ? " - " + input.name : String();
            menu.addItem (1000 + input.deviceChannel,
                          "Input " + String (input.deviceChannel + 1) + detail,
                          true, currentSource.isEmpty() && currentWidth == 1
                             && currentFirst == input.deviceChannel);
        }

        bool addedStereoHeader = false;
        for (size_t i = 0; i + 1 < inputs.size(); ++i)
        {
            const auto& left  = inputs[i];
            const auto& right = inputs[i + 1];
            if ((left.deviceChannel & 1) != 0
                || right.deviceChannel != left.deviceChannel + 1)
                continue;
            if (! addedStereoHeader)
            {
                menu.addSeparator();
                menu.addSectionHeader ("Stereo pair");
                addedStereoHeader = true;
            }
            menu.addItem (2000 + left.deviceChannel,
                          "Inputs " + String (left.deviceChannel + 1) + "/"
                              + String (right.deviceChannel + 1) + " - "
                              + left.name + " / " + right.name,
                          true, currentWidth == 2
                             && currentFirst == left.deviceChannel
                             && currentSource.isEmpty());
        }

        menu.addSeparator();
        menu.addSectionHeader ("Resample (stereo)");
        menu.addItem (3000, "Master output", true, currentSource == "master");
        std::vector<String> resampleIds;
        for (const auto source : model.tracks())
        {
            const auto kind = source[ids::kind].toString();
            if (source == track || (kind != "bus" && kind != "return"))
                continue;
            resampleIds.push_back (source[ids::id].toString());
            menu.addItem (3001 + (int) resampleIds.size() - 1,
                          source[ids::name].toString(), true,
                          currentSource == resampleIds.back());
        }

        menu.showMenuAsync (PopupMenu::Options().withTargetComponent (&inputButton),
            [this, safe = Component::SafePointer<ChannelStrip> (this),
             resampleIds] (int result)
            {
                if (safe == nullptr || result < 1000)
                    return;
                model.undo.beginNewTransaction ("Set recording input");
                if (result == 3000)
                    model.setTrackRecordSource (track, "master");
                else if (result >= 3001
                         && result < 3001 + (int) resampleIds.size())
                    model.setTrackRecordSource (track,
                                                resampleIds[(size_t) (result - 3001)]);
                else if (result >= 2000)
                    model.setTrackInput (track, result - 2000, 2);
                else
                    model.setTrackInput (track, result - 1000, 1);
                refreshFromModel();
            });
    }

    void MixerView::ChannelStrip::showOutputMenu()
    {
        // Build the routing choices fresh: Master, plus any bus/return that
        // wouldn't form a feedback loop.
        PopupMenu menu;
        const auto outId = ProjectModel::getTrackOutput (track);
        menu.addItem (1, String::fromUTF8 ("\xE2\x86\x92 Master"), true, outId.isEmpty());

        std::vector<String> ids;
        int itemId = 2;
        for (const auto other : model.tracks())
        {
            const auto kind = other[ids::kind].toString();
            if ((kind != "bus" && kind != "return") || other == track)
                continue;
            const auto otherId = other[ids::id].toString();
            if (wouldCreateCycle (otherId))
                continue;

            menu.addItem (itemId++, String::fromUTF8 ("\xE2\x86\x92 ") + other[ids::name].toString(),
                          true, otherId == outId);
            ids.push_back (otherId);
        }

        // VCA assignment shares this menu because it answers a neighbouring
        // question - where this track's LEVEL comes from, rather than where its
        // audio goes - and a second button would not fit on a compact strip.
        std::vector<String> vcaIds;
        if (track[ids::kind].toString() != "vca")
        {
            const auto curVca = ProjectModel::getTrackVca (track);
            bool anyVca = false;
            for (const auto other : model.tracks())
                if (other[ids::kind].toString() == "vca") { anyVca = true; break; }

            if (anyVca)
            {
                menu.addSeparator();
                menu.addSectionHeader ("VCA");
                menu.addItem (100, "None", true, curVca.isEmpty());
                int vid = 101;
                for (const auto other : model.tracks())
                {
                    if (other[ids::kind].toString() != "vca")
                        continue;
                    const auto oid = other[ids::id].toString();
                    menu.addItem (vid++, other[ids::name].toString(), true, oid == curVca);
                    vcaIds.push_back (oid);
                }
            }
        }

        std::vector<MixerView::MidiOutputInfo> midiOutputs;
        if (track[ids::kind].toString() == "midi")
        {
            if (owner.getMidiOutputs != nullptr)
                midiOutputs = owner.getMidiOutputs();
            const auto curMidiDev = ProjectModel::getTrackMidiOutDevice (track);
            const int  curMidiCh  = ProjectModel::getTrackMidiOutChannel (track);

            menu.addSeparator();
            menu.addSectionHeader ("Hardware MIDI Out");
            menu.addItem (200, "None", true, curMidiDev.isEmpty());
            bool foundSaved = curMidiDev.isEmpty();
            for (size_t i = 0; i < midiOutputs.size() && i < 90; ++i)
            {
                const bool selected = midiOutputs[i].identifier == curMidiDev;
                if (selected) foundSaved = true;
                menu.addItem (201 + (int) i, midiOutputs[i].name, true, selected);
            }
            if (! foundSaved)
                menu.addItem (299, curMidiDev + " (disconnected)", false, true);

            PopupMenu chMenu;
            chMenu.addItem (300, "Original (1-16)", true, curMidiCh == 0);
            for (int ch = 1; ch <= 16; ++ch)
                chMenu.addItem (300 + ch, "Channel " + String (ch), true, curMidiCh == ch);
            menu.addSubMenu ("MIDI Channel", chMenu, curMidiDev.isNotEmpty());
        }

        std::vector<String> editGroupIds;
        if (track[ids::kind].toString() == "audio" || track[ids::kind].toString() == "midi")
        {
            PopupMenu groupMenu;
            const auto curGroup = ProjectModel::getTrackEditGroup (track);
            groupMenu.addItem (400, "None (ungrouped)", true, curGroup.isEmpty());
            for (const auto eg : model.editGroups())
            {
                const auto gid = eg[ids::id].toString();
                editGroupIds.push_back (gid);
                const bool on = ProjectModel::isEditGroupEnabled (eg);
                groupMenu.addItem (401 + (int) editGroupIds.size() - 1,
                                   eg[ids::name].toString() + (on ? String() : String (" (suspended)")),
                                   true, curGroup == gid);
            }
            groupMenu.addSeparator();
            groupMenu.addItem (490, "New Edit & Comp Group");
            if (auto eg = model.getEditGroupById (curGroup); eg.isValid())
            {
                groupMenu.addSeparator();
                groupMenu.addItem (491, "Group Active (Enabled)", true,
                                   ProjectModel::isEditGroupEnabled (eg));
            }
            menu.addSeparator();
            menu.addSubMenu ("Edit & Comp Group", groupMenu);
        }

        menu.showMenuAsync (PopupMenu::Options().withTargetComponent (&outputButton),
            [safe = Component::SafePointer<ChannelStrip> (this), ids, vcaIds, midiOutputs, editGroupIds] (int result)
            {
                if (safe == nullptr || result == 0) return;

                if (result == 400 || (result >= 401 && result < 401 + (int) editGroupIds.size()))
                {
                    safe->model.undo.beginNewTransaction ("Assign edit group");
                    safe->model.setTrackEditGroup (safe->track,
                        result == 400 ? String() : editGroupIds[(size_t) (result - 401)]);
                    return;
                }
                if (result == 490)
                {
                    auto eg = safe->model.addEditGroup ({});
                    if (eg.isValid())
                        safe->model.setTrackEditGroup (safe->track, eg[ids::id].toString());
                    return;
                }
                if (result == 491)
                {
                    if (auto eg = safe->model.getEditGroupById (ProjectModel::getTrackEditGroup (safe->track)); eg.isValid())
                    {
                        safe->model.undo.beginNewTransaction ("Toggle edit group");
                        safe->model.setEditGroupEnabled (eg, ! ProjectModel::isEditGroupEnabled (eg));
                    }
                    return;
                }

                if (result >= 300 && result <= 316)
                {
                    const auto dev = ProjectModel::getTrackMidiOutDevice (safe->track);
                    if (dev.isNotEmpty())
                    {
                        safe->model.undo.beginNewTransaction ("External MIDI Channel");
                        safe->model.setTrackMidiOutput (safe->track, dev, result - 300);
                    }
                    return;
                }

                if (result >= 200 && result < 299)
                {
                    safe->model.undo.beginNewTransaction ("External MIDI Output");
                    if (result == 200)
                        safe->model.setTrackMidiOutput (safe->track, {}, 0);
                    else if ((size_t) (result - 201) < midiOutputs.size())
                        safe->model.setTrackMidiOutput (safe->track,
                            midiOutputs[(size_t) (result - 201)].identifier,
                            ProjectModel::getTrackMidiOutChannel (safe->track));
                    return;
                }

                if (result >= 100)
                {
                    safe->model.undo.beginNewTransaction ("VCA assignment");
                    safe->model.setTrackVca (safe->track, result == 100 ? String()
                                                                        : vcaIds[(size_t) (result - 101)]);
                    return;
                }

                safe->model.undo.beginNewTransaction ("Output");
                if (result == 1)
                    safe->model.setTrackOutput (safe->track, {});
                else if (result - 2 < (int) ids.size())
                    safe->model.setTrackOutput (safe->track, ids[(size_t) (result - 2)]);
            });
    }

    void MixerView::ChannelStrip::rebuildSendRows()
    {
        sendRows.clear();
        for (auto send : ProjectModel::getSends (track))
        {
            SendRow row;
            row.send = send;
            row.slider = std::make_unique<Slider>();
            row.slider->setSliderStyle (Slider::LinearHorizontal);
            row.slider->setTextBoxStyle (Slider::NoTextBox, true, 0, 0);
            row.slider->setRange (-60.0, 6.0, 0.1);
            row.slider->setValue ((float) send.getProperty (ids::level, -6.0f),
                                  dontSendNotification);
            auto dest = model.getTrackById (send[ids::dest].toString());
            // The compact strip keeps the destination and level in the
            // tooltip and the slider's popup rather than as permanent text -
            // a send row with three labels on it would be unreadable.
            row.slider->setTitle ("Send level to " + dest[ids::name].toString());
            row.slider->setTooltip ("Send -> " + dest[ids::name].toString()
                                    + "  (drag for level; the dot turns it off; pan and "
                                      "pre/post are in the track options)");
            row.slider->addMouseListener (this, false);   // right-click reaches mouseDown
            row.slider->textFromValueFunction = [] (double v) { return dbText ((float) v) + " dB"; };
            row.slider->setPopupDisplayEnabled (true, true, nullptr);

            auto sendCopy = send;
            row.slider->onDragStart   = [this] { model.undo.beginNewTransaction ("Send level"); };
            row.slider->onValueChange = [this, sendCopy]() mutable
            {
                for (auto& r : sendRows)
                    if (r.send == sendCopy)
                    {
                        model.setSendLevelDb (r.send, (float) r.slider->getValue());
                        maybeWriteAutomationRef ("send_" + r.send[ids::dest].toString(),
                                                 (float) r.slider->getValue());
                    }
                repaint();   // the level text lives in paintOverChildren
            };

            // On/off dot. Toggling a send off keeps its level, which dragging
            // to silence does not - and getting a level back by ear is a
            // needless job.
            row.onButton = std::make_unique<TextButton>();
            row.onButton->setClickingTogglesState (false);
            row.onButton->setColour (TextButton::buttonColourId, Colours::transparentBlack);
            row.onButton->setTooltip ("Turn this send on or off (keeps its level)");
            {
                const bool on = (bool) send.getProperty (ids::on, true);
                row.onButton->setButtonText (on ? powerOnGlyph() : powerOffGlyph());
                row.onButton->setTitle (String (on ? "Turn off" : "Turn on") + " the send to "
                                        + dest[ids::name].toString());
                row.onButton->setColour (TextButton::textColourOffId, on ? c::good : c::dim);
            }
            row.onButton->onClick = [this, sendCopy]() mutable
            {
                model.undo.beginNewTransaction ("Send on/off");
                model.setSendOn (sendCopy, ! (bool) sendCopy.getProperty (ids::on, true));
                refreshFromModel();
                repaint();
            };
            addAndMakeVisible (*row.onButton);

            addAndMakeVisible (*row.slider);
            sendRows.push_back (std::move (row));
        }
        applyStripVisibility();
    }

    void MixerView::ChannelStrip::applyStripVisibility()
    {
        if (folderStrip)
        {
            nameLabel.setVisible (true);
            collapseButton.setVisible (true);
            resized();
            repaint();
            return;
        }
        outputButton.setVisible (true);
        for (auto& row : sendRows)
        {
            if (row.slider != nullptr) row.slider->setVisible (true);
            if (row.onButton != nullptr) row.onButton->setVisible (true);
        }
        resized();
        repaint();
    }

    // Text over the send sliders. A send row is as tall as any other control,
    // which leaves a line above the slider's track for where the send goes
    // (and its pan when not centred - a column of "C"s would be noise) and a
    // line below it for the level, both clear of the thumb.
    void MixerView::ChannelStrip::paintOverChildren (Graphics& g)
    {
        g.setFont (theme::type::caption());
        constexpr float line = 13.0f;
        for (const auto& row : sendRows)
        {
            if (row.slider == nullptr || ! row.slider->isVisible())
                continue;

            const bool on = (bool) row.send.getProperty (ids::on, true);
            const float level = (float) row.send.getProperty (ids::level, -6.0f);
            const auto bounds = row.slider->getBounds().toFloat().reduced (2.0f, 0.0f);

            juce::String dest = model.getTrackById (row.send[ids::dest].toString())[ids::name].toString();
            const float pan = (float) row.send.getProperty (ids::pan, 0.0f);
            if (std::abs (pan) > 0.005f)
                dest << " " << (pan < 0.0f ? "L" : "R") << juce::roundToInt (std::abs (pan) * 100.0f);
            g.setColour (on ? c::dim : c::faint);
            g.drawText (dest, bounds.withHeight (line), Justification::centredLeft, true);

            g.setColour ((on ? c::text : c::faint).withAlpha (0.85f));
            g.drawText (dbText (level) + " dB", bounds.withTop (bounds.getBottom() - line),
                        Justification::centredLeft, false);
        }
    }

    // Everything about a send that does not fit on the compact strip.
    void MixerView::ChannelStrip::showSendMenu (juce::ValueTree send)
    {
        auto dest = model.getTrackById (send[ids::dest].toString());
        const bool pre = send[ids::prePost].toString() == "pre";
        const float pan = (float) send.getProperty (ids::pan, 0.0f);

        PopupMenu m;
        m.addSectionHeader ("Send -> " + dest[ids::name].toString());
        m.addItem (1, "Pre-fader",  true, pre);
        m.addItem (2, "Post-fader", true, ! pre);
        m.addSeparator();
        m.addSectionHeader ("Pan");
        m.addItem (3, "Hard left",  true, pan <= -0.99f);
        m.addItem (4, "Half left",  true, std::abs (pan + 0.5f) < 0.01f);
        m.addItem (5, "Centre",     true, std::abs (pan) < 0.005f);
        m.addItem (6, "Half right", true, std::abs (pan - 0.5f) < 0.01f);
        m.addItem (7, "Hard right", true, pan >= 0.99f);
        m.addSeparator();
        m.addItem (8, "Remove send");

        m.showMenuAsync (PopupMenu::Options().withTargetComponent (this),
            [this, send, safe = Component::SafePointer<ChannelStrip> (this)] (int r) mutable
            {
                if (safe == nullptr || r <= 0) return;
                model.undo.beginNewTransaction (r == 8 ? "Remove send" : "Send");
                switch (r)
                {
                    case 1: model.setSendPreFader (send, true);  break;
                    case 2: model.setSendPreFader (send, false); break;
                    case 3: model.setSendPan (send, -1.0f);  break;
                    case 4: model.setSendPan (send, -0.5f);  break;
                    case 5: model.setSendPan (send,  0.0f);  break;
                    case 6: model.setSendPan (send,  0.5f);  break;
                    case 7: model.setSendPan (send,  1.0f);  break;
                    case 8: model.removeSend (send);         return;   // rows rebuild on the tree change
                    default: break;
                }
                repaint();
            });
    }

    void MixerView::ChannelStrip::mouseDown (const MouseEvent& e)
    {
        if (owner.onSelectTrack) owner.onSelectTrack (track);

        // Alt on the S button means solo-safe; the flag is read back in
        // soloButton.onClick, which fires straight after this.
        if (e.eventComponent == &soloButton && e.mods.isAltDown())
            soloSafeClickPending = true;

        if (! e.mods.isPopupMenu())
            return;

        // A right-click is a shortcut to the part of the options that belongs
        // to what was clicked. Every one of these is also in the strip's
        // options, which the chip beside the name opens.
        if (folderStrip)
        {
            showFolderMenu (this);
            return;
        }
        if (e.eventComponent == &soloButton)
        {
            showListenMenu (&soloButton);
            return;
        }
        if (e.eventComponent == &panKnob || e.eventComponent == &panRightKnob)
        {
            showPanModeMenu (e.eventComponent);
            return;
        }
        for (auto& row : sendRows)
            if (row.slider != nullptr && e.eventComponent == row.slider.get())
            {
                showSendMenu (row.send);
                return;
            }
        if (e.eventComponent == &instrumentButton)
        {
            showInstrumentMenu();
            return;
        }

        showStripMenu (this);
    }

    void MixerView::ChannelStrip::showFolderMenu (Component* target)
    {
        PopupMenu menu;
        menu.addSectionHeader (track[ids::name].toString());
        menu.addItem (1, "Rename");
        menu.addItem (3, owner.isBusCollapsed (track[ids::id].toString()) ? "Expand folder"
                                                                           : "Collapse folder");

        PopupMenu parentMenu;
        std::vector<String> folderIds;
        const auto current = ProjectModel::getTrackFolder (track);
        parentMenu.addItem (100, "Top level (no folder)", true, current.isEmpty());
        for (const auto candidate : model.tracks())
            if (candidate[ids::kind].toString() == "folder" && candidate != track)
            {
                const auto id = candidate[ids::id].toString();
                folderIds.push_back (id);
                parentMenu.addItem (101 + (int) folderIds.size() - 1,
                                    candidate[ids::name].toString(),
                                    model.canSetTrackFolder (track, id), current == id);
            }
        menu.addSubMenu ("Place in folder", parentMenu);
        menu.addSeparator();
        menu.addItem (2, String::fromUTF8 ("Delete folder\xE2\x80\xA6"),
                      model.tracks().getNumChildren() > 1);
        menu.showMenuAsync (PopupMenu::Options().withTargetComponent (target),
            [this, folderIds, safe = Component::SafePointer<ChannelStrip> (this)] (int result)
            {
                if (safe == nullptr || result <= 0)
                    return;
                if (result == 1)
                {
                    nameLabel.showEditor();
                    return;
                }
                if (result == 2)
                {
                    if (owner.onDeleteTrack) owner.onDeleteTrack (track);
                    return;
                }
                if (result == 3)
                {
                    owner.toggleBusCollapse (track[ids::id].toString());
                    return;
                }
                if (result == 100
                    || (result >= 101 && result < 101 + (int) folderIds.size()))
                {
                    model.undo.beginNewTransaction ("Move folder");
                    model.setTrackFolder (track, result == 100 ? String()
                        : folderIds[(size_t) (result - 101)]);
                }
            });
    }

    // The two listen modes that are not a plain solo.
    void MixerView::ChannelStrip::applyListenChoice (int choice)
    {
        model.undo.beginNewTransaction ("Listen mode");
        if (choice == 1)      model.setTrackPfl (track, false);
        else if (choice == 2) model.setTrackPfl (track, true);
        else                  model.setTrackSoloSafe (track, ! ProjectModel::getTrackSoloSafe (track));
        refreshFromModel();
    }

    void MixerView::ChannelStrip::showListenMenu (Component* target)
    {
        const bool pfl = ProjectModel::getTrackPfl (track);
        PopupMenu m;
        m.addSectionHeader ("Listen");
        m.addItem (1, "Solo (after fader)", true, ! pfl);
        m.addItem (2, "PFL (before fader)", true, pfl);
        m.addSeparator();
        m.addItem (3, "Solo-safe (stay up when others solo)", true,
                   ProjectModel::getTrackSoloSafe (track));
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (target),
            [safe = Component::SafePointer<ChannelStrip> (this)] (int r)
            {
                if (safe != nullptr && r > 0)
                    safe->applyListenChoice (r);
            });
    }

    // How pan treats a STEREO source. Mono material sounds the same either
    // way, which is why this is a menu rather than a control on the strip.
    void MixerView::ChannelStrip::applyPanModeChoice (int choice)
    {
        model.undo.beginNewTransaction ("Pan mode");
        model.setTrackPanMode (
            track, choice == 2 ? ProjectModel::TrackPanMode::stereo
                 : choice == 3 ? ProjectModel::TrackPanMode::dual
                               : ProjectModel::TrackPanMode::balance);
        latchPan = latchPanRight = false;
        refreshFromModel();   // visibility + engine rebuild ride the model
        resized();
    }

    void MixerView::ChannelStrip::showPanModeMenu (Component* target)
    {
        using PM = ProjectModel::TrackPanMode;
        const auto mode = ProjectModel::getTrackPanMode (track);
        PopupMenu m;
        m.addSectionHeader ("Pan mode");
        m.addItem (1, "Balance - turn one side down", true, mode == PM::balance);
        m.addItem (2, "Stereo - move the whole image", true, mode == PM::stereo);
        m.addItem (3, "Dual - position L/R independently", true, mode == PM::dual);
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (target),
            [safe = Component::SafePointer<ChannelStrip> (this)] (int r)
            {
                if (safe != nullptr && r > 0)
                    safe->applyPanModeChoice (r);
            });
    }

    void MixerView::ChannelStrip::mouseDrag (const MouseEvent& e)
    {
        if (! e.mods.isLeftButtonDown() || e.getDistanceFromDragStart() < 8)
            return;
        if (auto* c = DragAndDropContainer::findParentDragContainerFor (this))
            if (! c->isDragAndDropActive())
                c->startDragging (track[ids::id].toString(), this);
    }

    void MixerView::ChannelStrip::mouseDoubleClick (const MouseEvent& e)
    {
        // The name label passes clicks through to the strip; open its inline
        // editor when the double-click lands on it. Commit is nameLabel.onTextChange.
        if (nameLabel.getBounds().contains (e.getPosition()))
            nameLabel.showEditor();
    }

    bool MixerView::ChannelStrip::isInterestedInDragSource (const SourceDetails& d)
    {
        const auto desc = d.description.toString();
        const auto kind = track[ids::kind].toString();
        if (desc.startsWith ("preset:"))
            return kind != "folder";   // folders never own audio/MIDI processors

        if (kind == "folder")
        {
            const auto dragged = model.getTrackById (desc);
            return dragged.isValid() && model.canSetTrackFolder (dragged,
                                                                 track[ids::id].toString());
        }
        if (kind == "bus" || kind == "return")
            return desc.isNotEmpty() && desc != track[ids::id].toString();
        return false;
    }

    void MixerView::ChannelStrip::itemDragEnter (const SourceDetails&) { dragHover = true;  repaint(); }
    void MixerView::ChannelStrip::itemDragExit  (const SourceDetails&) { dragHover = false; repaint(); }

    void MixerView::ChannelStrip::itemDropped (const SourceDetails& d)
    {
        dragHover = false;
        repaint();

        const auto desc = d.description.toString();
        if (desc.startsWith ("preset:"))
        {
            if (owner.onLoadPreset)
                owner.onLoadPreset (track, File (desc.fromFirstOccurrenceOf ("preset:", false, false)));
            return;
        }

        auto dragged = model.tracks().getChildWithProperty (ids::id, desc);
        if (dragged.isValid() && dragged != track)
        {
            if (folderStrip)
            {
                model.undo.beginNewTransaction ("Move track into folder");
                model.setTrackFolder (dragged, track[ids::id].toString());
            }
            else
            {
                model.undo.beginNewTransaction ("Route to bus");
                model.setTrackOutput (dragged, track[ids::id].toString());
            }
        }
    }

    void MixerView::ChannelStrip::showHighPassMenu()
    {
        const float cur = ProjectModel::getTrackHighPassHz (track);
        // The cutoffs people actually use: room rumble, then progressively
        // clearing a source out of the low end it does not belong in.
        static const int kCuts[] = { 40, 60, 80, 100, 120, 160, 250 };

        PopupMenu m;
        m.addSectionHeader ("Input high-pass");
        m.addItem (1, "Off", true, cur <= 0.0f);
        m.addSeparator();
        for (int i = 0; i < 7; ++i)
            m.addItem (2 + i, String (kCuts[i]) + " Hz", true,
                       roundToInt (cur) == kCuts[i]);

        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&hpButton),
            [this, safe = Component::SafePointer<ChannelStrip> (this)] (int r)
            {
                if (safe == nullptr || r <= 0) return;
                model.undo.beginNewTransaction ("Input high-pass");
                model.setTrackHighPassHz (track, r == 1 ? 0.0f : (float) kCuts[r - 2]);
                safe->refreshFromModel();
            });
    }

    // Returns and buses this track could send to: not itself, not one it
    // already sends to, and not one that would feed back into it.
    std::vector<ValueTree> MixerView::ChannelStrip::addableSendTargets() const
    {
        std::vector<ValueTree> targets;
        for (const auto other : model.tracks())
        {
            const auto kind = other[ids::kind].toString();
            if ((kind != "return" && kind != "bus") || other == track)
                continue;
            const auto otherId = other[ids::id].toString();
            if (wouldCreateCycle (otherId))
                continue;
            if (ProjectModel::getSends (track).getChildWithProperty (ids::dest, otherId).isValid())
                continue;   // already sending there
            targets.push_back (other);
        }
        return targets;
    }

    void MixerView::ChannelStrip::showAddSendMenu()
    {
        const auto targets = addableSendTargets();
        PopupMenu menu;
        menu.addSectionHeader ("Send to");
        if (targets.empty())
            menu.addItem (1, "Add a return track or a bus first", false);
        for (size_t i = 0; i < targets.size(); ++i)
            menu.addItem (1000 + (int) i, targets[i][ids::name].toString());

        menu.showMenuAsync (PopupMenu::Options().withTargetComponent (&addSendButton),
            [targets, safe = Component::SafePointer<ChannelStrip> (this)] (int result)
            {
                if (safe == nullptr || result < 1000 || result >= 1000 + (int) targets.size())
                    return;
                safe->model.undo.beginNewTransaction ("Add send");
                safe->model.addSend (safe->track, targets[(size_t) (result - 1000)][ids::id].toString());
            });
    }

    void MixerView::ChannelStrip::showStripMenu (Component* target)
    {
        const auto kind = track[ids::kind].toString();
        PopupMenu menu;
        menu.addSectionHeader (track[ids::name].toString());
        menu.addItem (1, "Rename");
        if (kind == "bus" || kind == "return")
            menu.addItem (2, owner.isBusCollapsed (track[ids::id].toString()) ? "Expand group"
                                                                              : "Collapse group");

        {
            const bool pfl = ProjectModel::getTrackPfl (track);
            PopupMenu listen;
            listen.addItem (11, "Solo (after fader)", true, ! pfl);
            listen.addItem (12, "PFL (before fader)", true, pfl);
            listen.addSeparator();
            listen.addItem (13, "Solo-safe (stay up when others solo)", true,
                            ProjectModel::getTrackSoloSafe (track));
            menu.addSubMenu ("Listen", listen);
        }
        {
            using PM = ProjectModel::TrackPanMode;
            const auto mode = ProjectModel::getTrackPanMode (track);
            PopupMenu pan;
            pan.addItem (21, "Balance - turn one side down", true, mode == PM::balance);
            pan.addItem (22, "Stereo - move the whole image", true, mode == PM::stereo);
            pan.addItem (23, "Dual - position L/R independently", true, mode == PM::dual);
            menu.addSubMenu ("Pan mode", pan);
        }
        {
            // The same resets a double-click on each control gives.
            PopupMenu reset;
            reset.addItem (31, "Volume to 0 dB");
            reset.addItem (32, "Pan to its default");
            reset.addItem (33, "Input trim to 0 dB");
            menu.addSubMenu ("Reset", reset);
        }
        if (kind == "midi")
        {
            // What a right-click on the instrument slot offers.
            const auto instrument = ProjectModel::getInstrument (track);
            PopupMenu slot;
            if (! instrument.isValid())
                slot.addItem (41, "Choose instrument...");
            else
            {
                slot.addItem (42, "Open editor");
                slot.addItem (41, "Replace instrument...");
                slot.addItem (43, "Bypass", true, ! (bool) instrument.getProperty (ids::enabled, true));
                slot.addSeparator();
                slot.addItem (44, "Remove instrument");
            }
            menu.addSubMenu ("Instrument", slot);
        }
        menu.addSeparator();

        // Add a send to any return (or bus) that wouldn't loop.
        PopupMenu addMenu;
        std::vector<String> addIds;
        for (const auto& other : addableSendTargets())
        {
            addMenu.addItem (1000 + (int) addIds.size(), other[ids::name].toString());
            addIds.push_back (other[ids::id].toString());
        }
        menu.addSubMenu ("Add send to...", addMenu, addMenu.getNumItems() > 0);

        // Manage existing sends.
        static constexpr int sendBase = 2000, perSend = 20;
        auto sends = ProjectModel::getSends (track);
        for (int i = 0; i < sends.getNumChildren(); ++i)
        {
            auto send = sends.getChild (i);
            auto dest = model.getTrackById (send[ids::dest].toString());
            const auto destName = dest[ids::name].toString();
            const bool pre = send[ids::prePost].toString() == "pre";
            const bool on  = (bool) send.getProperty (ids::on, true);
            const float pan = (float) send.getProperty (ids::pan, 0.0f);
            const int base = sendBase + i * perSend;

            PopupMenu sub;
            sub.addItem (base + 1, "On", true, on);
            sub.addItem (base + 2, "Pre-fader", true, pre);
            sub.addSeparator();
            sub.addSectionHeader ("Pan");
            sub.addItem (base + 4, "Hard left",  true, pan <= -0.99f);
            sub.addItem (base + 5, "Half left",  true, std::abs (pan + 0.5f) < 0.01f);
            sub.addItem (base + 6, "Centre",     true, std::abs (pan) < 0.005f);
            sub.addItem (base + 7, "Half right", true, std::abs (pan - 0.5f) < 0.01f);
            sub.addItem (base + 8, "Hard right", true, pan >= 0.99f);
            sub.addSeparator();
            sub.addItem (base + 3, "Remove");
            menu.addSubMenu ("Send -> " + destName, sub);
        }

        menu.addSeparator();
        menu.addItem (901, juce::String::fromUTF8 ("Save channel strip\xE2\x80\xA6"));
        menu.addItem (902, juce::String::fromUTF8 ("Load channel strip\xE2\x80\xA6"));
        // The mod matrix existed but was only reachable from the timeline,
        // which is an odd place to look for a mixer feature.
        menu.addItem (903, juce::String::fromUTF8 ("Modulation\xE2\x80\xA6"));
        menu.addSeparator();
        menu.addItem (900, juce::String::fromUTF8 ("Delete track\xE2\x80\xA6"),
                      model.tracks().getNumChildren() > 1);

        menu.showMenuAsync (PopupMenu::Options().withTargetComponent (target),
            [this, addIds, safe = Component::SafePointer<ChannelStrip> (this)] (int result)
            {
                if (safe == nullptr || result <= 0)
                    return;
                if (result == 1) { nameLabel.showEditor(); return; }
                if (result == 2) { owner.toggleBusCollapse (track[ids::id].toString()); return; }
                if (result >= 11 && result <= 13) { applyListenChoice (result - 10); return; }
                if (result >= 21 && result <= 23) { applyPanModeChoice (result - 20); return; }
                if (result >= 31 && result <= 33)
                {
                    // Through the controls themselves, so the model, the
                    // readout and automation writing all follow as they do
                    // for a double-click.
                    model.undo.beginNewTransaction ("Reset");
                    if (result == 31)
                        fader.setValue (fader.getDoubleClickReturnValue(), sendNotificationSync);
                    else if (result == 32)
                    {
                        panKnob.setValue (panKnob.getDoubleClickReturnValue(), sendNotificationSync);
                        if (ProjectModel::getTrackDualPan (track))
                            panRightKnob.setValue (panRightKnob.getDoubleClickReturnValue(),
                                                   sendNotificationSync);
                    }
                    else
                        trimKnob.setValue (trimKnob.getDoubleClickReturnValue(), sendNotificationSync);
                    return;
                }
                if (result >= 41 && result <= 44)
                {
                    const auto instrument = ProjectModel::getInstrument (track);
                    if (result == 41)
                    {
                        if (owner.onChooseInstrument) owner.onChooseInstrument (track);
                    }
                    else if (! instrument.isValid())
                        return;
                    else if (result == 42)
                    {
                        if (owner.onOpenPluginEditor) owner.onOpenPluginEditor (instrument[ids::id].toString());
                    }
                    else
                    {
                        model.undo.beginNewTransaction (result == 44 ? "Remove instrument" : "Bypass instrument");
                        if (result == 43)
                            model.setPluginEnabled (instrument, ! (bool) instrument.getProperty (ids::enabled, true));
                        else
                            model.removePlugin (instrument);
                        refreshDeviceButtons();
                        refreshInstrumentButton();
                        resized();
                    }
                    return;
                }
                if (result == 900) { if (owner.onDeleteTrack)      owner.onDeleteTrack (track);      return; }
                if (result == 901) { if (owner.onSaveStripPreset) owner.onSaveStripPreset (track); return; }
                if (result == 902) { if (owner.onLoadStripPreset) owner.onLoadStripPreset (track); return; }
                if (result == 903) { if (owner.onOpenModulation)  owner.onOpenModulation (track);  return; }
                if (result >= 1000 && result < 1000 + (int) addIds.size())
                {
                    model.undo.beginNewTransaction ("Add send");
                    model.addSend (track, addIds[(size_t) (result - 1000)]);
                    return;
                }
                if (result >= sendBase)
                {
                    const int sendIx = (result - sendBase) / perSend;
                    const int action = (result - sendBase) % perSend;
                    auto send = ProjectModel::getSends (track).getChild (sendIx);
                    if (! send.isValid())
                        return;

                    model.undo.beginNewTransaction ("Edit send");
                    switch (action)
                    {
                        case 1: model.setSendOn (send, ! (bool) send.getProperty (ids::on, true)); break;
                        case 2: model.setSendPreFader (send, send[ids::prePost].toString() != "pre"); break;
                        case 3: model.removeSend (send); break;
                        case 4: model.setSendPan (send, -1.0f); break;
                        case 5: model.setSendPan (send, -0.5f); break;
                        case 6: model.setSendPan (send,  0.0f); break;
                        case 7: model.setSendPan (send,  0.5f); break;
                        case 8: model.setSendPan (send,  1.0f); break;
                        default: break;
                    }
                    repaint();
                }
            });
    }

    // What kind of track this is, drawn in its tint inside the options chip.
    // When eight strips are named "Audio 3", the kind is what you look for.
    void MixerView::ChannelStrip::paintKindGlyph (Graphics& g, Rectangle<float> box) const
    {
        const auto kind = track[ids::kind].toString();
        const float u = box.getWidth() / 10.0f;   // drawn on a 10 x 10 grid
        g.setColour (kindTint (track));

        if (kind == "midi")
        {
            // Two mini piano keys.
            g.fillRect (box.getX(), box.getY(), 3.5f * u, box.getHeight());
            g.fillRect (box.getX() + 5.0f * u, box.getY(), 3.5f * u, box.getHeight());
        }
        else if (kind == "return")
        {
            // A return arrow: a stem turning back on itself.
            Path p;
            p.startNewSubPath (box.getRight(), box.getY() + 2.0f * u);
            p.lineTo (box.getX() + 3.0f * u, box.getY() + 2.0f * u);
            p.lineTo (box.getX() + 3.0f * u, box.getBottom());
            g.strokePath (p, PathStrokeType (1.6f * u));
            Path head;
            head.addTriangle (box.getX(), box.getBottom() - 3.0f * u,
                              box.getX() + 6.0f * u, box.getBottom() - 3.0f * u,
                              box.getX() + 3.0f * u, box.getBottom() + 1.0f * u);
            g.fillPath (head);
        }
        else if (kind == "bus" || kind == "vca")
        {
            // Several signals gathered into one: three lines of equal weight.
            for (int i = 0; i < 3; ++i)
                g.fillRoundedRectangle (box.getX(), box.getY() + (1.0f + (float) i * 3.2f) * u,
                                        box.getWidth(), 1.8f * u, 0.9f * u);
        }
        else if (kind == "folder")
        {
            // A folder: a tab over a body.
            g.fillRoundedRectangle (box.getX(), box.getY() + 1.0f * u, 4.5f * u, 2.5f * u, 1.0f * u);
            g.fillRoundedRectangle (box.getX(), box.getY() + 2.5f * u, box.getWidth(), 6.5f * u, 1.2f * u);
        }
        else
        {
            // Audio: a small waveform, three bars of differing height.
            static const float h[] = { 0.5f, 1.0f, 0.7f };
            for (int i = 0; i < 3; ++i)
            {
                const float bh = box.getHeight() * h[i];
                g.fillRect (box.getX() + (float) i * 4.0f * u,
                            box.getCentreY() - bh * 0.5f, 2.5f * u, bh);
            }
        }
    }

    void MixerView::ChannelStrip::paint (Graphics& g)
    {
        auto card = getLocalBounds().toFloat().reduced (1.5f);

        // Flat card; the selected strip is raised one surface step with a
        // firmer hairline rather than outlined in the accent colour.
        const bool selected = owner.isTrackSelected (track);
        g.setColour (selected ? c::surface3 : c::surface2);
        g.fillRoundedRectangle (card, theme::radius::md);
        g.setColour (selected ? c::line.brighter (0.25f) : c::lineSoft);
        g.drawRoundedRectangle (card, theme::radius::md, 1.0f);

        // A slim cap in the track colour, so a bank of strips scans by colour.
        const auto tint = kindTint (track);
        g.setColour (tint.withAlpha (0.9f));
        g.fillRoundedRectangle (card.getX() + 6.0f, card.getY() + 1.0f,
                                card.getWidth() - 12.0f, 2.0f, 1.0f);

        if (folderStrip)
        {
            g.setColour (kindTint (track).withAlpha (0.10f));
            g.fillRoundedRectangle (card, theme::radius::sm);
            g.setColour (kindTint (track).withAlpha (0.65f));
            g.fillRoundedRectangle (card.getX(), card.getY(), 3.0f, card.getHeight(), 1.5f);
        }

        // Solo-safe cue: a bar under the S button. Solo-safe is invisible
        // otherwise, and an invisible routing exception is one you will blame
        // the engine for later.
        if (ProjectModel::getTrackSoloSafe (track) && soloButton.isVisible())
        {
            auto b = soloButton.getBounds().toFloat();
            g.setColour (c::good);
            g.fillRoundedRectangle (b.getX(), b.getBottom() - 2.0f, b.getWidth(), 2.0f, 1.0f);
        }

        // Pill backgrounds group each send row visually (the sliders paint on top).
        g.setColour (c::surface3.withAlpha (0.35f));
        for (const auto& row : sendRows)
            if (row.slider != nullptr && row.slider->isVisible())
                g.fillRoundedRectangle (row.slider->getBounds().toFloat(), theme::radius::sm);

        if (dragHover)   // a strip is being dragged onto this bus
        {
            // A real glow, not just a thin outline: soft outer halo + crisp ring.
            auto hoverCard = getLocalBounds().toFloat().reduced (1.5f);
            g.setColour (c::accent.withAlpha (0.25f));
            g.drawRoundedRectangle (hoverCard.expanded (2.0f), theme::radius::sm + 2.0f, 4.0f);
            g.setColour (c::accent);
            g.drawRoundedRectangle (hoverCard, theme::radius::sm, 2.5f);
            g.setColour (c::accent.withAlpha (0.08f));
            g.fillRoundedRectangle (hoverCard, theme::radius::sm);
        }
    }

    void MixerView::ChannelStrip::resized()
    {
        namespace ml = mixer_layout;
        auto r = getLocalBounds().reduced (ml::padding);

        // The options chip and the name head every strip.
        {
            auto nameRow = r.removeFromTop (ml::control);
            optionsButton.setBounds (nameRow.removeFromLeft (ml::control));
            nameRow.removeFromLeft (ml::gap);
            nameLabel.setBounds (nameRow);
            r.removeFromTop (ml::gap);
        }

        if (folderStrip)
        {
            collapseButton.setBounds (r.removeFromTop (ml::control));
            return;
        }

        // Which sections fit at this height. The fader and meter keep
        // whatever the sections leave.
        const auto kind = track[ids::kind].toString();
        ml::ChannelRequest request;
        request.height          = getHeight();
        request.sendCount       = (int) sendRows.size();
        request.hasFx           = kind != "vca";
        request.hasInstrument   = kind == "midi";
        request.hasInput        = kind == "audio";
        request.wantSends       = owner.showsSends();
        request.wantInputOutput = owner.showsInputOutput();
        const auto plan = ml::planChannel (request);

        const bool hasArm      = kind == "audio" || kind == "midi";
        const bool hasCollapse = kind == "bus" || kind == "return";
        const bool dualPan     = ProjectModel::getTrackDualPan (track);

        for (auto* component : std::array<Component*, 4> {
                 &trimKnob, &trimCaption, &polarityButton, &hpButton })
            component->setVisible (plan.inputStage);
        panKnob.setVisible (plan.pan);
        panCaption.setVisible (plan.pan);
        panRightKnob.setVisible (plan.pan && dualPan);
        for (auto& row : sendRows)
        {
            if (row.slider != nullptr)   row.slider->setVisible (plan.sends);
            if (row.onButton != nullptr) row.onButton->setVisible (plan.sends);
        }
        addSendButton.setVisible (plan.sends);
        inputButton.setVisible (plan.routing && request.hasInput);
        outputButton.setVisible (plan.routing);
        instrumentButton.setVisible (plan.instrument);
        fxButton.setVisible (plan.fx);
        dbReadout.setVisible (plan.readout);
        writeButton.setVisible (plan.secondRow);
        armButton.setVisible (plan.secondRow && hasArm);
        collapseButton.setVisible (plan.secondRow && hasCollapse);

        const auto nextRow = [&r] { auto line = r.removeFromTop (ml::control);
                                    r.removeFromTop (ml::gap);
                                    return line; };
        const auto rowAbove = [&r] { auto line = r.removeFromBottom (ml::control);
                                     r.removeFromBottom (ml::gap);
                                     return line; };
        constexpr int captionWidth = 30;

        // Top down, in signal order: what happens before the inserts, then
        // pan, then the sends.
        if (plan.inputStage)
        {
            auto line = nextRow();
            polarityButton.setBounds (line.removeFromRight (ml::control));
            line.removeFromRight (ml::gap);
            hpButton.setBounds (line);   // shows the cutoff once set: room for "250" too

            line = nextRow();
            trimCaption.setBounds (line.removeFromLeft (captionWidth));
            trimKnob.setBounds (line.withSizeKeepingCentre (ml::control, ml::control));
        }
        if (plan.pan)
        {
            auto line = nextRow();
            panCaption.setBounds (line.removeFromLeft (captionWidth));
            if (dualPan)
            {
                panKnob.setBounds (line.removeFromLeft (line.getWidth() / 2)
                                       .withSizeKeepingCentre (ml::control, ml::control));
                panRightKnob.setBounds (line.withSizeKeepingCentre (ml::control, ml::control));
            }
            else
                panKnob.setBounds (line.withSizeKeepingCentre (ml::control, ml::control));
        }
        if (plan.sends)
        {
            for (auto& row : sendRows)
            {
                auto line = nextRow();
                if (row.onButton != nullptr)
                {
                    row.onButton->setBounds (line.removeFromLeft (ml::control));
                    line.removeFromLeft (ml::gap);
                }
                row.slider->setBounds (line);
            }
            addSendButton.setBounds (nextRow());
        }

        // Bottom up: where the signal goes, the buttons, the devices, the
        // level in numbers.
        if (plan.routing)
        {
            outputButton.setBounds (rowAbove());
            if (request.hasInput)
                inputButton.setBounds (rowAbove());
        }
        const auto halves = [] (Rectangle<int> line, Component& left, Component& right)
        {
            left.setBounds (line.removeFromLeft ((line.getWidth() - ml::gap) / 2));
            line.removeFromLeft (ml::gap);
            right.setBounds (line);
        };
        if (plan.secondRow)
        {
            // Record arm (or a group's collapse button) beside the automation
            // mode. A track with neither gives the mode the whole row.
            auto line = rowAbove();
            if (hasArm)           halves (line, armButton, writeButton);
            else if (hasCollapse) halves (line, collapseButton, writeButton);
            else                  writeButton.setBounds (line);
            if (hasCollapse)
                collapseButton.setButtonText (owner.isBusCollapsed (track[ids::id].toString()) ? "+" : "-");
        }
        halves (rowAbove(), muteButton, soloButton);
        if (plan.fx)
            fxButton.setBounds (rowAbove());
        if (plan.instrument)
            instrumentButton.setBounds (rowAbove());
        if (plan.readout)
        {
            dbReadout.setBounds (r.removeFromBottom (ml::readoutRow - ml::gap));
            r.removeFromBottom (ml::gap);
        }

        // 12 px of bar + 20 px of labelled ruler. The fader keeps the rest of
        // the width, which is plenty for a vertical slider; a meter you
        // cannot read against a scale is just a mood light.
        meter.setBounds (r.removeFromRight (32));
        fader.setBounds (r);
    }

    // ── MixerView ───────────────────────────────────────────────────────────────
    MixerView::MixerView (ProjectModel& m) : model (m)
    {
        model.state.addListener (this);

        stripViewport.setViewedComponent (&stripLane, false);
        stripViewport.setScrollBarsShown (false, true);   // sideways, only when needed
        stripViewport.setScrollBarThickness (14);
        stripLane.paintBehind = [this] (Graphics& g) { paintGroupBands (g); };
        addAndMakeVisible (stripViewport);

        addAndMakeVisible (addTrackButton);
        addTrackButton.setTooltip ("Add a track: audio, MIDI, folder, group bus or return");
        addTrackButton.onClick = [this]
        {
            PopupMenu menu;
            menu.addItem (1, "Audio track");
            menu.addItem (2, "MIDI track");
            menu.addItem (3, "Group bus");
            menu.addItem (4, "Return track");
            menu.addItem (5, "VCA");
            menu.addItem (6, "Folder (organisation only)");
            menu.showMenuAsync (PopupMenu::Options().withTargetComponent (&addTrackButton),
                [this] (int result)
                {
                    if (result == 0 || ! onAddTrack) return;
                    onAddTrack (result == 1 ? "audio" : result == 2 ? "midi"
                              : result == 3 ? "bus" : result == 4 ? "return"
                              : result == 5 ? "vca" : "folder");
                });
        };

        addAndMakeVisible (automationModeButton);
        // The mode now lives per channel (the A button on each strip/master).
        // This one sets them all at once, which is what the old global switch was
        // really being used for - "put the whole mix in Latch for this pass".
        automationModeButton.setTooltip ("Set the automation mode on every track and the master");
        automationModeButton.onClick = [this]
        {
            using AM = ProjectModel::AutoMode;
            PopupMenu menu;
            menu.addSectionHeader ("Set every track to");
            menu.addItem (1, "Off");
            menu.addItem (2, "Read");
            menu.addItem (3, "Touch");
            menu.addItem (4, "Latch");
            menu.addItem (5, "Write");
            menu.addItem (6, "Trim");
            menu.showMenuAsync (PopupMenu::Options().withTargetComponent (&automationModeButton),
                [this] (int r)
                {
                    if (r <= 0) return;
                    model.undo.beginNewTransaction ("Automation mode (all channels)");
                    for (auto t : model.tracks())
                        model.setTrackAutoMode (t, static_cast<AM> (r - 1));
                    model.setMasterAutoMode (static_cast<AM> (r - 1));
                });
        };

        addAndMakeVisible (metersButton);
        metersButton.setTooltip ("Choose whether the meters show each track before or after its fader");
        metersButton.onClick = [this] { showMeterMenu(); };

        for (auto* toggle : { &sendsToggle, &inputOutputToggle })
        {
            addChildComponent (*toggle);
            toggle->setClickingTogglesState (true);
            toggle->setToggleState (true, dontSendNotification);
            toggle->onClick = [this]
            {
                setSections (sendsToggle.getToggleState(), inputOutputToggle.getToggleState());
                if (onSectionsChanged) onSectionsChanged (sendsShown, inputOutputShown);
            };
        }
        sendsToggle.setTooltip ("Show or hide the sends on every strip");
        inputOutputToggle.setTooltip ("Show or hide input trim, high-pass, polarity and routing on every strip");
        sendsToggle.setTitle ("Show sends on the strips");
        inputOutputToggle.setTitle ("Show input and output controls on the strips");

        addAndMakeVisible (masterLabel);
        masterLabel.setText ("Master", dontSendNotification);
        masterLabel.setJustificationType (Justification::centredLeft);
        masterLabel.setFont (theme::type::heading());

        addAndMakeVisible (masterAutoButton);
        masterAutoButton.setTitle ("Automation mode on Master fader");
        masterAutoButton.setColour (TextButton::buttonOnColourId, c::accent);
        masterAutoButton.onClick = [this] { showMasterAutoModeMenu(); };

        addAndMakeVisible (stereoOutCaption);
        stereoOutCaption.setJustificationType (Justification::centred);
        stereoOutCaption.setFont (theme::type::caption());
        stereoOutCaption.setColour (Label::textColourId, c::dim);

        addAndMakeVisible (lrLabel);
        lrLabel.setJustificationType (Justification::centred);
        lrLabel.setFont (theme::type::caption());
        lrLabel.setColour (Label::textColourId, c::faint);

        addAndMakeVisible (masterLevelLabel);
        masterLevelLabel.setJustificationType (Justification::centred);
        masterLevelLabel.setFont (theme::type::mono (18.0f));
        masterLevelLabel.setColour (Label::textColourId, c::text);
        masterLevelLabel.setText (dbText (-60.0f), dontSendNotification);

        addAndMakeVisible (masterFader);
        masterFader.setSliderStyle (Slider::LinearVertical);
        masterFader.setTitle ("Master output level");
        masterFader.setTextBoxStyle (Slider::NoTextBox, true, 0, 0);
        // -60..+6 like the track faders. It was capped at 0 as a safety, but the
        // clip LED already warns about overload, and a master you cannot push
        // makes "match this reference" an exercise in pulling everything else
        // down instead.
        masterFader.setRange (-60.0, 6.0, 0.1);
        masterFader.setSkewFactorFromMidPoint (-12.0);   // finer travel where mixes live
        masterFader.setDoubleClickReturnValue (true, 0.0);
        // The fader's own value (the big number below is the output LEVEL):
        // shown under the fader and typeable - click it and enter a dB value.
        masterFader.setTextBoxStyle (Slider::TextBoxBelow, false, 48, 18);
        masterFader.textFromValueFunction = [] (double v) { return dbText ((float) v); };
        masterFader.valueFromTextFunction = [] (const String& text)
        {
            return text.retainCharacters ("0123456789.-+").getDoubleValue();
        };
        masterFader.setPopupDisplayEnabled (true, true, nullptr);
        masterFader.onDragStart   = [this] { model.undo.beginNewTransaction ("Master fader"); };
        masterFader.onValueChange = [this]
        {
            const auto value = (float) masterFader.getValue();
            if (model.getMasterAutoMode() != ProjectModel::AutoMode::trim)
                model.setMasterGainDb (value);
            maybeWriteMasterAutomation (value);
        };

        addAndMakeVisible (masterMeter);
        masterMeter.setStereo (true);
        masterMeter.setShowRuler (true);

        addAndMakeVisible (masterFxButton);
        masterFxButton.onClick = [this] { if (onOpenMasterChain) onOpenMasterChain(); };

        const auto configureMasterModule = [this] (TextButton& power, TextButton& body,
                                                    ProjectModel::NativeModule module,
                                                    String label)
        {
            addAndMakeVisible (power);
            addAndMakeVisible (body);
            power.setColour (TextButton::buttonColourId, Colours::transparentBlack);
            body.setColour (TextButton::buttonColourId, c::surface3.withAlpha (0.55f));
            power.setTooltip ("Power Master " + label + " on or off");
            body.setTooltip ("Open the fixed Master " + label + " in Devices");
            power.onClick = [this, module]
            {
                model.undo.beginNewTransaction ("Toggle Master native module");
                model.setNativeModuleEnabled (
                    model.master(), module,
                    ! ProjectModel::getNativeModuleEnabled (model.master(), module));
                refreshMasterDeviceButtons();
            };
            body.onClick = [this, module]
            {
                if (onOpenMasterNativeModule) onOpenMasterNativeModule (module);
            };
        };
        configureMasterModule (masterEqPower, masterEqButton,
                               ProjectModel::NativeModule::eq, "EQ");
        configureMasterModule (masterCompPower, masterCompButton,
                               ProjectModel::NativeModule::compressor, "compressor");
        configureMasterModule (masterLimiterPower, masterLimiterButton,
                               ProjectModel::NativeModule::limiter, "limiter");
        refreshMasterDeviceButtons();

        // Pan law belongs with the master, not a channel strip: it is one
        // convention for the whole mix, not a per-track choice.
        addAndMakeVisible (panLawButton);

        // Monitor section. Toggles, not a menu: MONO is something you tap in
        // and out of mid-listen, and a check you have to dig for never happens.
        for (auto* b : { &monoButton, &dimButton, &soloLButton, &soloRButton,
                         &monitorOutputButton, &referenceButton })
        {
            addAndMakeVisible (*b);
            b->setClickingTogglesState (true);
            b->setColour (TextButton::buttonOnColourId, c::accent);
        }
        addAndMakeVisible (gonio);
        gonio.setTooltip ("Goniometer: a tall narrow trace is near-mono, a wide one is "
                          "a wide stereo image, and a horizontal spread means the sides "
                          "are out of phase.");

        addAndMakeVisible (phaseBar);
        phaseBar.setTooltip ("L/R phase correlation: right of centre = mono-safe, "
                             "left of centre = the sides cancel when summed");
        monoButton.setTooltip ("Fold the monitor output to mono (meters and bounces stay stereo)");
        dimButton.setTooltip ("Dim the monitor output by 20 dB");
        soloLButton.setTooltip ("Listen to the left channel only");
        soloRButton.setTooltip ("Listen to the right channel only");
        monitorOutputButton.setTooltip ("Switch the monitor mix between the configured "
                                        "speaker and headphone hardware pairs");
        referenceButton.setTooltip ("Use this device profile's fixed calibrated reference level");
        monoButton.onClick = [this] { if (onMonitorMono) onMonitorMono (monoButton.getToggleState()); };
        dimButton.onClick  = [this] { if (onMonitorDim)  onMonitorDim  (dimButton.getToggleState()); };
        monitorOutputButton.onClick = [this]
        {
            const bool headphones = monitorOutputButton.getToggleState();
            monitorOutputButton.setButtonText (headphones ? "HP" : "SPK");
            if (onMonitorHeadphones) onMonitorHeadphones (headphones);
        };
        referenceButton.onClick = [this]
        {
            if (onMonitorReference) onMonitorReference (referenceButton.getToggleState());
        };
        auto soloChanged = [this] (int side, TextButton& pressed, TextButton& other)
        {
            // L and R are mutually exclusive but both-off is a state too, so
            // this is not a radio group - pressing the lit one clears solo.
            if (pressed.getToggleState()) other.setToggleState (false, dontSendNotification);
            if (onMonitorSolo)
                onMonitorSolo (pressed.getToggleState() ? side : 0);
        };
        soloLButton.onClick = [this, soloChanged] { soloChanged (1, soloLButton, soloRButton); };
        soloRButton.onClick = [this, soloChanged] { soloChanged (2, soloRButton, soloLButton); };
        panLawButton.setTooltip ("Pan law: how much a centred track is attenuated. "
                                 "-3 dB keeps loudness steady across the sweep; "
                                 "-6 dB keeps a mono fold-down steady.");
        panLawButton.onClick = [this] { showPanLawMenu(); };
        refreshPanLawButton();

        for (auto* label : { &lufsLabel, &shortTermLufsLabel, &integratedLufsLabel })
        {
            addAndMakeVisible (*label);
            label->setJustificationType (Justification::centred);
            label->setFont (theme::type::caption());
            label->addMouseListener (this, false);
        }
        lufsLabel.setText ("TP --", dontSendNotification);
        shortTermLufsLabel.setText ("M --  S --", dontSendNotification);
        integratedLufsLabel.setText ("I --  R --", dontSendNotification);
        lufsLabel.setTooltip ("True peak: reconstructed peak level between samples");
        shortTermLufsLabel.setTooltip ("M = 400 ms momentary, S = 3 second short-term loudness");
        integratedLufsLabel.setTooltip ("I = gated integrated program loudness, R = loudness range. "
                                        "Click any loudness row to reset I and R.");

        addAndMakeVisible (vuMeter);
        vuMeter.setTitle ("Master VU meter");
        vuMeter.setDescription ("Stereo average program level; minus 18 dBFS equals 0 VU.");
        vuMeter.setTooltip ("Stereo VU: 300 ms ballistics, calibrated so -18 dBFS = 0 VU");

        refreshMasterAutomation();
        applyColours();
        rebuildStrips();
    }

    void MixerView::setMonitorProfileState (bool headphones, bool reference)
    {
        monitorOutputButton.setToggleState (headphones, dontSendNotification);
        monitorOutputButton.setButtonText (headphones ? "HP" : "SPK");
        referenceButton.setToggleState (reference, dontSendNotification);
    }

    // Master-strip cached colours, re-applied on a live theme switch. The track
    // strips re-skin themselves via ChannelStrip::lookAndFeelChanged.
    void MixerView::applyColours()
    {
        masterLabel.setColour (Label::textColourId, c::text);
        lufsLabel.setColour (Label::textColourId, c::dim);
        shortTermLufsLabel.setColour (Label::textColourId, c::dim);
        integratedLufsLabel.setColour (Label::textColourId, c::dim);
        masterAutoButton.setColour (TextButton::buttonOnColourId, c::accent);

        // Master module slots cache their fill at construction, which runs
        // before the saved theme is applied; re-sync them here.
        for (auto* body : { &masterEqButton, &masterCompButton, &masterLimiterButton })
            body->setColour (TextButton::buttonColourId, c::surface3.withAlpha (0.55f));
        refreshMasterDeviceButtons();
        repaint();
    }

    void MixerView::refreshMasterDeviceButtons()
    {
        const auto refreshModule = [this] (TextButton& power, TextButton& body,
                                           ProjectModel::NativeModule module)
        {
            const bool enabled = ProjectModel::getNativeModuleEnabled (model.master(), module);
            power.setButtonText (enabled ? powerOnGlyph() : powerOffGlyph());
            power.setColour (TextButton::textColourOffId, enabled ? c::good : c::dim);
            body.setColour (TextButton::textColourOffId, enabled ? c::text : c::dim);
            power.setTitle (mixer_devices::nativePowerTitle (model.master(), module));
            power.setDescription (
                mixer_devices::nativePowerDescription (module, enabled));
            body.setTitle (mixer_devices::nativeEditorTitle (model.master(), module));
            body.setDescription (
                mixer_devices::nativeEditorDescription (module, enabled));
        };
        refreshModule (masterEqPower, masterEqButton, ProjectModel::NativeModule::eq);
        refreshModule (masterCompPower, masterCompButton,
                       ProjectModel::NativeModule::compressor);
        refreshModule (masterLimiterPower, masterLimiterButton,
                       ProjectModel::NativeModule::limiter);

        const int effectCount = mixer_devices::userEffectCount (model.master());
        masterFxButton.setButtonText (mixer_devices::fxLabel (model.master()));
        masterFxButton.setTitle (mixer_devices::fxAccessibilityTitle (model.master()));
        masterFxButton.setDescription (
            "Opens the Master device chain in the shared Devices sidebar.");
        masterFxButton.setTooltip (effectCount == 0
            ? "Add Master effects in the Devices sidebar"
            : "Show " + String (effectCount) + " Master effect"
                + (effectCount == 1 ? String() : String ("s")) + " in Devices");
    }

    bool MixerView::masterLaneValue (const String& paramRef, double t, float& out) const
    {
        const auto lane = ProjectModel::getLane (model.master(), paramRef);
        if (! lane.isValid() || lane.getNumChildren() == 0)
            return false;

        std::vector<automation::Point> points;
        points.reserve ((size_t) lane.getNumChildren());
        for (const auto point : lane)
            points.push_back ({ model.pointTimeSeconds (point), point[ids::value],
                                (float) point.getProperty (ids::curve, 0.0f) });
        out = automation::evaluate (points, t);
        return true;
    }

    void MixerView::refreshMasterAutomation()
    {
        using AM = ProjectModel::AutoMode;
        const auto mode = model.getMasterAutoMode();
        masterAutoButton.setButtonText (ProjectModel::autoModeName (mode));
        masterAutoButton.setToggleState (mode == AM::touch || mode == AM::latch
                                         || mode == AM::write || mode == AM::trim,
                                         dontSendNotification);
        masterAutoButton.setTooltip ("Master fader automation: "
                                     + ProjectModel::autoModeName (mode) + " - click to change");

        const bool trimming = mode == AM::trim;
        masterFader.setRange (trimming ? -12.0 : -60.0, trimming ? 12.0 : 6.0, 0.1);
        if (trimming) masterFader.setSkewFactor (1.0);
        else          masterFader.setSkewFactorFromMidPoint (-12.0);
        masterFader.setDoubleClickReturnValue (true, 0.0);
        masterFader.setTooltip (trimming
            ? "Master automation Trim: additive dB offset (base curve is unchanged)"
            : "Master output level (double-click for 0 dB; click the value to type one)");

        float shown = model.getMasterGainDb();
        if (trimming)
        {
            const double t = engineProbe != nullptr ? engineProbe->getPlayheadSeconds() : 0.0;
            if (! masterLaneValue (ProjectModel::trimParamRef (ids::masterGainDb.toString()),
                                   t, shown))
                shown = 0.0f;
        }
        masterFader.setValue (shown, dontSendNotification);
    }

    void MixerView::showMasterAutoModeMenu()
    {
        using AM = ProjectModel::AutoMode;
        const auto current = model.getMasterAutoMode();
        PopupMenu menu;
        menu.addSectionHeader ("Master fader automation");
        menu.addItem (1, "Off - ignore the lanes", true, current == AM::off);
        menu.addItem (2, "Read - follow the lanes", true, current == AM::read);
        menu.addItem (3, "Touch - write while you hold", true, current == AM::touch);
        menu.addItem (4, "Latch - write until the transport stops", true, current == AM::latch);
        menu.addItem (5, "Write - write continuously", true, current == AM::write);
        menu.addItem (6, "Trim - add an offset without changing the pass", true,
                      current == AM::trim);
        menu.showMenuAsync (PopupMenu::Options().withTargetComponent (&masterAutoButton),
            [this] (int result)
            {
                if (result <= 0) return;
                model.undo.beginNewTransaction ("Master automation mode");
                model.setMasterAutoMode (static_cast<AM> (result - 1));
                masterLatchGain = false;
                refreshMasterAutomation();
            });
    }

    void MixerView::maybeWriteMasterAutomation (float value)
    {
        using AM = ProjectModel::AutoMode;
        const auto mode = model.getMasterAutoMode();
        const double t = engineProbe != nullptr ? engineProbe->getPlayheadSeconds() : 0.0;

        if (mode == AM::trim)
        {
            model.writeAutomationPoint (
                model.getOrCreateLane (
                    model.master(), ProjectModel::trimParamRef (ids::masterGainDb.toString())),
                t, value);
            return;
        }
        if (mode != AM::touch && mode != AM::latch && mode != AM::write)
            return;
        if (engineProbe == nullptr || ! engineProbe->isPlaying())
            return;

        float trim = 0.0f;
        if (masterLaneValue (ProjectModel::trimParamRef (ids::masterGainDb.toString()), t, trim))
            value -= trim;
        model.writeAutomationPoint (
            model.getOrCreateLane (model.master(), ids::masterGainDb), t, value);
        masterLastGain = value;
        if (mode == AM::latch)
            masterLatchGain = true;
    }

    void MixerView::tickMasterAutomation (bool playing, double t)
    {
        using AM = ProjectModel::AutoMode;
        const auto mode = model.getMasterAutoMode();
        if (! playing)
        {
            masterLatchGain = false;
            if (mode != AM::trim)
                return;
        }
        if (mode == AM::off)
            return;

        const auto trimRef = ProjectModel::trimParamRef (ids::masterGainDb.toString());
        if (mode == AM::trim)
        {
            if (! masterFader.isMouseButtonDown())
            {
                float trim = 0.0f;
                masterLaneValue (trimRef, t, trim);
                masterFader.setValue (trim, dontSendNotification);
            }
            return;
        }

        if (mode == AM::write)
        {
            float value = (float) masterFader.getValue(), trim = 0.0f;
            if (masterLaneValue (trimRef, t, trim)) value -= trim;
            model.writeAutomationPoint (
                model.getOrCreateLane (model.master(), ids::masterGainDb), t, value);
            return;
        }
        if (mode == AM::latch && masterLatchGain)
            model.writeAutomationPoint (
                model.getOrCreateLane (model.master(), ids::masterGainDb), t, masterLastGain);

        if (! masterFader.isMouseButtonDown() && ! masterLatchGain)
        {
            float value = model.getMasterGainDb(), trim = 0.0f;
            const bool hasBase = masterLaneValue (ids::masterGainDb.toString(), t, value);
            const bool hasTrim = masterLaneValue (trimRef, t, trim);
            if (hasBase || hasTrim)
                masterFader.setValue (jlimit (-60.0f, 6.0f, value + trim),
                                      dontSendNotification);
        }
    }

    void MixerView::mouseDown (const MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            return;

        if (e.eventComponent == &lufsLabel
            || e.eventComponent == &shortTermLufsLabel
            || e.eventComponent == &integratedLufsLabel)
            if (onResetLoudness)
                onResetLoudness();
    }

    // Pan law names carry their trade-off, because "-3 dB" alone means nothing
    // to a beginner and the choice is invisible until you fold to mono.
    static const char* kPanLawNames[] = { "0 dB (no dip)", "-3 dB (constant power)",
                                          "-4.5 dB", "-6 dB (mono-safe)" };

    void MixerView::refreshPanLawButton()
    {
        const int law = model.getPanLawIndex();
        panLawButton.setButtonText (juce::String ("Pan ") + (law == 0 ? "0" : law == 1 ? "-3"
                                                           : law == 2 ? "-4.5" : "-6"));
    }

    void MixerView::showPanLawMenu()
    {
        PopupMenu m;
        m.addSectionHeader ("Pan law");
        const int cur = model.getPanLawIndex();
        for (int i = 0; i < 4; ++i)
            m.addItem (i + 1, kPanLawNames[i], true, i == cur);

        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&panLawButton),
            [safe = Component::SafePointer<MixerView> (this)] (int r)
            {
                if (safe == nullptr || r <= 0) return;
                safe->model.undo.beginNewTransaction ("Pan law");
                safe->model.setPanLawIndex (r - 1);
                safe->refreshPanLawButton();
            });
    }

    void MixerView::lookAndFeelChanged()
    {
        applyColours();
    }


    void MixerView::setSelectedTrack (ValueTree track)
    {
        const auto id = track.isValid() ? track[ids::id].toString() : String();
        if (id == selectedTrackId)
            return;
        selectedTrackId = id;
        for (auto& strip : strips)
            strip->repaint();
    }

    MixerView::~MixerView()
    {
        model.state.removeListener (this);
    }

    void MixerView::rebuildStrips()
    {
        strips.clear();
        for (auto track : model.tracks())
        {
            auto strip = std::make_unique<ChannelStrip> (*this, track);
            stripLane.addAndMakeVisible (*strip);
            strips.push_back (std::move (strip));
        }
        resized();
        repaint();
    }

    MixerView::ChannelStrip* MixerView::stripById (const String& id)
    {
        for (auto& s : strips)
            if (s->track[ids::id].toString() == id)
                return s.get();
        return nullptr;
    }

    void MixerView::toggleBusCollapse (const String& busId)
    {
        if (collapsedBuses.count (busId)) collapsedBuses.erase (busId);
        else                              collapsedBuses.insert (busId);
        resized();
        repaint();
    }

    // Mirror the timeline's visual hierarchy. Folder membership is purely
    // organisational and takes precedence; bus routing remains the fallback
    // grouping for tracks that have no explicit folder.
    void MixerView::buildDisplayOrder()
    {
        displayList.clear();
        std::set<String> placed;

        auto visualParent = [&] (const ValueTree& t)
        {
            const auto folderId = ProjectModel::getTrackFolder (t);
            const auto folder = model.getTrackById (folderId);
            if (folder.isValid() && folder[ids::kind].toString() == "folder")
                return folderId;

            const auto outputId = ProjectModel::getTrackOutput (t);
            const auto output = model.getTrackById (outputId);
            const auto outputKind = output[ids::kind].toString();
            return output.isValid() && (outputKind == "bus" || outputKind == "return")
                     ? outputId : String();
        };

        std::function<void (const ValueTree&, bool)> place = [&] (const ValueTree& t,
                                                                  bool parentHidden)
        {
            const auto id = t[ids::id].toString();
            if (! placed.insert (id).second) return;
            const auto kind = t[ids::kind].toString();
            const bool isGroup = kind == "folder" || kind == "bus" || kind == "return";
            if (! parentHidden)
                displayList.push_back ({ id, isGroup ? id : visualParent (t) });

            if (! isGroup)
                return;

            const bool hideChildren = parentHidden || collapsedBuses.count (id) > 0;
            for (auto child : model.tracks())
                if (visualParent (child) == id)
                    place (child, hideChildren);
        };

        for (auto t : model.tracks())
            if (visualParent (t).isEmpty())
                place (t, false);
        for (auto t : model.tracks())   // orphans / cyclic routes
            place (t, false);
    }

    void MixerView::valueTreeChildAdded (ValueTree& parent, ValueTree& child)
    {
        // A new track changes every strip's routing choices, so rebuild all.
        // Loading replaces the entire Tracks container. Listening only for
        // children inside it leaves controls attached to the previous document.
        if (parent.hasType (ids::Tracks)
            || (parent == model.state && child.hasType (ids::Tracks)))
        {
            rebuildStrips();
            // Bring a single new track's strip into view.
            if (parent.hasType (ids::Tracks))
                if (auto* added = stripById (child[ids::id].toString()); added != nullptr && added->isVisible())
                {
                    const int visible = stripViewport.getMaximumVisibleWidth();
                    int x = stripViewport.getViewPositionX();
                    if (added->getRight() + 3 > x + visible) x = added->getRight() + 3 - visible;
                    if (added->getX() - 3 < x)               x = added->getX() - 3;
                    stripViewport.setViewPosition (juce::jmax (0, x), 0);   // clamped by the viewport
                }
        }
        if (parent == model.state && child.hasType (ids::Master))
        {
            refreshMasterAutomation();
            refreshMasterDeviceButtons();
        }
        if (parent.hasType (ids::Plugins)) refreshMasterDeviceButtons();
    }

    void MixerView::valueTreeChildRemoved (ValueTree& parent, ValueTree& child, int)
    {
        if (parent.hasType (ids::Tracks)
            || (parent == model.state && child.hasType (ids::Tracks)))
            rebuildStrips();
        if (parent == model.state && child.hasType (ids::Master))
        {
            refreshMasterAutomation();
            refreshMasterDeviceButtons();
        }
        if (parent.hasType (ids::Plugins)) refreshMasterDeviceButtons();
    }

    void MixerView::valueTreeChildOrderChanged (ValueTree& parent, int, int)
    {
        // Reordering tracks (drag in the timeline) must re-lay the strips in the
        // new order — without this the mixer keeps the stale layout.
        if (parent.hasType (ids::Tracks)) rebuildStrips();
    }

    void MixerView::valueTreePropertyChanged (ValueTree& node, const Identifier& prop)
    {
        if (node.hasType (ids::Project) && prop == ids::masterGainDb
            && model.getMasterAutoMode() != ProjectModel::AutoMode::trim)
            masterFader.setValue (model.getMasterGainDb(), dontSendNotification);
        if (node.hasType (ids::Master) && prop == ids::autoMode)
            refreshMasterAutomation();
        if (node.hasType (ids::NativeEq) || node.hasType (ids::NativeCompressor)
            || node.hasType (ids::NativeLimiter))
            refreshMasterDeviceButtons();
        if (node.hasType (ids::Track) && (prop == ids::folderRef || prop == ids::output))
        {
            resized();
            repaint();
        }
    }

    // Metering options, shared by every meter: the tap point is one mixer-wide
    // choice, not per track - per-track tap points are how two meters stop
    // being comparable.
    void MixerView::showMeterMenu()
    {
        PopupMenu m;
        m.addSectionHeader ("Metering");
        m.addItem (1, "Post-fader (what you hear)", true, ! preFaderMeters);
        m.addItem (2, "Pre-fader (what the track produces)", true, preFaderMeters);
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&metersButton),
            [this] (int r)
            {
                if (r <= 0) return;
                preFaderMeters = (r == 2);
                if (onPreFaderMetering) onPreFaderMetering (preFaderMeters);
                repaint();
            });
    }

    void MixerView::updateMeters (const PlaybackEngine& engine)
    {
        const bool   playing = engine.isPlaying();
        const double t       = engine.getPlayheadSeconds();
        const bool   updateNativeVisuals = isShowing();
        for (size_t i = 0; i < strips.size(); ++i)
        {
            if (strips[i]->folderStrip)
                continue;
            strips[i]->meter.setLevels (engine.getTrackPeak ((int) i), engine.getTrackRms ((int) i));
            strips[i]->meter.setClipped (engine.getTrackClipped ((int) i));
            strips[i]->meter.setPreBadge (preFaderMeters);
            if (! strips[i]->meter.onClearClip)
                strips[i]->meter.onClearClip = [this, idx = (int) i]
                {
                    if (onClearTrackClip) onClearTrackClip (idx);
                };
            if (! strips[i]->meter.onShowMenu)
                strips[i]->meter.onShowMenu = [this] { showMeterMenu(); };
            strips[i]->tickAutomation (playing, t);   // latch-write + ride the automation
        }
        tickMasterAutomation (playing, t);

        if (updateNativeVisuals && getNativeModuleTelemetry)
        {
            masterEqButton.setTelemetry (getNativeModuleTelemetry (
                model.master(), ProjectModel::NativeModule::eq));
            masterCompButton.setTelemetry (getNativeModuleTelemetry (
                model.master(), ProjectModel::NativeModule::compressor));
            masterLimiterButton.setTelemetry (getNativeModuleTelemetry (
                model.master(), ProjectModel::NativeModule::limiter));
        }

        const float pkL = engine.getMasterPeakL(), pkR = engine.getMasterPeakR();
        masterMeter.setLevelsStereo (pkL, pkR);
        vuMeter.setLevels (engine.getMasterVuL(), engine.getMasterVuR());
        phaseBar.setValue (engine.getMasterCorrelation());
        {
            std::array<float, 512> gl {}, gr {};
            const int n = engine.getGoniometerPoints (gl.data(), gr.data(), (int) gl.size());
            gonio.setPoints (gl.data(), gr.data(), n);
        }
        masterMeter.setClipped (engine.getMasterClipped());
        if (! masterMeter.onClearClip)
            masterMeter.onClearClip = [this] { if (onClearTrackClip) onClearTrackClip (-1); };
        if (! masterMeter.onShowMenu)
            masterMeter.onShowMenu = [this] { showMeterMenu(); };

        // Big number = current output level; compact rows below it cover peak
        // and the four program-loudness views without opening another panel.
        const float lvl = jmax (pkL, pkR);
        masterPeakHold = jmax (lvl, masterPeakHold * 0.985f);   // slow-decay peak
        masterLevelLabel.setText (dbText (Decibels::gainToDecibels (lvl, -60.0f)), dontSendNotification);

        // TRUE peak, not sample peak: the value between samples is what a
        // converter has to reproduce, and it is routinely a dB higher on
        // limited material. Reading -0.1 here and then clipping on export is
        // exactly the surprise a true-peak meter exists to prevent.
        const float tp = engine.getMasterTruePeak();
        const float tpDb = Decibels::gainToDecibels (tp, -60.0f);
        const auto loudnessText = [] (float value)
        {
            return value <= -69.0f ? String ("--") : String (value, 1);   // String (x, 0) prints every digit
        };
        const auto separator = String::fromUTF8 (" \xC2\xB7 ");
        lufsLabel.setText ("TP " + dbText (tpDb), dontSendNotification);
        shortTermLufsLabel.setText (
            "M " + loudnessText (engine.getMomentaryLufs()) + separator
            + "S " + loudnessText (engine.getShortTermLufs()), dontSendNotification);
        integratedLufsLabel.setText (
            "I " + loudnessText (engine.getIntegratedLufs()) + separator
            + "R " + String (engine.getLoudnessRange(), 1), dontSendNotification);
        // Over 0 dBTP goes red: a number you have to interpret is a number
        // people stop reading.
        lufsLabel.setColour (Label::textColourId, tpDb > 0.0f ? c::rec : c::dim);
    }

    void MixerView::paint (Graphics& g)
    {
        theme::chrome::studioBed (g, getLocalBounds().toFloat());
        g.setColour (c::line);
        g.fillRect (0, 0, getWidth(), 1);

        // Empty state: no tracks yet — point at the way forward.
        if (strips.empty())
            paintEmptyState (g, getLocalBounds().reduced (20), EmptyStateIcon::mixer,
                             "No tracks yet",
                             "Press + Track here, or Add track above the track headers.");

        // Master card: the same flat card as a track strip, set apart by its
        // position and a firmer hairline rather than by colour.
        if (! masterBounds.isEmpty())
        {
            auto card = masterBounds.toFloat().reduced (1.5f);
            g.setColour (c::surface2);
            g.fillRoundedRectangle (card, theme::radius::md);
            g.setColour (c::line);
            g.drawRoundedRectangle (card, theme::radius::md, 1.0f);
        }

    }

    // A tinted band behind each bus group (feeders + bus) so it reads nested.
    // Painted by the strip lane, in its coordinates.
    void MixerView::paintGroupBands (Graphics& g)
    {
        for (size_t i = 0; i < displayList.size();)
        {
            const auto gid = displayList[i].groupId;
            if (gid.isEmpty()) { ++i; continue; }

            Rectangle<int> bounds;
            size_t j = i;
            for (; j < displayList.size() && displayList[j].groupId == gid; ++j)
                if (auto* s = stripById (displayList[j].stripId))
                    bounds = bounds.isEmpty() ? s->getBounds() : bounds.getUnion (s->getBounds());

            if (! bounds.isEmpty())
            {
                auto* bus = stripById (gid);
                g.setColour ((bus ? kindTint (bus->track) : c::accent2).withAlpha (0.13f));
                g.fillRoundedRectangle (bounds.toFloat().expanded (3.0f), 6.0f);
            }
            i = j;
        }
    }

    void MixerView::setSections (bool sends, bool inputOutput)
    {
        sendsShown = sends;
        inputOutputShown = inputOutput;
        sendsToggle.setToggleState (sends, dontSendNotification);
        inputOutputToggle.setToggleState (inputOutput, dontSendNotification);
        for (auto& strip : strips)
        {
            strip->resized();
            strip->repaint();
        }
    }

    void MixerView::resized()
    {
        namespace ml = mixer_layout;
        const int stripWidth = shellDensity().mixerStripWidth;
        auto r = getLocalBounds().reduced (s::sm);

        // ── Master: fader and meter on the left, a column of meters,
        // monitor switches and the fixed devices on the right.
        auto masterArea = r.removeFromRight (ml::masterWidth);
        masterBounds = masterArea;                       // painted as a card
        const auto masterPlan = ml::planMaster (masterArea.getHeight());
        masterArea.reduce (ml::padding, ml::padding);

        {
            auto header = masterArea.removeFromTop (ml::control);
            masterAutoButton.setBounds (header.removeFromRight (60));
            header.removeFromLeft (4);
            masterLabel.setBounds (header);
            masterArea.removeFromTop (ml::gap);
        }
        auto left = masterArea.removeFromLeft (104);
        masterArea.removeFromLeft (8);
        auto right = masterArea;

        for (auto* component : std::array<Component*, 13> {
                 &stereoOutCaption, &lrLabel, &masterLevelLabel, &vuMeter, &lufsLabel,
                 &shortTermLufsLabel, &integratedLufsLabel, &monoButton, &dimButton,
                 &soloLButton, &soloRButton, &monitorOutputButton, &referenceButton })
            component->setVisible (masterPlan.monitor);
        panLawButton.setVisible (masterPlan.panLaw);
        gonio.setVisible (masterPlan.scope);
        phaseBar.setVisible (masterPlan.scope);

        // Devices sit at the foot of the column. When the dock is too short
        // for all four, the ones nearest the output stay.
        int devicesPlaced = 0;
        const auto placeDevice = [&] (TextButton* power, TextButton& body)
        {
            const bool show = devicesPlaced++ < masterPlan.deviceRows;
            if (power != nullptr) power->setVisible (show);
            body.setVisible (show);
            if (! show)
                return;
            auto line = right.removeFromBottom (ml::control);
            right.removeFromBottom (ml::gap);
            if (power != nullptr)
            {
                power->setBounds (line.removeFromLeft (ml::control));
                line.removeFromLeft (ml::gap);
            }
            body.setBounds (line);
        };
        placeDevice (nullptr, masterFxButton);
        placeDevice (&masterLimiterPower, masterLimiterButton);
        placeDevice (&masterCompPower, masterCompButton);
        placeDevice (&masterEqPower, masterEqButton);

        if (masterPlan.panLaw)
        {
            panLawButton.setBounds (right.removeFromBottom (ml::control));
            right.removeFromBottom (ml::gap);
        }
        if (masterPlan.monitor)
        {
            vuMeter.setBounds (right.removeFromTop (29));
            lufsLabel.setBounds (right.removeFromTop (12));
            shortTermLufsLabel.setBounds (right.removeFromTop (12));
            integratedLufsLabel.setBounds (right.removeFromTop (12));
            right.removeFromTop (ml::gap);

            // Monitor rows: checks, channel solo, then physical output +
            // calibrated reference level.
            const auto pair = [&right] (TextButton& first, TextButton& second)
            {
                auto line = right.removeFromTop (ml::control);
                right.removeFromTop (ml::gap);
                first.setBounds (line.removeFromLeft ((line.getWidth() - ml::gap) / 2));
                line.removeFromLeft (ml::gap);
                second.setBounds (line);
            };
            pair (monoButton, dimButton);
            pair (soloLButton, soloRButton);
            pair (monitorOutputButton, referenceButton);
        }
        if (masterPlan.scope)
        {
            phaseBar.setBounds (right.removeFromBottom (8));
            right.removeFromBottom (2);
            // Square, so the 45-degree rotation is not skewed into a lie.
            const int side = jmin (right.getWidth(), right.getHeight());
            gonio.setBounds (right.withSizeKeepingCentre (side, side));
        }

        if (masterPlan.monitor)
        {
            stereoOutCaption.setBounds (left.removeFromTop (14));
            left.removeFromTop (s::xs);
            masterLevelLabel.setBounds (left.removeFromBottom (24));
            lrLabel.setBounds (left.removeFromBottom (12));
            left.removeFromBottom (2);
        }
        masterMeter.setBounds (left.removeFromRight (46).reduced (0, 2));
        masterFader.setBounds (left.reduced (4, 2));

        // ── The mixer-wide buttons, in a column at the left.
        r.removeFromRight (s::sm);
        {
            auto leftCol = r.removeFromLeft (96);
            const bool switches = r.getHeight() >= ml::sectionSwitchesFromHeight;
            const auto place = [&leftCol] (Component& button)
            {
                button.setBounds (leftCol.removeFromTop (ml::control));
                leftCol.removeFromTop (ml::gap);
            };
            place (addTrackButton);
            place (automationModeButton);
            place (metersButton);
            sendsToggle.setVisible (switches);
            inputOutputToggle.setVisible (switches);
            if (switches)
            {
                leftCol.removeFromTop (s::sm);
                place (sendsToggle);
                place (inputOutputToggle);
            }
        }
        r.removeFromLeft (s::sm);

        buildDisplayOrder();

        std::set<String> shown;
        for (auto& e : displayList) shown.insert (e.stripId);
        for (auto& s : strips)
            s->setVisible (shown.count (s->track[ids::id].toString()) > 0);

        // The lane keeps 3 px around the strips for the group bands.
        constexpr int bandMargin = 3;
        const auto viewArea = r.expanded (bandMargin).getIntersection (getLocalBounds());
        int shownCount = 0;
        for (auto& e : displayList)
            if (stripById (e.stripId) != nullptr)
                ++shownCount;
        const int contentWidth = 2 * bandMargin + shownCount * (stripWidth + s::xs);
        const bool scrolls = contentWidth > viewArea.getWidth();
        stripViewport.setBounds (viewArea);
        stripLane.setSize (juce::jmax (viewArea.getWidth(), contentWidth),
                           viewArea.getHeight()
                               - (scrolls ? stripViewport.getScrollBarThickness() : 0));

        auto lane = stripLane.getLocalBounds().reduced (bandMargin);
        for (auto& e : displayList)
            if (auto* s = stripById (e.stripId))
            {
                s->setBounds (lane.removeFromLeft (stripWidth));
                lane.removeFromLeft (s::xs);
            }
        stripLane.repaint();
    }
}
