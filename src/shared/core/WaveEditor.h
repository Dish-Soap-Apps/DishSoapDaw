#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <memory>
#include <vector>
#include "AudioEditOps.h"
#include "PluginUI.h"
#include "WaveEditorAccessibility.h"

namespace dishsoap
{
    // A reusable interactive waveform editor shared by the sampler, the drum
    // machine and the clip editor. It draws a sample's waveform with draggable
    // start/end markers (the play window, which doubles as the loop window), a
    // optionally editable amp-envelope overlay, and a drag-created SELECTION range
    // (for region processing: noise-profile learning, normalize-selection...).
    // The owner drives it (setSample/setMarkers) and writes the drag results
    // back to its own model via the callbacks.
    class WaveEditor : public juce::Component,
                       public juce::TooltipClient
    {
    public:
        enum class DisplayMode { waveform, spectrogram };
        enum class EnvelopeParameter { attack, decay, sustain };

        struct EnvelopeGeometry
        {
            juce::Point<float> attack, decay, sustain;
        };

        static EnvelopeGeometry envelopeGeometry (juce::Rectangle<float> bounds,
                                                   float startX, float endX,
                                                   float attack, float decay,
                                                   float sustain, float maximumAttackSeconds,
                                                   float maximumDecaySeconds)
        {
            const float top = bounds.getY() + 3.0f;
            const float bottom = bounds.getBottom() - 3.0f;
            const float span = bounds.getWidth() * 0.45f;
            const float attackMaximum = juce::jmax (0.1f, maximumAttackSeconds);
            const float decayMaximum = juce::jmax (0.1f, maximumDecaySeconds);
            const float ax = startX + juce::jlimit (
                0.0f, span, attack / attackMaximum * span);
            const float dx = juce::jmin (
                ax + juce::jlimit (0.0f, span, decay / decayMaximum * span), endX);
            const float sustainY = juce::jmap (
                juce::jlimit (0.0f, 1.0f, sustain), 0.0f, 1.0f, bottom, top);
            const float remaining = juce::jmax (0.0f, endX - dx);
            const float sustainX = remaining >= 24.0f
                ? dx + remaining * 0.55f
                : juce::jmax (startX + 8.0f, endX - 14.0f);
            return { { ax, top }, { dx, sustainY }, { sustainX, sustainY } };
        }

        // The level (0..1) of the amp envelope `seconds` after the note
        // began, while the key is held: a straight rise over the attack, a
        // straight fall to the sustain level over the decay, then the
        // sustain level (as juce::ADSR shapes it in dsp::SampleVoice).
        static float envelopeLevelAt (float seconds, float attack, float decay, float sustain) noexcept
        {
            sustain = juce::jlimit (0.0f, 1.0f, sustain);
            if (seconds < 0.0f) return 0.0f;
            if (attack > 0.0f && seconds < attack) return seconds / attack;
            const float sinceAttack = seconds - juce::jmax (0.0f, attack);
            if (decay > 0.0f && sinceAttack < decay)
                return 1.0f + (sustain - 1.0f) * sinceAttack / decay;
            return sustain;
        }

        // Where the envelope's points sit when the envelope is drawn on the
        // waveform's own time axis (see setPlayedTime). `nearX` is where the
        // sound starts and `farX` where the sample runs out (to the left of
        // nearX when playing backwards). A point whose time falls after the
        // sample has run out waits at farX, at the level the envelope has
        // there, so it can still be grabbed.
        static EnvelopeGeometry timedEnvelopeGeometry (juce::Rectangle<float> bounds,
                                                       float nearX, float farX,
                                                       float attack, float decay, float sustain,
                                                       float pixelsPerSecond)
        {
            const float top = bounds.getY() + 3.0f;
            const float bottom = bounds.getBottom() - 3.0f;
            const float direction = farX >= nearX ? 1.0f : -1.0f;
            const float length = std::abs (farX - nearX);
            const float scale = juce::jmax (1.0e-3f, pixelsPerSecond);
            attack = juce::jmax (0.0f, attack);
            decay = juce::jmax (0.0f, decay);
            sustain = juce::jlimit (0.0f, 1.0f, sustain);
            const auto yFor = [top, bottom] (float level)
            {
                return juce::jmap (juce::jlimit (0.0f, 1.0f, level), 0.0f, 1.0f, bottom, top);
            };
            const float attackEnd = attack * scale;
            const float decayEnd = attackEnd + decay * scale;
            const float endY = yFor (envelopeLevelAt (length / scale, attack, decay, sustain));
            const float sustainY = yFor (sustain);
            const float apart = 18.0f;   // keeps two points from sitting on each other

            const bool attackInside = attackEnd <= length;
            const bool decayInside = decayEnd <= length;
            const juce::Point<float> attackPoint = attackInside
                ? juce::Point<float> (nearX + direction * attackEnd, top)
                : juce::Point<float> (farX, endY);
            juce::Point<float> decayPoint (nearX + direction * decayEnd, sustainY);
            if (! decayInside)
                decayPoint = attackInside
                    ? juce::Point<float> (farX, endY)
                    : juce::Point<float> (farX, attackPoint.y + apart <= bottom ? attackPoint.y + apart
                                                                                 : attackPoint.y - apart);

            // Sustain sits on the held part of the line where there is one,
            // and just before the decay point where there is not.
            const float decayOffset = juce::jmin (decayEnd, length);
            float sustainOffset = decayOffset + juce::jmax ((length - decayOffset) * 0.55f, apart);
            if (sustainOffset > length)
                sustainOffset = juce::jmax (0.0f, decayOffset - apart);
            return { attackPoint, decayPoint, { nearX + direction * sustainOffset, sustainY } };
        }

        WaveEditor()
        {
            setWantsKeyboardFocus (true);
            setTitle ("Waveform editor");
            setDescription ("Use Left and Right to move the cursor; hold Shift to select. "
                            "Where supported, press Return to place the play cursor, left bracket to set the start, "
                            "right bracket to set the end, W to add a warp marker, Delete to remove "
                            "the nearest marker, or Escape to clear the selection.");
        }

        std::function<void (double)> onStartChanged, onEndChanged;   // 0..1 fractions
        std::function<void (EnvelopeParameter)> onEnvelopeDragStarted, onEnvelopeDragEnded;
        std::function<void (float)> onAttackChanged, onDecayChanged, onSustainChanged;
        std::function<void (double, double, bool)> onSelectionChanged;   // a, b, valid
        std::function<void()> onWarpMarkerDragStarted;
        std::function<void (int, double)> onWarpMarkerMoved;   // index, 0..1 source fraction
        std::function<void (double)> onWarpMarkerAdded;         // double-click position
        std::function<void (int)> onWarpMarkerRemoved;          // popup-click marker

        void setWarpMarkers (std::vector<double> fractions)
        {
            std::sort (fractions.begin(), fractions.end());
            if (fractions == warpMarkers)
                return;
            warpMarkers = std::move (fractions);
            notifyAccessibilityValueChanged();
            repaint();
        }

        // ── Selection (drag on the waveform body; click clears) ───────────────
        bool   hasSelection() const   { return selValid; }
        double getSelStart01() const  { return selA; }
        double getSelEnd01() const    { return selB; }
        void   setSelection (double a, double b)
        {
            a = juce::jlimit (0.0, 1.0, a);
            b = juce::jlimit (0.0, 1.0, b);
            if (b < a) std::swap (a, b);
            const bool valid = b - a > 1.0e-9;
            if (selValid == valid && std::abs (selA - a) < 1.0e-9
                                  && std::abs (selB - b) < 1.0e-9)
                return;
            selA = valid ? a : 0.0;
            selB = valid ? b : 0.0;
            selValid = valid;
            if (onSelectionChanged)
                onSelectionChanged (selA, selB, selValid);
            notifyAccessibilityValueChanged();
            repaint();
        }
        void   clearSelection()
        {
            if (! selValid) return;
            selValid = false; selA = selB = 0.0;
            if (onSelectionChanged) onSelectionChanged (0.0, 0.0, false);
            notifyAccessibilityValueChanged();
            repaint();
        }
        // Sample rate for the "sel 1.23s" caption (0 = show percent).
        void setCaptionSampleRate (double sr) { captionRate = sr; }

        // ── Playhead + cursor (used by the standalone editor) ─────────────────
        // A play position line (0..1 source fraction; < 0 hides it).
        void setPlayhead01 (double p)
        {
            if (std::abs (p - playhead01) < 1.0e-6) return;
            playhead01 = p;
            repaint();
        }
        // Fired on a plain click (which also clears the selection) — lets the
        // owner place its play cursor.
        std::function<void (double)> onCursorPlaced;
        std::function<void (double, double)> onViewChanged;

        void setDisplayMode (DisplayMode mode)
        {
            if (displayMode == mode) return;
            displayMode = mode;
            setTitle (mode == DisplayMode::spectrogram ? "Spectrogram editor" : "Waveform editor");
            repaint();
        }

        DisplayMode getDisplayMode() const noexcept { return displayMode; }
        double getViewStart01() const noexcept { return view0; }
        double getViewEnd01() const noexcept { return view1; }

        void clearSpectrogram()
        {
            spectrogram = {};
            spectrogramLoading = false;
            repaint();
        }

        void setSpectrogramLoading (bool loading)
        {
            spectrogramLoading = loading;
            repaint();
        }

        void setSpectrogramImage (juce::Image image, double sourceStart, double sourceEnd)
        {
            spectrogram = std::move (image);
            spectrogramView0 = sourceStart;
            spectrogramView1 = sourceEnd;
            spectrogramLoading = false;
            repaint();
        }

        void setCursor01 (double p)
        {
            keyboardCursor01 = juce::jlimit (0.0, 1.0, p);
            notifyAccessibilityValueChanged();
            repaint();
        }

        void setSample (std::shared_ptr<const juce::AudioBuffer<float>> b)
        {
            if (b.get() != buf.get())
                clearSpectrogram();
            buf = std::move (b);
            if (buf == nullptr || buf->getNumSamples() == 0)
            {
                keyboardCursor01 = 0.0;
                keyboardSelecting = false;
            }
            notifyAccessibilityValueChanged();
            repaint();
        }

        void setMarkers (double start, double end, float attack, float decay, float sustain)
        {
            const bool accessibilityValueChanged = std::abs (start - start01) > 1.0e-6
                                                || std::abs (end - end01) > 1.0e-6;
            start01 = start; end01 = end; att = attack; dec = decay; sus = sustain;
            if (accessibilityValueChanged)
                notifyAccessibilityValueChanged();
            if (drag == Handle::none)
                repaint();
        }

        // Optional read-only grain-cloud guide used by Sampler. Fractions are
        // absolute source positions so the overlay remains correct while the
        // waveform is zoomed. Other WaveEditor owners leave it disabled.
        void setGranularOverlay (bool enabled, double centre, double sprayWidth,
                                 double grainWidth, bool frozen)
        {
            centre = juce::jlimit (0.0, 1.0, centre);
            sprayWidth = juce::jlimit (0.0, 1.0, sprayWidth);
            grainWidth = juce::jlimit (0.0, 1.0, grainWidth);
            if (grainOverlay == enabled
                && std::abs (grainCentre01 - centre) < 1.0e-6
                && std::abs (grainSpray01 - sprayWidth) < 1.0e-6
                && std::abs (grainWidth01 - grainWidth) < 1.0e-6
                && grainFrozen == frozen)
                return;
            grainOverlay = enabled;
            grainCentre01 = centre;
            grainSpray01 = sprayWidth;
            grainWidth01 = grainWidth;
            grainFrozen = frozen;
            repaint();
        }

        void setEnvMax (float maxSec)
        {
            attackMax = decayMax = juce::jmax (0.1f, maxSec);
        }
        void setEnvelopeTimeLimits (float maximumAttackSeconds,
                                    float maximumDecaySeconds)
        {
            attackMax = juce::jmax (0.1f, maximumAttackSeconds);
            decayMax = juce::jmax (0.1f, maximumDecaySeconds);
            repaint();
        }
        void setShowEnvelope (bool s) { showEnv = s; repaint(); }
        void setEnvelopeEditable (bool editable)
        {
            envelopeEditable = editable;
            editAttack = editDecay = editSustain = editable;
            repaint();
        }
        void setEnvelopeHandlesEditable (bool attackEditable, bool decayEditable,
                                         bool sustainEditable)
        {
            editAttack = attackEditable;
            editDecay = decayEditable;
            editSustain = sustainEditable;
            envelopeEditable = editAttack || editDecay || editSustain;
            repaint();
        }

        // Puts the display on a clock. `secondsForWholeSample` is how long the
        // whole sample takes to play at the pitch the owner is showing (0 =
        // not known, which is how the editor starts). With it the display has
        // a time ruler counted from where the sound starts, and the envelope
        // is drawn in that same time, so it follows zoom and shows a decay
        // that outlasts the sample as cut off where the sample ends.
        // `reversed`: the sound starts at the end marker and runs backwards.
        // `playsOnce`: the sound runs once from one marker to the other and
        // stops, so a place on the waveform is also a time. Then the waveform
        // is drawn twice, as recorded and as the envelope leaves it. False
        // for a loop or a grain cloud, where the envelope's time is still
        // true but no longer a place in the sample.
        void setPlayedTime (double secondsForWholeSample, bool reversed = false, bool playsOnce = true)
        {
            secondsForWholeSample = juce::jmax (0.0, secondsForWholeSample);
            if (std::abs (secondsForWholeSample - playedSeconds) < 1.0e-9
                && reversed == playedReversed && playsOnce == playedOnce)
                return;
            playedSeconds = secondsForWholeSample;
            playedReversed = reversed;
            playedOnce = playsOnce;
            repaint();
        }
        bool showsPlayedTime() const noexcept { return playedSeconds > 1.0e-4; }

        void paint (juce::Graphics& g) override
        {
            const auto full = getLocalBounds().toFloat().reduced (1.0f);
            g.setGradientFill ({ pui::bg1, full.getX(), full.getY(),
                                 pui::bg0, full.getX(), full.getBottom(), false });
            g.fillRoundedRectangle (full, 4.0f);
            g.setColour (pui::line);
            g.drawRoundedRectangle (full.reduced (0.5f), 4.0f, 1.0f);

            const bool hasSample = buf != nullptr && buf->getNumSamples() > 0;
            // With a clock (setPlayedTime) the bottom strip is a time ruler
            // and everything else is drawn in the plot above it.
            const bool timed = hasSample && showsPlayedTime();
            const auto r = hasSample ? plotBounds() : full;

            if (timed)
                paintTimeRuler (g, r, full);
            else
            {
                g.setColour (pui::line.withAlpha (0.28f));
                for (int i = 1; i < 8; ++i)
                {
                    const float x = r.getX() + r.getWidth() * (float) i / 8.0f;
                    g.drawVerticalLine ((int) x, r.getY() + 1.0f, r.getBottom() - 1.0f);
                }
            }

            if (! hasSample)
            {
                g.setColour (pui::faint);
                g.drawText ("drag a sample here", getLocalBounds(), juce::Justification::centred);
                if (hasKeyboardFocus (true))
                {
                    g.setColour (pui::accent);
                    g.drawRoundedRectangle (full.reduced (1.5f), 3.0f, 1.5f);
                }
                return;
            }

            const float sx = fracToX (start01);
            const float ex = fracToX (end01);
            const auto clock = playedTime();

            if (displayMode == DisplayMode::spectrogram)
            {
                if (spectrogram.isValid()
                    && std::abs (spectrogramView0 - view0) < 1.0e-6
                    && std::abs (spectrogramView1 - view1) < 1.0e-6)
                {
                    g.setOpacity (1.0f);   // an image takes the opacity of the last colour set
                    g.drawImage (spectrogram, r);
                }
                else
                {
                    g.setColour (pui::faint);
                    g.setFont (juce::FontOptions (12.0f));
                    g.drawText (spectrogramLoading ? "Rendering spectral view..."
                                                   : "Spectral view unavailable",
                                getLocalBounds(), juce::Justification::centred);
                }

                g.setColour (pui::line.withAlpha (0.32f));
                for (int i = 1; i < 8; ++i)
                {
                    const float x = r.getX() + r.getWidth() * (float) i / 8.0f;
                    g.drawVerticalLine ((int) x, r.getY() + 1.0f, r.getBottom() - 1.0f);
                }

                const double maxFrequency = juce::jmin (20000.0, captionRate * 0.49);
                if (maxFrequency > 20.0)
                    for (double frequency : { 20000.0, 10000.0, 5000.0, 1000.0, 200.0, 20.0 })
                    {
                        if (frequency > maxFrequency) continue;
                        const double t = std::log (maxFrequency / frequency)
                                       / std::log (maxFrequency / 20.0);
                        const float y = r.getY() + (float) t * r.getHeight();
                        g.setColour (pui::line.withAlpha (0.38f));
                        g.drawHorizontalLine ((int) y, r.getX(), r.getRight());
                        // On a dark tab, so the label reads over a loud band.
                        const auto label = frequency >= 1000.0
                            ? juce::String (juce::roundToInt (frequency / 1000.0)) + " kHz"
                            : juce::String (juce::roundToInt (frequency)) + " Hz";
                        const juce::Rectangle<int> tab ((int) r.getX() + 16,
                                                        juce::jlimit ((int) r.getY() + 2, (int) r.getBottom() - 26,
                                                                      (int) y + 1),
                                                        44, 13);
                        g.setColour (pui::bg0.withAlpha (0.78f));
                        g.fillRoundedRectangle (tab.toFloat(), 3.0f);
                        g.setColour (pui::dim);
                        g.setFont (juce::FontOptions (10.0f));
                        g.drawText (label, tab, juce::Justification::centred, false);
                    }
            }

            // Highlight the active play region, then dim the trimmed-out parts.
            g.setColour (pui::accent.withAlpha (0.10f));
            g.fillRect (sx, r.getY(), ex - sx, r.getHeight());
            g.setColour (juce::Colours::black.withAlpha (0.55f));
            g.fillRect (r.getX(), r.getY(), sx - r.getX(), r.getHeight());
            g.fillRect (ex, r.getY(), r.getRight() - ex, r.getHeight());

            // Centre line.
            if (displayMode == DisplayMode::waveform)
            {
                g.setColour (pui::text.withAlpha (0.10f));
                g.drawHorizontalLine ((int) r.getCentreY(), r.getX(), r.getRight());
            }

            // Waveform (min/max per pixel column) — bright in the region, dim outside.
            // Where a place in the sample is also a time (a clock, and the
            // sound running through once), the region is drawn twice: the
            // sample as recorded in the "before" grey, and over it the sample
            // as the envelope leaves it in the "after" green.
            const int n = buf->getNumSamples();
            const bool shaped = timed && showEnv && playedOnce;
            if (displayMode == DisplayMode::waveform)
            {
                const float midY = r.getCentreY();
                const float h    = r.getHeight() * 0.45f;
                for (int x = (int) r.getX(); x < (int) r.getRight(); ++x)
                {
                    const int a = juce::jlimit (0, n, (int) (xToFrac ((float) x)       * n));
                    const int b = juce::jlimit (0, n, (int) (xToFrac ((float) (x + 1)) * n));
                    float mn = 0.0f, mx = 0.0f;
                    for (int i = a; i < b && i < n; ++i)
                    {
                        const float v = buf->getSample (0, i);
                        mn = juce::jmin (mn, v); mx = juce::jmax (mx, v);
                    }
                    const bool inside = (float) x >= sx && (float) x <= ex;
                    g.setColour (! inside ? pui::faint.withAlpha (0.62f)
                                 : shaped ? pui::before.withAlpha (0.50f)
                                          : pui::accent2.withAlpha (0.92f));
                    g.drawVerticalLine (x, midY - mx * h, midY - mn * h + 1.0f);
                    if (shaped && inside)
                    {
                        const float level = envelopeLevelAt (clock.secondsAt ((float) x + 0.5f), att, dec, sus);
                        if (level > 0.004f)
                        {
                            g.setColour (pui::after.withAlpha (0.95f));
                            g.drawVerticalLine (x, midY - mx * h * level, midY - mn * h * level + 1.0f);
                        }
                    }
                }
            }

            // Granular source guide: the translucent band is position spray,
            // the brighter capsule is one grain's width, and the centre line
            // identifies the frozen/scan origin. It is deliberately passive;
            // the attached controls remain the keyboard-accessible editors.
            if (grainOverlay && displayMode == DisplayMode::waveform)
            {
                const float centre = fracToX (grainCentre01);
                const float sprayL = fracToX (grainCentre01 - grainSpray01 * 0.5);
                const float sprayR = fracToX (grainCentre01 + grainSpray01 * 0.5);
                const float grainL = fracToX (grainCentre01 - grainWidth01 * 0.5);
                const float grainR = fracToX (grainCentre01 + grainWidth01 * 0.5);
                const float left = juce::jmax (r.getX(), juce::jmin (sprayL, sprayR));
                const float right = juce::jmin (r.getRight(), juce::jmax (sprayL, sprayR));
                g.setColour (pui::accent.withAlpha (0.13f));
                g.fillRoundedRectangle ({ left, r.getY() + 4.0f,
                                          juce::jmax (1.0f, right - left),
                                          r.getHeight() - 8.0f }, 4.0f);
                const float grainLeft = juce::jmax (r.getX(), juce::jmin (grainL, grainR));
                const float grainRight = juce::jmin (r.getRight(), juce::jmax (grainL, grainR));
                if (grainRight > grainLeft)
                {
                    g.setColour (pui::warn.withAlpha (0.22f));
                    g.fillRoundedRectangle ({ grainLeft, r.getY() + r.getHeight() * 0.30f,
                                              grainRight - grainLeft,
                                              r.getHeight() * 0.40f }, 4.0f);
                }
                g.setColour (pui::warn.withAlpha (0.9f));
                if (grainFrozen)
                    g.drawVerticalLine ((int) centre, r.getY() + 3.0f, r.getBottom() - 3.0f);
                else
                    for (float y = r.getY() + 4.0f; y < r.getBottom() - 2.0f; y += 6.0f)
                        g.fillRect (centre - 0.75f, y, 1.5f, 3.0f);
            }

            // Amp envelope: attack and decay move horizontally; sustain moves
            // vertically. Release remains an ordinary control because its
            // position begins at note-off, not at a fixed point in the sample.
            // The top of the plot is full level and the bottom is silence.
            if (showEnv && displayMode == DisplayMode::waveform)
            {
                const float top = r.getY() + 3.0f;
                const float bottom = r.getBottom() - 3.0f;
                const auto geometry = currentEnvelopeGeometry();
                const auto shown = shownEnvelopePoints();
                juce::Path env;
                g.saveState();
                g.reduceClipRegion (r.toNearestInt());
                if (timed)
                {
                    // In the sample's own time: one second of envelope is as
                    // wide as one second of waveform, at any zoom. Where the
                    // sample runs out before the envelope is done, the line
                    // stops there, and drops to silence if the sound does.
                    const float length = std::abs (clock.farX - clock.nearX) / clock.pixelsPerSecond;
                    const auto yFor = [top, bottom] (float level)
                    {
                        return juce::jmap (juce::jlimit (0.0f, 1.0f, level), 0.0f, 1.0f, bottom, top);
                    };
                    const float endLevel = envelopeLevelAt (length, att, dec, sus);
                    env.startNewSubPath (clock.nearX, bottom);
                    if (att < length)
                    {
                        if (att > 0.0f || dec > 0.0f)
                            env.lineTo (clock.xAt (juce::jmax (0.0f, att)), top);
                        if (att + dec < length)
                            env.lineTo (clock.xAt (juce::jmax (0.0f, att) + juce::jmax (0.0f, dec)), yFor (sus));
                    }
                    env.lineTo (clock.farX, yFor (endLevel));
                    if (playedOnce && endLevel > 0.004f)
                        env.lineTo (clock.farX, bottom);
                    g.setColour (pui::setPoint.withAlpha (0.95f));
                    g.strokePath (env, juce::PathStrokeType (1.6f));

                    // Sustain is never reached inside the sample: its point
                    // still marks the level, on a dotted line of its own.
                    if (editSustain && att + dec >= length)
                    {
                        g.setColour (pui::setPoint.withAlpha (0.45f));
                        const float dots[] { 2.0f, 3.0f };
                        g.drawDashedLine ({ shown.sustain.x, shown.sustain.y, clock.farX, shown.sustain.y },
                                          dots, 2, 1.0f);
                    }
                }
                else
                {
                    env.startNewSubPath (sx, bottom);
                    env.lineTo (geometry.attack);
                    env.lineTo (geometry.decay);
                    env.lineTo (ex, geometry.decay.y);
                    g.setColour (pui::accent2.withAlpha (0.85f));
                    g.strokePath (env, juce::PathStrokeType (1.5f));
                }
                g.restoreState();

                if (envelopeEditable)
                {
                    if (drag == Handle::envAttack || drag == Handle::envDecay
                        || drag == Handle::envSustain)
                    {
                        juce::String value;
                        if (drag == Handle::envAttack) value = "Attack " + juce::String (att, 3) + " s";
                        if (drag == Handle::envDecay) value = "Decay " + juce::String (dec, 3) + " s";
                        if (drag == Handle::envSustain) value = "Sustain " + juce::String (juce::roundToInt (sus * 100.0f)) + "%";
                        const auto tagColour = timed ? pui::setPoint : pui::accent2;
                        auto tag = juce::Rectangle<float> (r.getX() + 7.0f, r.getY() + 7.0f,
                                                          124.0f, 17.0f);
                        g.setColour (pui::bg0.withAlpha (0.94f));
                        g.fillRoundedRectangle (tag, 3.0f);
                        g.setColour (tagColour);
                        g.drawRoundedRectangle (tag, 3.0f, 1.0f);
                        g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                        g.drawText (value, tag.toNearestInt(), juce::Justification::centred);
                    }
                }
            }

            // Selection overlay: a translucent violet band with edge ticks and a
            // duration caption — the region the Process ops will act on.
            if (selValid)
            {
                const float ax = fracToX (selA), bx = fracToX (selB);
                g.setColour (pui::accent.withAlpha (0.18f));
                g.fillRect (ax, r.getY(), bx - ax, r.getHeight());
                g.setColour (pui::accent.withAlpha (0.9f));
                g.drawVerticalLine ((int) ax, r.getY(), r.getBottom());
                g.drawVerticalLine ((int) bx, r.getY(), r.getBottom());

                juce::String cap;
                if (captionRate > 0.0 && buf != nullptr)
                    cap = "sel " + juce::String ((selB - selA) * buf->getNumSamples() / captionRate, 2) + "s";
                else
                    cap = "sel " + juce::String (juce::roundToInt ((selB - selA) * 100.0)) + "%";
                g.setFont (juce::FontOptions (10.0f));
                g.drawText (cap, (int) juce::jmin (ax, bx), (int) r.getY() + 2,
                            (int) std::abs (bx - ax) + 60, 12, juce::Justification::left);
            }

            // Playhead (accent line) while the owner is playing.
            if (playhead01 >= 0.0 && playhead01 <= 1.0)
            {
                const float px = fracToX (playhead01);
                g.setColour (pui::accent);
                g.fillRect (px - 0.75f, r.getY(), 1.5f, r.getHeight());
            }

            // Keyboard cursor remains visible while transport playback updates
            // the separate playhead. Its dashed line avoids confusing the two.
            if (hasKeyboardFocus (true))
            {
                const float x = fracToX (keyboardCursor01);
                g.setColour (pui::warn.withAlpha (0.95f));
                for (float y = r.getY() + 2.0f; y < r.getBottom(); y += 6.0f)
                    g.fillRect (x - 0.75f, y, 1.5f, juce::jmin (3.0f, r.getBottom() - y));
            }

            // Source-level warp anchors. The diamond is deliberately distinct
            // from the trim flags: it pins a transient to the musical grid, it
            // does not crop the file.
            for (size_t i = 0; i < warpMarkers.size(); ++i)
            {
                const float x = fracToX (warpMarkers[i]);
                if (x < r.getX() - 5.0f || x > r.getRight() + 5.0f) continue;
                const bool hot = (int) i == warpDrag || (int) i == warpHover;
                const auto colour = pui::warn;
                g.setColour (colour.withAlpha (hot ? 0.95f : 0.70f));
                const float width = hot ? 1.8f : 1.1f;
                g.fillRect (x - width * 0.5f, r.getY() + 7.0f, width, r.getHeight() - 7.0f);
                juce::Path diamond;
                diamond.startNewSubPath (x, r.getY() + 1.0f);
                diamond.lineTo (x + 5.0f, r.getY() + 6.0f);
                diamond.lineTo (x, r.getY() + 11.0f);
                diamond.lineTo (x - 5.0f, r.getY() + 6.0f);
                diamond.closeSubPath();
                g.fillPath (diamond);
            }

            drawHandle (g, sx, pui::accent2, true,  drag == Handle::start || hover == Handle::start);
            drawHandle (g, ex, pui::danger, false, drag == Handle::end   || hover == Handle::end);

            // Start / end position readout, each on a dark tab so it reads
            // over the waveform and the envelope line.
            {
                const juce::Font font (juce::FontOptions (10.0f));
                g.setFont (font);
                const auto readout = [&] (const juce::String& words, juce::Colour colour, bool atLeft)
                {
                    const int width = juce::GlyphArrangement::getStringWidthInt (font, words) + 8;
                    const juce::Rectangle<int> tab (atLeft ? (int) r.getX() + 3 : (int) r.getRight() - 3 - width,
                                                    (int) r.getBottom() - 15, width, 13);
                    g.setColour (pui::bg0.withAlpha (0.72f));
                    g.fillRoundedRectangle (tab.toFloat(), 3.0f);
                    g.setColour (colour);
                    g.drawText (words, tab, juce::Justification::centred, false);
                };
                readout ("Start " + juce::String (juce::roundToInt (start01 * 100.0)) + "%", pui::accent2, true);
                readout ("End " + juce::String (juce::roundToInt (end01 * 100.0)) + "%", pui::danger, false);
            }

            // Envelope nodes stay above trim flags, selections, warp lines and
            // the read-outs; zero-time attacks commonly share the start
            // marker's x position.
            if (envelopeEditable && showEnv && displayMode == DisplayMode::waveform)
            {
                const auto geometry = shownEnvelopePoints();
                const auto colour = timed ? pui::setPoint : pui::accent2;
                if (editAttack)  drawEnvelopeNode (g, geometry.attack, "A", Handle::envAttack, colour);
                if (editDecay)   drawEnvelopeNode (g, geometry.decay, "D", Handle::envDecay, colour);
                if (editSustain) drawEnvelopeNode (g, geometry.sustain, "S", Handle::envSustain, colour);
            }

            if (hasKeyboardFocus (true))
            {
                g.setColour (pui::accent);
                g.drawRoundedRectangle (full.reduced (1.5f), 3.0f, 1.5f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            grabKeyboardFocus();
            keyboardCursor01 = juce::jlimit (0.0, 1.0, xToFrac (e.position.x));
            keyboardSelecting = false;
            warpDrag = warpMarkerAt (e.position.x);
            if (warpDrag >= 0)
            {
                if (e.mods.isPopupMenu())
                {
                    if (onWarpMarkerRemoved) onWarpMarkerRemoved (warpDrag);
                    warpDrag = -1;
                }
                else if (onWarpMarkerDragStarted)
                    onWarpMarkerDragStarted();
                return;
            }
            drag = handleAt (e.position);
            // On the clock, a point keeps the place under the pointer it was
            // grabbed by, so it does not jump as the drag starts. A point
            // waiting at the end of the sample (its real time is further on)
            // goes to the pointer instead.
            envelopeGrabOffset = 0.0f;
            if (showsPlayedTime() && (drag == Handle::envAttack || drag == Handle::envDecay))
            {
                const float realX = playedTime().xAt (drag == Handle::envAttack ? att : att + dec);
                if (std::abs (e.position.x - realX) <= 2.0f * grabReach)
                    envelopeGrabOffset = e.position.x - realX;
            }
            if (isEnvelopeHandle (drag) && onEnvelopeDragStarted)
                onEnvelopeDragStarted (envelopeParameterFor (drag));
            if (drag == Handle::none)   // body press: a drag becomes a selection
            {
                selecting = true;
                selAnchor = juce::jlimit (0.0, 1.0, xToFrac (e.position.x));
            }
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            const double f = juce::jlimit (0.0, 1.0, xToFrac (e.position.x));

            if (warpDrag >= 0 && warpDrag < (int) warpMarkers.size())
            {
                warpMarkers[(size_t) warpDrag] = f;
                if (onWarpMarkerMoved) onWarpMarkerMoved (warpDrag, f);
                repaint();
                return;
            }

            if (selecting)
            {
                selA = juce::jmin (selAnchor, f);
                selB = juce::jmax (selAnchor, f);
                selValid = (selB - selA) > 1.0e-4;
                repaint();
                return;
            }
            if (drag == Handle::none)
                return;
            if (drag == Handle::start)
            {
                start01 = juce::jmin (f, end01 - 0.001);
                if (onStartChanged) onStartChanged (start01);
            }
            else if (drag == Handle::end)
            {
                end01 = juce::jmax (f, start01 + 0.001);
                if (onEndChanged) onEndChanged (end01);
            }
            else if (drag == Handle::envAttack || drag == Handle::envDecay)
            {
                const auto r = plotBounds();
                const float sx = fracToX (start01), ex = fracToX (end01);
                const float span = juce::jmax (1.0f, r.getWidth() * 0.45f);
                if (showsPlayedTime())
                {
                    // On the clock a point's time is the pointer's time since
                    // the sound started (less where on the point it was grabbed).
                    const float seconds = playedTime().secondsAt (e.position.x - envelopeGrabOffset);
                    if (drag == Handle::envAttack)
                    {
                        att = juce::jlimit (0.0f, attackMax, seconds);
                        if (onAttackChanged) onAttackChanged (att);
                    }
                    else
                    {
                        dec = juce::jlimit (0.0f, decayMax, seconds - att);
                        if (onDecayChanged) onDecayChanged (dec);
                    }
                }
                else if (drag == Handle::envAttack)
                {
                    att = juce::jlimit (0.0f, attackMax,
                        (e.position.x - sx) / span * attackMax);
                    if (onAttackChanged) onAttackChanged (att);
                }
                else
                {
                    const auto geometry = envelopeGeometry (
                        r, sx, ex, att, dec, sus, attackMax, decayMax);
                    dec = juce::jlimit (0.0f, decayMax,
                        (e.position.x - geometry.attack.x) / span * decayMax);
                    if (onDecayChanged) onDecayChanged (dec);
                }
            }
            else if (drag == Handle::envSustain)
            {
                const auto r = plotBounds();
                const float top = r.getY() + 3.0f;
                const float bottom = juce::jmax (top + 1.0f, r.getBottom() - 3.0f);
                sus = juce::jlimit (0.0f, 1.0f, (bottom - e.position.y) / (bottom - top));
                if (onSustainChanged) onSustainChanged (sus);
            }
            repaint();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (selecting)
            {
                selecting = false;
                if (! e.mouseWasDraggedSinceMouseDown())
                {
                    clearSelection();   // plain click empties the selection
                    if (onCursorPlaced)
                        onCursorPlaced (juce::jlimit (0.0, 1.0, xToFrac (e.position.x)));
                }
                else if (selValid && buf != nullptr && buf->getNumSamples() > 1)
                {
                    // Snap the edges to zero crossings so region processing
                    // splices without clicks.
                    const int n = buf->getNumSamples();
                    const int a = audioedit::nearestZeroCrossing (*buf, 0, (int) (selA * n), 256);
                    const int b = audioedit::nearestZeroCrossing (*buf, 0, (int) (selB * n), 256);
                    selA = juce::jlimit (0.0, 1.0, (double) a / n);
                    selB = juce::jlimit (0.0, 1.0, (double) b / n);
                    selValid = (selB - selA) > 1.0e-4;
                    if (onSelectionChanged) onSelectionChanged (selA, selB, selValid);
                    repaint();
                }
            }
            if (isEnvelopeHandle (drag) && onEnvelopeDragEnded)
                onEnvelopeDragEnded (envelopeParameterFor (drag));

            // Pressing a marker without moving it offers to remove it: the
            // route for a pointer with no right button.
            if (warpDrag >= 0 && ! e.mouseWasDraggedSinceMouseDown() && ! e.mods.isPopupMenu()
                && onWarpMarkerRemoved)
            {
                juce::PopupMenu menu;
                menu.addItem (1, "Remove marker");
                menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this)
                                        .withMousePosition().withMinimumNumColumns (1),
                    [safe = juce::Component::SafePointer<WaveEditor> (this), marker = warpDrag] (int chosen)
                    {
                        if (chosen == 1 && safe != nullptr && safe->onWarpMarkerRemoved
                            && marker < (int) safe->warpMarkers.size())
                            safe->onWarpMarkerRemoved (marker);
                    });
            }
            drag = Handle::none;
            warpDrag = -1;
            notifyAccessibilityValueChanged();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (! e.mods.isPopupMenu() && warpMarkerAt (e.position.x) < 0
                && onWarpMarkerAdded)
                onWarpMarkerAdded (juce::jlimit (0.0, 1.0, xToFrac (e.position.x)));
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const Handle h = handleAt (e.position);
            const int wh = warpMarkerAt (e.position.x);
            setMouseCursor (h == Handle::envSustain ? juce::MouseCursor::UpDownResizeCursor
                            : h != Handle::none || wh >= 0
                                ? juce::MouseCursor::LeftRightResizeCursor
                                : juce::MouseCursor::NormalCursor);
            if (h != hover) { hover = h; repaint(); }
            if (wh != warpHover) { warpHover = wh; repaint(); }
        }
        // The handles carry one letter each (A, D, S) or none, so what the
        // one under the pointer is and how it moves is said in words.
        juce::String getTooltip() override
        {
            switch (hover)
            {
                case Handle::envAttack:  return "Attack: drag left or right to set how long the sound takes to rise";
                case Handle::envDecay:   return "Decay: drag left or right to set how long it takes to fall to the sustain level";
                case Handle::envSustain: return "Sustain: drag up or down to set the level held while the key is down";
                case Handle::start:      return "Start marker: drag to move where the region begins";
                case Handle::end:        return "End marker: drag to move where the region ends";
                case Handle::none:       break;
            }
            return {};
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hover != Handle::none || warpHover >= 0)
            { hover = Handle::none; warpHover = -1; repaint(); }
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (buf == nullptr || buf->getNumSamples() == 0)
                return false;

            const auto mods = key.getModifiers();
            const bool extendSelection = mods.isShiftDown();
            const double step = mods.isAltDown() ? 0.001
                              : (mods.isCommandDown() || mods.isCtrlDown()) ? 0.05
                              : 0.01;
            double next = keyboardCursor01;
            bool moved = true;

            if (key.getKeyCode() == juce::KeyPress::leftKey)       next -= step;
            else if (key.getKeyCode() == juce::KeyPress::rightKey) next += step;
            else if (key.getKeyCode() == juce::KeyPress::homeKey)  next = 0.0;
            else if (key.getKeyCode() == juce::KeyPress::endKey)   next = 1.0;
            else moved = false;

            if (moved)
            {
                if (extendSelection && ! keyboardSelecting)
                {
                    keyboardSelectionAnchor = keyboardCursor01;
                    keyboardSelecting = true;
                }
                else if (! extendSelection)
                {
                    keyboardSelecting = false;
                }

                keyboardCursor01 = juce::jlimit (0.0, 1.0, next);
                if (extendSelection)
                {
                    selA = juce::jmin (keyboardSelectionAnchor, keyboardCursor01);
                    selB = juce::jmax (keyboardSelectionAnchor, keyboardCursor01);
                    selValid = (selB - selA) > 1.0e-4;
                    if (onSelectionChanged)
                        onSelectionChanged (selA, selB, selValid);
                }
                notifyAccessibilityValueChanged();
                repaint();
                return true;
            }

            const auto character = key.getTextCharacter();
            if (key == juce::KeyPress::returnKey)
            {
                if (! onCursorPlaced) return false;
                onCursorPlaced (keyboardCursor01);
                notifyAccessibilityValueChanged();
                return true;
            }
            if (character == '[')
            {
                if (! onStartChanged) return false;
                start01 = juce::jmin (keyboardCursor01, end01 - 0.001);
                onStartChanged (start01);
                notifyAccessibilityValueChanged();
                repaint();
                return true;
            }
            if (character == ']')
            {
                if (! onEndChanged) return false;
                end01 = juce::jmax (keyboardCursor01, start01 + 0.001);
                onEndChanged (end01);
                notifyAccessibilityValueChanged();
                repaint();
                return true;
            }
            if (character == 'w' || character == 'W')
            {
                if (! onWarpMarkerAdded) return false;
                onWarpMarkerAdded (keyboardCursor01);
                return true;
            }
            if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
            {
                if (! onWarpMarkerRemoved || warpMarkers.empty()) return false;
                const auto nearest = std::min_element (
                    warpMarkers.begin(), warpMarkers.end(),
                    [this] (double a, double b)
                    {
                        return std::abs (a - keyboardCursor01)
                             < std::abs (b - keyboardCursor01);
                    });
                onWarpMarkerRemoved ((int) std::distance (warpMarkers.begin(), nearest));
                return true;
            }
            if (key == juce::KeyPress::escapeKey && selValid)
            {
                keyboardSelecting = false;
                clearSelection();
                return true;
            }
            return false;
        }

        void focusGained (juce::Component::FocusChangeType) override { repaint(); }
        void focusLost   (juce::Component::FocusChangeType) override
        {
            keyboardSelecting = false;
            repaint();
        }

        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
        {
            struct Value final : juce::AccessibilityTextValueInterface
            {
                explicit Value (WaveEditor& editorToUse) : editor (editorToUse) {}
                bool isReadOnly() const override { return true; }
                juce::String getCurrentValueAsString() const override
                {
                    return editor.accessibilityValueText();
                }
                void setValueAsString (const juce::String&) override {}
                WaveEditor& editor;
            };

            juce::AccessibilityActions actions;
            actions.addAction (juce::AccessibilityActionType::focus,
                               [this] { grabKeyboardFocus(); });
            actions.addAction (juce::AccessibilityActionType::press,
                               [this]
                               {
                                   grabKeyboardFocus();
                                   if (onCursorPlaced) onCursorPlaced (keyboardCursor01);
                               });
            return std::make_unique<juce::AccessibilityHandler> (
                *this, juce::AccessibilityRole::group, std::move (actions),
                juce::AccessibilityHandler::Interfaces { std::make_unique<Value> (*this) });
        }

        // Zoom for a host's own buttons. A factor under 1 zooms in. The view
        // centres on the place last pressed while that is showing, so with no
        // wheel to scroll by, pressing a spot and zooming in goes there.
        void zoomBy (double factor)
        {
            const bool cursorShowing = keyboardCursor01 >= view0 && keyboardCursor01 <= view1;
            const double centre = cursorShowing ? keyboardCursor01 : (view0 + view1) * 0.5;
            const double span = juce::jlimit (kMinSpan, 1.0, (view1 - view0) * factor);
            view0 = centre - span * 0.5;
            view1 = view0 + span;
            clampView();
            if (onViewChanged) onViewChanged (view0, view1);
            repaint();
        }
        bool isZoomedIn() const noexcept   { return view1 - view0 < 0.999; }

        // Ctrl/Cmd + wheel zooms the active view around the cursor; a plain wheel
        // scrolls the visible window horizontally (matches the timeline editors).
        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            const double span = view1 - view0;
            if (e.mods.isCommandDown() || e.mods.isCtrlDown())
            {
                const double anchor   = juce::jlimit (0.0, 1.0, xToFrac (e.position.x));
                const double newSpan  = juce::jlimit (kMinSpan, 1.0, span * (1.0 - (double) wheel.deltaY * 1.5));
                const double anchorPx = (anchor - view0) / juce::jmax (1.0e-4, span);   // cursor's 0..1 across the view
                view0 = anchor - anchorPx * newSpan;
                view1 = view0 + newSpan;
            }
            else
            {
                const float d = wheel.deltaX != 0.0f ? wheel.deltaX : wheel.deltaY;
                const double shift = -(double) d * span * 0.25;
                view0 += shift; view1 += shift;
            }
            clampView();
            if (onViewChanged) onViewChanged (view0, view1);
            repaint();
        }

    private:
        static constexpr double kMinSpan = 0.01;   // max zoom: 1% of the sample fills the view

        // How near a press must be to grab a handle, an envelope point or a
        // marker: half a full-size control either side.
        static constexpr float grabReach = (float) pui::knobgrid::control * 0.5f;

        // Keep the view window inside [0,1] without changing its span.
        void clampView()
        {
            double span = juce::jlimit (kMinSpan, 1.0, view1 - view0);
            view0 = juce::jlimit (0.0, 1.0 - span, view0);
            view1 = view0 + span;
        }

        juce::String accessibilityValueText() const
        {
            auto text = waveEditorAccessibilityText (
                buf != nullptr && buf->getNumSamples() > 0,
                keyboardCursor01, start01, end01, selValid, selA, selB,
                (int) warpMarkers.size());
            if (envelopeEditable && buf != nullptr && buf->getNumSamples() > 0)
                text << ", amp envelope attack " << juce::String (att, 3)
                     << " seconds, decay " << juce::String (dec, 3)
                     << " seconds, sustain " << juce::String (sus * 100.0f, 0)
                     << " percent; envelope knobs provide keyboard editing";
            if (grainOverlay)
                text << ", granular " << (grainFrozen ? "freeze" : "scan")
                     << " centred at " << juce::String (grainCentre01 * 100.0, 0)
                     << " percent; grain controls provide keyboard editing";
            return text;
        }

        void notifyAccessibilityValueChanged()
        {
            if (auto* handler = getAccessibilityHandler())
                handler->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
        }

        enum class Handle { none, start, end, envAttack, envDecay, envSustain };

        static bool isEnvelopeHandle (Handle handle)
        {
            return handle == Handle::envAttack || handle == Handle::envDecay
                || handle == Handle::envSustain;
        }

        static EnvelopeParameter envelopeParameterFor (Handle handle)
        {
            return handle == Handle::envAttack ? EnvelopeParameter::attack
                 : handle == Handle::envDecay ? EnvelopeParameter::decay
                                              : EnvelopeParameter::sustain;
        }

        Handle handleAt (juce::Point<float> position) const
        {
            if (envelopeEditable && showEnv && displayMode == DisplayMode::waveform)
            {
                const auto geometry = shownEnvelopePoints();   // where they are drawn
                // The nearest envelope point within reach, not the first one
                // tested: with full-size reach two points can both be in range.
                Handle nearest = Handle::none;
                float nearestDistance = grabReach;
                const auto consider = [&] (bool editable, juce::Point<float> point, Handle handle)
                {
                    const float distance = point.getDistanceFrom (position);
                    if (editable && distance <= nearestDistance)
                    {
                        nearestDistance = distance;
                        nearest = handle;
                    }
                };
                consider (editAttack, geometry.attack, Handle::envAttack);
                consider (editDecay, geometry.decay, Handle::envDecay);
                consider (editSustain, geometry.sustain, Handle::envSustain);
                if (nearest != Handle::none)
                    return nearest;
            }
            // Where the start and end are something the host edits, their
            // handles have a full-size grab zone. Elsewhere they keep the
            // narrow one, so a selection can start close to either edge.
            const float trimReach = (onStartChanged || onEndChanged) ? grabReach : 9.0f;
            const float toStart = std::abs (position.x - fracToX (start01));
            const float toEnd   = std::abs (position.x - fracToX (end01));
            if (toStart < trimReach && toStart <= toEnd) return Handle::start;
            if (toEnd < trimReach)                       return Handle::end;
            if (toStart < trimReach)                     return Handle::start;
            return Handle::none;
        }

        // Big enough for its letter to be read (10 pt). The grab zone is
        // grabReach whatever is drawn.
        void drawEnvelopeNode (juce::Graphics& g, juce::Point<float> point,
                               const juce::String& label, Handle handle, juce::Colour colour)
        {
            const bool hot = drag == handle || hover == handle;
            const float radius = hot ? 8.0f : 7.0f;
            juce::Rectangle<float> node (point.x - radius, point.y - radius,
                                         radius * 2.0f, radius * 2.0f);
            g.setColour (pui::bg0.withAlpha (0.88f));
            g.fillEllipse (node.expanded (1.5f));
            g.setColour (hot ? colour.brighter (0.6f) : colour);
            g.fillEllipse (node);
            g.setColour (pui::bg0);
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (label, node.toNearestInt(), juce::Justification::centred, false);
        }

        // ── The clock (setPlayedTime) ────────────────────────────────────────
        static constexpr float rulerHeight = 14.0f;

        // Where the waveform, handles and envelope are drawn: everything but
        // the time ruler, which is only there once the owner has set a clock.
        juce::Rectangle<float> plotBounds() const
        {
            const auto full = getLocalBounds().toFloat().reduced (1.0f);
            return showsPlayedTime() ? full.withTrimmedBottom (juce::jmin (rulerHeight, full.getHeight() * 0.4f))
                                     : full;
        }

        // Time since the sound started, against x. The sound starts at the
        // start marker, or at the end marker when it plays backwards.
        struct PlayedTime
        {
            float nearX = 0.0f, farX = 1.0f, pixelsPerSecond = 1.0f, direction = 1.0f;
            float secondsAt (float x) const noexcept  { return (x - nearX) * direction / pixelsPerSecond; }
            float xAt (float seconds) const noexcept  { return nearX + direction * seconds * pixelsPerSecond; }
        };

        PlayedTime playedTime() const
        {
            const auto r = plotBounds();
            const double span = juce::jmax (1.0e-4, view1 - view0);
            PlayedTime time;
            time.nearX = fracToX (playedReversed ? end01 : start01);
            time.farX = fracToX (playedReversed ? start01 : end01);
            time.direction = playedReversed ? -1.0f : 1.0f;
            time.pixelsPerSecond = juce::jmax (
                1.0e-3f, (float) (r.getWidth() / (span * juce::jmax (1.0e-4, playedSeconds))));
            return time;
        }

        // Where the envelope's points are drawn and grabbed: their places on
        // the line, moved only as far as it takes to show each one whole
        // inside the plot and clear of the others. Without this a point at
        // full level is cut by the top edge, and a zero attack with a short
        // decay puts A and D on top of each other.
        EnvelopeGeometry shownEnvelopePoints() const
        {
            auto points = currentEnvelopeGeometry();
            const auto room = plotBounds().reduced (9.5f);   // a hot point's radius, and a little
            const bool fits = room.getWidth() > 0.0f && room.getHeight() > 0.0f;
            const auto inside = [&] (juce::Point<float> point) { return fits ? room.getConstrainedPoint (point) : point; };
            points.attack = inside (points.attack);
            points.decay = inside (points.decay);
            points.sustain = inside (points.sustain);

            const float apart = 17.0f;   // two 14 px points with a gap
            const float along = showsPlayedTime() && playedReversed ? -1.0f : 1.0f;
            const auto clear = [&] (juce::Point<float>& moving, juce::Point<float> fixed)
            {
                if (moving.getDistanceFrom (fixed) >= apart) return;
                const float dy = moving.y - fixed.y;
                const float dx = std::sqrt (juce::jmax (0.0f, apart * apart - dy * dy));
                auto moved = inside ({ fixed.x + along * dx, moving.y });       // further along the sound
                if (moved.getDistanceFrom (fixed) < apart - 0.5f)
                    moved = inside ({ fixed.x - along * dx, moving.y });        // no room there: before it
                moving = moved;
            };
            if (editDecay && editAttack)   clear (points.decay, points.attack);
            for (int pass = 0; pass < 2 && editSustain; ++pass)
            {
                if (editDecay)  clear (points.sustain, points.decay);
                if (editAttack) clear (points.sustain, points.attack);
            }
            return points;
        }

        EnvelopeGeometry currentEnvelopeGeometry() const
        {
            const auto r = plotBounds();
            if (showsPlayedTime())
            {
                const auto time = playedTime();
                return timedEnvelopeGeometry (r, time.nearX, time.farX, att, dec, sus, time.pixelsPerSecond);
            }
            return envelopeGeometry (r, fracToX (start01), fracToX (end01), att, dec, sus,
                                     attackMax, decayMax);
        }

        // Grid lines through the plot and their times in the strip under it,
        // counted from where the sound starts. The step is 1, 2 or 5 of a
        // power of ten, chosen so the labels have room at the current zoom.
        void paintTimeRuler (juce::Graphics& g, juce::Rectangle<float> plot, juce::Rectangle<float> full) const
        {
            const auto time = playedTime();
            const auto footer = full.withTop (plot.getBottom());
            g.setColour (pui::line.withAlpha (0.7f));
            g.drawHorizontalLine ((int) plot.getBottom(), full.getX() + 1.0f, full.getRight() - 1.0f);

            const double roughStep = 76.0 / (double) time.pixelsPerSecond;
            const double decade = std::pow (10.0, std::floor (std::log10 (roughStep)));
            double step = decade * 10.0;
            for (const double multiple : { 1.0, 2.0, 5.0 })
                if (decade * multiple >= roughStep) { step = decade * multiple; break; }

            const double atLeft = time.secondsAt (plot.getX()), atRight = time.secondsAt (plot.getRight());
            const double first = juce::jmax (0.0, juce::jmin (atLeft, atRight));
            const double last = juce::jmax (atLeft, atRight);
            const bool inSeconds = step >= 0.1;
            const double shownStep = inSeconds ? step : step * 1000.0;
            const int decimals = shownStep >= 1.0 ? 0 : shownStep >= 0.1 ? 1 : shownStep >= 0.01 ? 2 : 3;

            g.setFont (juce::FontOptions (10.0f));
            auto tick = (juce::int64) std::ceil (first / step - 1.0e-6);
            for (int drawn = 0; drawn < 64; ++drawn, ++tick)
            {
                const double seconds = (double) tick * step;
                if (seconds > last) break;
                const float x = time.xAt ((float) seconds);
                if (x < plot.getX() - 0.5f || x > plot.getRight() + 0.5f) continue;
                g.setColour (pui::line.withAlpha (0.34f));
                g.drawVerticalLine ((int) x, plot.getY() + 1.0f, plot.getBottom());
                g.setColour (pui::line);
                g.drawVerticalLine ((int) x, footer.getY(), footer.getBottom() - 1.0f);

                const double shown = inSeconds ? seconds : seconds * 1000.0;
                const auto label = tick == 0 ? juce::String ("0")
                    : (decimals == 0 ? juce::String (juce::roundToInt (shown)) : juce::String (shown, decimals))
                          + (inSeconds ? " s" : " ms");
                const int width = 60;
                const int left = time.direction > 0.0f ? (int) x + 4 : (int) x - 4 - width;
                if (left < (int) footer.getX() + 2 || left + width > (int) footer.getRight() - 2) continue;
                g.setColour (pui::dim);
                g.drawText (label, left, (int) footer.getY() + 1, width, (int) footer.getHeight() - 2,
                            time.direction > 0.0f ? juce::Justification::centredLeft
                                                  : juce::Justification::centredRight, false);
            }
        }

        int warpMarkerAt (float x) const
        {
            int nearest = -1;
            float nearestDistance = grabReach;
            for (int i = 0; i < (int) warpMarkers.size(); ++i)
            {
                const float distance = std::abs (x - fracToX (warpMarkers[(size_t) i]));
                if (distance < nearestDistance)
                {
                    nearestDistance = distance;
                    nearest = i;
                }
            }
            return nearest;
        }

        float  fracToX (double f) const
        {
            auto r = getLocalBounds().toFloat().reduced (1.0f);
            const double span = juce::jmax (1.0e-4, view1 - view0);
            return r.getX() + (float) ((f - view0) / span) * r.getWidth();
        }
        double xToFrac (float x) const
        {
            auto r = getLocalBounds().toFloat().reduced (1.0f);
            const double span = juce::jmax (1.0e-4, view1 - view0);
            return view0 + (double) (x - r.getX()) / r.getWidth() * span;
        }

        void drawHandle (juce::Graphics& g, float x, juce::Colour c, bool isStart, bool hot)
        {
            auto r = plotBounds();
            g.setColour (c.withAlpha (hot ? 1.0f : 0.85f));
            g.fillRect (x - (hot ? 1.5f : 1.0f), r.getY(), hot ? 3.0f : 2.0f, r.getHeight());

            // Grip flag on the inward side, with two notch lines and a pointer.
            const float fw = hot ? 11.0f : 9.0f, fh = 16.0f;
            const float fx = isStart ? x : x - fw;
            juce::Rectangle<float> flag (fx, r.getY(), fw, fh);
            g.setColour (c);
            g.fillRoundedRectangle (flag, 2.0f);
            g.setColour (pui::bg0);
            for (int k = 0; k < 2; ++k)
                g.drawVerticalLine ((int) (flag.getCentreX() + (k == 0 ? -1.5f : 1.5f)),
                                    flag.getY() + 4.0f, flag.getBottom() - 4.0f);
            // Pointer triangle at the bottom of the line, aimed into the play region.
            juce::Path tri;
            const float ty = r.getBottom() - 7.0f, d = 5.0f;
            if (isStart) { tri.startNewSubPath (x, ty - d); tri.lineTo (x + d, ty); tri.lineTo (x, ty + d); }
            else         { tri.startNewSubPath (x, ty - d); tri.lineTo (x - d, ty); tri.lineTo (x, ty + d); }
            tri.closeSubPath();
            g.setColour (c); g.fillPath (tri);
        }

        std::shared_ptr<const juce::AudioBuffer<float>> buf;
        DisplayMode displayMode = DisplayMode::waveform;
        juce::Image spectrogram;
        double spectrogramView0 = 0.0, spectrogramView1 = 1.0;
        bool spectrogramLoading = false;
        double view0 = 0.0, view1 = 1.0;   // visible source-fraction window (zoom/scroll)
        double start01 = 0.0, end01 = 1.0;
        float att = 0.01f, dec = 1.0f, sus = 1.0f;
        float attackMax = 4.0f, decayMax = 4.0f;
        bool  showEnv = true, envelopeEditable = false;
        bool  editAttack = false, editDecay = false, editSustain = false;
        Handle drag = Handle::none, hover = Handle::none;
        float envelopeGrabOffset = 0.0f;    // pointer x less the dragged point's real x
        std::vector<double> warpMarkers;
        int warpDrag = -1, warpHover = -1;
        bool grainOverlay = false, grainFrozen = true;
        double grainCentre01 = 0.5, grainSpray01 = 0.0, grainWidth01 = 0.0;
        double playedSeconds = 0.0;         // the whole sample, as played; 0 = no clock
        bool playedReversed = false, playedOnce = true;

        // Selection (0..1 source fractions; valid only while non-collapsed).
        bool   selecting = false, selValid = false;
        double selA = 0.0, selB = 0.0, selAnchor = 0.0;
        double captionRate = 0.0;
        double playhead01 = -1.0;   // < 0 = hidden
        double keyboardCursor01 = 0.0;
        double keyboardSelectionAnchor = 0.0;
        bool keyboardSelecting = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WaveEditor)
    };
}
