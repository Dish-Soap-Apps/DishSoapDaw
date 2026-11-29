#include "SliceEditor.h"
#include "../io/SliceExport.h"
#include "theme/Tokens.h"

namespace dishsoap
{
    namespace
    {
        constexpr int maximumPads = 16;   // DrumMachine's pad count
        constexpr double noteGridBeats[] = { 2.0, 1.0, 0.5, 0.25, 0.125 };
        constexpr double barCounts[] = { 0.5, 1.0, 2.0, 4.0 };

        juce::String seconds (double value)
        {
            return juce::String (value, value < 10.0 ? 2 : 1) + " s";
        }

        juce::String friendlyPath (const juce::File& file)
        {
            const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
            return file.isAChildOf (home)
                ? "~/" + file.getRelativePathFrom (home)
                : file.getFullPathName();
        }

        void announce (const juce::String& text)
        {
            juce::AccessibilityHandler::postAnnouncement (
                text, juce::AccessibilityHandler::AnnouncementPriority::medium);
        }
    }

    // ── SliceWaveform ───────────────────────────────────────────────────────

    SliceWaveform::SliceWaveform (audio_slicer::SliceSet& slicesToEdit,
                                  std::shared_ptr<const juce::AudioBuffer<float>> audioToShow,
                                  double sampleRate)
        : slices (slicesToEdit), audio (std::move (audioToShow)), rate (sampleRate)
    {
        setWantsKeyboardFocus (true);
        setTitle ("Slices");
        setDescription ("Waveform with cut points. Left and Right choose a slice, Space plays it, "
                        "S splits it in half, Delete joins it to the slice before, "
                        "Ctrl with Left or Right moves its start. Plus and minus zoom, "
                        "0 shows the whole audio, Z fits the selected slice.");

        // A fixed-resolution overview, so painting a wide view never walks the
        // whole file; zoomed in closer than a bin, peaks come from the samples.
        if (audio != nullptr && audio->getNumSamples() > 0)
        {
            const int total = audio->getNumSamples();
            const int bins = juce::jmin (total, 65536);
            samplesPerBin = (double) total / (double) bins;
            peakMin.assign ((size_t) bins, 0.0f);
            peakMax.assign ((size_t) bins, 0.0f);
            for (int b = 0; b < bins; ++b)
            {
                const int first = (int) ((juce::int64) b * total / bins);
                const int last = juce::jmax (first + 1, (int) ((juce::int64) (b + 1) * total / bins));
                float low = 0.0f, high = 0.0f;
                for (int c = 0; c < audio->getNumChannels(); ++c)
                {
                    const auto range = juce::FloatVectorOperations::findMinAndMax (
                        audio->getReadPointer (c, first), last - first);
                    low = juce::jmin (low, range.getStart());
                    high = juce::jmax (high, range.getEnd());
                }
                peakMin[(size_t) b] = low;
                peakMax[(size_t) b] = high;
            }
        }
    }

    juce::Rectangle<float> SliceWaveform::waveArea() const
    {
        return getLocalBounds().toFloat().reduced (2.0f).withTrimmedTop (16.0f);
    }

    float SliceWaveform::timeToX (double t) const
    {
        const auto area = waveArea();
        const auto view = getVisibleRange();
        return area.getX() + (float) ((t - view.getStart()) / juce::jmax (1.0e-9, view.getLength()))
                           * area.getWidth();
    }

    double SliceWaveform::xToTime (float x) const
    {
        const auto area = waveArea();
        const auto view = getVisibleRange();
        return juce::jlimit (0.0, slices.getLength(),
            view.getStart() + (double) ((x - area.getX()) / juce::jmax (1.0f, area.getWidth()))
                            * view.getLength());
    }

    // ── Zoom ──

    juce::Range<double> SliceWaveform::getVisibleRange() const noexcept
    {
        const double length = slices.getLength();
        if (! (viewLength > 0.0) || viewLength >= length)
            return { 0.0, length };
        return { viewStart, viewStart + viewLength };
    }

    bool SliceWaveform::isZoomed() const noexcept
    {
        return viewLength > 0.0 && viewLength < slices.getLength();
    }

    double SliceWaveform::minimumVisibleSeconds() const
    {
        // About one sample per pixel, and never under 5 ms.
        return juce::jmax (0.005, (double) juce::jmax (100.0f, waveArea().getWidth()) / juce::jmax (1.0, rate));
    }

    void SliceWaveform::setVisibleRange (juce::Range<double> wanted)
    {
        const double length = slices.getLength();
        const auto before = getVisibleRange();
        const double span = juce::jlimit (juce::jmin (minimumVisibleSeconds(), length), length,
                                          std::isfinite (wanted.getLength()) ? wanted.getLength() : length);
        if (span >= length)
        {
            viewStart = 0.0;
            viewLength = 0.0;
        }
        else
        {
            viewLength = span;
            viewStart = juce::jlimit (0.0, length - span,
                                      std::isfinite (wanted.getStart()) ? wanted.getStart() : 0.0);
        }
        if (getVisibleRange() != before)
        {
            repaint();
            if (onViewChanged)
                onViewChanged();
        }
    }

    void SliceWaveform::zoomBy (double factor, double anchorSeconds)
    {
        const auto view = getVisibleRange();
        if (! (factor > 0.0) || view.getLength() <= 0.0)
            return;
        const double anchor = juce::jlimit (view.getStart(), view.getEnd(), anchorSeconds);
        const double fraction = (anchor - view.getStart()) / view.getLength();
        const double span = view.getLength() * factor;
        setVisibleRange ({ anchor - fraction * span, anchor - fraction * span + span });
    }

    double SliceWaveform::zoomAnchor() const
    {
        const auto view = getVisibleRange();
        const double middle = (slices.sliceStart (selected) + slices.sliceEnd (selected)) * 0.5;
        return view.contains (middle) ? middle : view.getStart() + view.getLength() * 0.5;
    }

    void SliceWaveform::zoomIn()     { zoomBy (0.5, zoomAnchor()); }
    void SliceWaveform::zoomOut()    { zoomBy (2.0, zoomAnchor()); }
    void SliceWaveform::zoomToFit()  { setVisibleRange ({ 0.0, slices.getLength() }); }

    void SliceWaveform::zoomToSlice (int index)
    {
        index = juce::jlimit (0, slices.numSlices() - 1, index);
        const double start = slices.sliceStart (index), end = slices.sliceEnd (index);
        const double margin = (end - start) * 0.1;
        setVisibleRange ({ start - margin, end + margin });
    }

    void SliceWaveform::ensureVisible (int index)
    {
        if (! isZoomed())
            return;
        const auto view = getVisibleRange();
        const double start = slices.sliceStart (index), end = slices.sliceEnd (index);
        if (start >= view.getStart() && end <= view.getEnd())
            return;
        if (end - start >= view.getLength())
            setVisibleRange (view.movedToStartAt (start));
        else
            setVisibleRange (view.movedToStartAt ((start + end - view.getLength()) * 0.5));
    }

    void SliceWaveform::findPeaks (double from, double to, float& low, float& high) const
    {
        low = high = 0.0f;
        const int total = audio->getNumSamples();
        const double samples = (to - from) * rate;
        if (samples >= samplesPerBin && ! peakMax.empty())
        {
            const int bins = (int) peakMax.size();
            const int first = juce::jlimit (0, bins - 1, (int) (from * rate / samplesPerBin));
            const int last = juce::jlimit (first + 1, bins, (int) std::ceil (to * rate / samplesPerBin));
            for (int b = first; b < last; ++b)
            {
                low = juce::jmin (low, peakMin[(size_t) b]);
                high = juce::jmax (high, peakMax[(size_t) b]);
            }
            return;
        }
        // Closer than a bin: the samples themselves, joined to the next one.
        const int first = juce::jlimit (0, total - 1, (int) std::floor (from * rate));
        const int last = juce::jlimit (first + 1, total, (int) std::ceil (to * rate) + 1);
        for (int c = 0; c < audio->getNumChannels(); ++c)
        {
            const auto range = juce::FloatVectorOperations::findMinAndMax (audio->getReadPointer (c, first),
                                                                           last - first);
            low = juce::jmin (low, range.getStart());
            high = juce::jmax (high, range.getEnd());
        }
    }

    void SliceWaveform::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
    {
        const float delta = juce::jlimit (-1.0f, 1.0f, std::abs (wheel.deltaY) >= std::abs (wheel.deltaX)
                                                           ? wheel.deltaY : wheel.deltaX);
        if (std::abs (delta) < 1.0e-6f)
            return;
        if (e.mods.isCommandDown() || e.mods.isCtrlDown())
        {
            zoomBy (std::exp (-2.0 * (double) delta), xToTime (e.position.x));
            return;
        }
        if (! isZoomed())
        {
            Component::mouseWheelMove (e, wheel);
            return;
        }
        const auto view = getVisibleRange();
        setVisibleRange (view - (double) delta * 0.5 * view.getLength());
    }

    void SliceWaveform::mouseMagnify (const juce::MouseEvent& e, float scaleFactor)
    {
        if (scaleFactor > 0.0f)
            zoomBy (1.0 / (double) scaleFactor, xToTime (e.position.x));
    }

    int SliceWaveform::cutAt (float x) const
    {
        const auto& cuts = slices.getCuts();
        int best = -1;
        float bestDistance = 5.0f;
        for (size_t i = 0; i < cuts.size(); ++i)
        {
            const float distance = std::abs (timeToX (cuts[i]) - x);
            if (distance <= bestDistance)
            {
                best = (int) i;
                bestDistance = distance;
            }
        }
        return best;
    }

    void SliceWaveform::setSelectedSlice (int index, bool shouldAnnounce)
    {
        selected = juce::jlimit (0, slices.numSlices() - 1, index);
        repaint();
        if (shouldAnnounce)
            ensureVisible (selected);   // the keyboard can reach slices off screen
        if (shouldAnnounce)
            announce ("Slice " + juce::String (selected + 1) + " of " + juce::String (slices.numSlices())
                      + ", " + seconds (slices.sliceStart (selected)) + " to "
                      + seconds (slices.sliceEnd (selected)));
    }

    void SliceWaveform::slicesReplaced()
    {
        draggingCut = hoverCut = -1;
        setSelectedSlice (selected);
    }

    void SliceWaveform::changed()
    {
        selected = juce::jlimit (0, slices.numSlices() - 1, selected);
        repaint();
        if (onCutsChanged)
            onCutsChanged();
    }

    void SliceWaveform::addCutAt (double t)
    {
        const int index = slices.addCut (snap != nullptr ? snap (t) : t);
        if (index < 0)
            return;
        selected = index + 1;
        changed();
        announce ("Cut added. " + juce::String (slices.numSlices()) + " slices.");
    }

    void SliceWaveform::removeCut (int cutIndex)
    {
        if (! slices.removeCut (cutIndex))
            return;
        selected = juce::jmin (selected, cutIndex);
        changed();
        announce ("Cut removed. " + juce::String (slices.numSlices()) + " slices.");
    }

    void SliceWaveform::resized() { repaint(); }

    void SliceWaveform::paint (juce::Graphics& g)
    {
        namespace c = theme::colour;
        const auto bounds = getLocalBounds().toFloat();
        g.setColour (c::surface);
        g.fillRoundedRectangle (bounds, 4.0f);
        const auto area = waveArea();
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (bounds.reduced (2.0f).toNearestInt());

        // Slices: alternating bands, the selected one tinted.
        for (int i = 0; i < slices.numSlices(); ++i)
        {
            const float x0 = juce::jmax (bounds.getX(), timeToX (slices.sliceStart (i)));
            const float x1 = juce::jmin (bounds.getRight(), timeToX (slices.sliceEnd (i)));
            if (x1 <= x0)
                continue;
            auto band = juce::Rectangle<float> (x0, bounds.getY() + 2.0f, x1 - x0, bounds.getHeight() - 4.0f);
            if (i == selected)
                g.setColour (c::accent.withAlpha (0.20f));
            else
                g.setColour (i % 2 == 0 ? c::surface2.withAlpha (0.55f) : c::surface.withAlpha (0.0f));
            g.fillRect (band);
            if (x1 - x0 > 16.0f)
            {
                g.setColour (i == selected ? c::accent : c::dim);
                g.setFont (theme::type::caption());
                g.drawText (juce::String (i + 1), juce::Rectangle<float> (x0 + 3.0f, bounds.getY() + 2.0f,
                                                                          x1 - x0 - 4.0f, 14.0f),
                            juce::Justification::centredLeft, false);
            }
        }

        // Waveform of the visible range.
        if (! peakMax.empty())
        {
            const float mid = area.getCentreY();
            const float half = area.getHeight() * 0.5f;
            g.setColour (c::text.withAlpha (0.72f));
            const auto view = getVisibleRange();
            const int width = juce::jmax (1, (int) area.getWidth());
            const double perPixel = view.getLength() / width;
            for (int px = 0; px < width; ++px)
            {
                float low = 0.0f, high = 0.0f;
                findPeaks (view.getStart() + px * perPixel, view.getStart() + (px + 1) * perPixel, low, high);
                const float top = mid - juce::jlimit (0.0f, 1.0f, high) * half;
                const float bottom = mid - juce::jlimit (-1.0f, 0.0f, low) * half;
                g.fillRect (area.getX() + (float) px, top, 1.0f, juce::jmax (1.0f, bottom - top));
            }
        }

        // Cut points.
        const auto& cuts = slices.getCuts();
        for (size_t i = 0; i < cuts.size(); ++i)
        {
            const bool hot = (int) i == draggingCut || (int) i == hoverCut;
            const float x = timeToX (cuts[i]);
            if (x < bounds.getX() - 8.0f || x > bounds.getRight() + 8.0f)
                continue;
            g.setColour (hot ? c::accent2 : c::accent2.withAlpha (0.8f));
            const float width = hot ? 2.0f : 1.2f;
            g.fillRect (x - width * 0.5f, bounds.getY() + 2.0f, width, bounds.getHeight() - 4.0f);
            juce::Path flag;
            flag.addTriangle (x, bounds.getY() + 2.0f, x + 6.0f, bounds.getY() + 2.0f, x, bounds.getY() + 9.0f);
            g.fillPath (flag);
        }

        if (hasKeyboardFocus (false))
        {
            g.setColour (c::focusRing);
            g.drawRoundedRectangle (bounds.reduced (1.0f), 4.0f, 1.5f);
        }
    }

    void SliceWaveform::mouseDown (const juce::MouseEvent& e)
    {
        grabKeyboardFocus();
        const int cut = cutAt (e.position.x);
        if (e.mods.isPopupMenu())
        {
            if (cut >= 0)
            {
                removeCut (cut);
                return;
            }
            const double t = xToTime (e.position.x);
            juce::PopupMenu menu;
            menu.addItem (1, "Add a cut here");
            menu.addItem (2, "Play this slice");
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this)
                                    .withMousePosition(),
                [safe = juce::Component::SafePointer<SliceWaveform> (this), t] (int result)
                {
                    if (safe == nullptr) return;
                    if (result == 1) safe->addCutAt (t);
                    else if (result == 2)
                    {
                        safe->setSelectedSlice (safe->slices.sliceAt (t));
                        if (safe->onSliceChosen) safe->onSliceChosen (safe->selected);
                    }
                });
            return;
        }
        if (cut >= 0)
        {
            draggingCut = cut;
            dragMoved = false;
            beginDragAutoRepeat (40);   // keeps scrolling while a cut is held past an edge
            repaint();
            return;
        }
        if (editCuts)
        {
            addCutAt (xToTime (e.position.x));
            return;
        }
        setSelectedSlice (slices.sliceAt (xToTime (e.position.x)));
        if (onSliceChosen)
            onSliceChosen (selected);
    }

    void SliceWaveform::mouseDrag (const juce::MouseEvent& e)
    {
        if (draggingCut < 0)
            return;
        // Held past an edge while zoomed in, the view follows the cut.
        const auto area = waveArea();
        const float past = e.position.x < area.getX() ? e.position.x - area.getX()
                         : e.position.x > area.getRight() ? e.position.x - area.getRight() : 0.0f;
        if (std::abs (past) > 0.0f && isZoomed())
        {
            const auto view = getVisibleRange();
            setVisibleRange (view + juce::jlimit (-0.1, 0.1, (double) (past / area.getWidth())) * view.getLength());
        }
        slices.moveCut (draggingCut, xToTime (e.position.x));
        dragMoved = true;
        repaint();
    }

    void SliceWaveform::mouseUp (const juce::MouseEvent&)
    {
        if (draggingCut >= 0 && dragMoved)
        {
            if (snap != nullptr)
                slices.moveCut (draggingCut, snap (slices.getCuts()[(size_t) draggingCut]));
            draggingCut = -1;
            changed();
            return;
        }
        // Edit cuts: a press on a cut that did not move it takes it away.
        if (editCuts && draggingCut >= 0)
        {
            const int cut = draggingCut;
            draggingCut = -1;
            removeCut (cut);
            return;
        }
        draggingCut = -1;
        repaint();
    }

    void SliceWaveform::mouseDoubleClick (const juce::MouseEvent& e)
    {
        if (! e.mods.isPopupMenu() && cutAt (e.position.x) < 0)
            addCutAt (xToTime (e.position.x));
    }

    void SliceWaveform::mouseMove (const juce::MouseEvent& e)
    {
        const int cut = cutAt (e.position.x);
        setMouseCursor (cut >= 0 ? juce::MouseCursor::LeftRightResizeCursor
                                 : juce::MouseCursor::PointingHandCursor);
        if (cut != hoverCut)
        {
            hoverCut = cut;
            repaint();
        }
    }

    void SliceWaveform::mouseExit (const juce::MouseEvent&)
    {
        if (hoverCut >= 0)
        {
            hoverCut = -1;
            repaint();
        }
    }

    bool SliceWaveform::keyPressed (const juce::KeyPress& key)
    {
        const auto mods = key.getModifiers();
        const int code = key.getKeyCode();
        if ((code == juce::KeyPress::leftKey || code == juce::KeyPress::rightKey) && mods.isCtrlDown())
        {
            if (selected == 0)
                return true;   // the first slice always starts at 0
            const double step = (mods.isShiftDown() ? 0.001 : 0.01)
                              * (code == juce::KeyPress::leftKey ? -1.0 : 1.0);
            const double moved = slices.moveCut (selected - 1, slices.getCuts()[(size_t) selected - 1] + step);
            changed();
            announce ("Slice " + juce::String (selected + 1) + " starts at " + seconds (moved));
            return true;
        }
        if (code == juce::KeyPress::leftKey)  { setSelectedSlice (selected - 1, true); return true; }
        if (code == juce::KeyPress::rightKey) { setSelectedSlice (selected + 1, true); return true; }
        if (code == juce::KeyPress::homeKey)  { setSelectedSlice (0, true); return true; }
        if (code == juce::KeyPress::endKey)   { setSelectedSlice (slices.numSlices() - 1, true); return true; }
        if (code == juce::KeyPress::spaceKey || code == juce::KeyPress::returnKey)
        {
            if (onSliceChosen) onSliceChosen (selected);
            return true;
        }
        if (zoomKey (key))
            return true;
        if (key.getTextCharacter() == 's' || key.getTextCharacter() == 'S')
        {
            addCutAt ((slices.sliceStart (selected) + slices.sliceEnd (selected)) * 0.5);
            return true;
        }
        if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey)
        {
            if (selected > 0)
                removeCut (selected - 1);
            return true;
        }
        return false;
    }

    bool SliceWaveform::zoomKey (const juce::KeyPress& key)
    {
        if (key.getModifiers().isCommandDown() || key.getModifiers().isAltDown())
            return false;
        const auto character = key.getTextCharacter();
        const int code = key.getKeyCode();
        if (character == '+' || character == '=' || code == juce::KeyPress::numberPadAdd)
        {
            zoomIn();
            return true;
        }
        if (character == '-' || character == '_' || code == juce::KeyPress::numberPadSubtract)
        {
            zoomOut();
            return true;
        }
        if (character == '0')                      { zoomToFit(); return true; }
        if (character == 'z' || character == 'Z')  { zoomToSlice (selected); return true; }
        return false;
    }

    // ── SliceEditor ─────────────────────────────────────────────────────────

    SliceEditor::SliceEditor (Source s)
        : source (std::move (s)),
          slices (source.audio != nullptr && source.sampleRate > 0.0
                      ? source.audio->getNumSamples() / source.sampleRate : 0.0),
          waveform (slices, source.audio, source.sampleRate)
    {
        namespace c = theme::colour;
        saveFolder = source.saveFolder;
        folderChosen = source.saveFolder != juce::File();

        for (auto* label : { &info, &hint, &status, &findLabel, &nameLabel, &folderLabel, &drumLabel, &bpmLabel })
        {
            addAndMakeVisible (*label);
            label->setFont (theme::type::body());
            label->setColour (juce::Label::textColourId, c::text);
        }
        info.setFont (theme::type::heading());
        hint.setColour (juce::Label::textColourId, c::dim);
        hint.setFont (theme::type::caption());
        hint.setText (juce::String::fromUTF8 ("Click a slice to hear it \xC2\xB7 double-click to add a cut \xC2\xB7 "
                                              "drag a cut to move it \xC2\xB7 right-click a cut to remove it \xC2\xB7 "
                                              "Ctrl+wheel zooms \xC2\xB7 keys: \xE2\x86\x90 \xE2\x86\x92 Space S Delete + \xE2\x88\x92 0 Z"),
                      juce::dontSendNotification);
        findLabel.setText ("Find slices", juce::dontSendNotification);
        nameLabel.setText ("Name", juce::dontSendNotification);
        drumLabel.setText ("DrumMachine", juce::dontSendNotification);
        bpmLabel.setText ("BPM", juce::dontSendNotification);
        folderLabel.setColour (juce::Label::textColourId, c::dim);
        folderLabel.setMinimumHorizontalScale (0.6f);

        addAndMakeVisible (waveform);
        waveform.onSliceChosen = [this] (int index) { playSlice (index); };
        waveform.onCutsChanged = [this] { updateInfo(); };
        waveform.onViewChanged = [this] { updateScrollBar(); };

        addAndMakeVisible (scrollBar);
        scrollBar.setTitle ("Waveform position");
        scrollBar.setAutoHide (false);
        scrollBar.addListener (this);
        for (auto* button : { &zoomOutButton, &zoomInButton, &fitButton })
        {
            addAndMakeVisible (*button);
            // A click hands the keys to the waveform (keysToWaveform).
            button->setMouseClickGrabsKeyboardFocus (false);
        }
        addAndMakeVisible (editCutsButton);
        editCutsButton.setClickingTogglesState (true);
        editCutsButton.setColour (juce::TextButton::buttonOnColourId, theme::colour::accent);
        editCutsButton.setMouseClickGrabsKeyboardFocus (false);
        editCutsButton.setTooltip ("While on, press the waveform to add a cut there, or press a cut to "
                                   "remove it. (A double-click adds and a right-click removes at any time.)");
        editCutsButton.onClick = [this]
        {
            waveform.setEditCuts (editCutsButton.getToggleState());
            keysToWaveform (editCutsButton);
        };

        zoomOutButton.setTitle ("Zoom out");
        zoomOutButton.setTooltip ("Zoom out (-)");
        zoomOutButton.onClick = [this] { waveform.zoomOut(); keysToWaveform (zoomOutButton); };
        zoomInButton.setTitle ("Zoom in");
        zoomInButton.setTooltip ("Zoom in (+, or Ctrl with the mouse wheel)");
        zoomInButton.onClick = [this] { waveform.zoomIn(); keysToWaveform (zoomInButton); };
        fitButton.setTooltip ("Show the whole audio (0). Z fits the selected slice.");
        fitButton.onClick = [this] { waveform.zoomToFit(); keysToWaveform (fitButton); };
        waveform.snap = [this] (double t)
        {
            return snapToggle.getToggleState() && source.audio != nullptr
                ? audio_slicer::snapToZeroCrossing (*source.audio, source.sampleRate, t, 0.001)
                : t;
        };

        addAndMakeVisible (modeBox);
        modeBox.setTitle ("How to find slices");
        modeBox.addItem ("Transients", (int) FindMode::transients);
        modeBox.addItem ("Note grid", (int) FindMode::noteGrid);
        modeBox.addItem ("Bars", (int) FindMode::bars);
        modeBox.addItem ("Equal parts", (int) FindMode::equalParts);
        modeBox.setSelectedId ((int) FindMode::transients, juce::dontSendNotification);
        modeBox.onChange = [this] { modeChanged(); applyFind(); };

        addAndMakeVisible (amountSlider);
        amountSlider.setSliderStyle (juce::Slider::LinearBar);
        amountSlider.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 60, 30);
        amountSlider.onDragEnd = [this] { applyFind(); };
        amountSlider.onValueChange = [this]
        {
            if (! amountSlider.isMouseButtonDown())
                applyFind();
        };

        addAndMakeVisible (amountBox);
        amountBox.setTitle ("Slice length");
        amountBox.onChange = [this] { applyFind(); };

        addAndMakeVisible (bpmSlider);
        bpmSlider.setTitle ("Tempo of the audio in beats per minute");
        bpmSlider.setSliderStyle (juce::Slider::LinearBar);
        bpmSlider.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 60, 30);
        bpmSlider.setRange (40.0, 240.0, 0.01);
        bpmSlider.setValue (juce::jlimit (40.0, 240.0, source.bpm), juce::dontSendNotification);
        bpmSlider.setNumDecimalPlacesToDisplay (2);
        bpmSlider.onDragEnd = [this] { applyFind(); };
        bpmSlider.onValueChange = [this]
        {
            if (! bpmSlider.isMouseButtonDown())
                applyFind();
        };
        // A clip follows the project's tempo map; only a file has a tempo of its own.
        const bool ownTempo = source.secondsAtBeat == nullptr;
        bpmSlider.setVisible (ownTempo);
        bpmLabel.setText (ownTempo ? "BPM" : "Project tempo", juce::dontSendNotification);
        bpmLabel.setColour (juce::Label::textColourId, ownTempo ? c::text : c::dim);

        for (auto* toggle : { &snapToggle, &fadeToggle, &clipToggle, &emptyToggle })
        {
            addAndMakeVisible (*toggle);
            toggle->setToggleState (toggle != &emptyToggle, juce::dontSendNotification);
        }
        snapToggle.setTooltip ("Move each cut to the nearest point where the wave crosses zero, to avoid clicks");
        fadeToggle.setTooltip ("Fade each slice in over 0.5 ms and out over 4 ms so it never clicks");
        clipToggle.setTooltip ("Also add a MIDI clip on the DrumMachine track that plays the slices "
                               "in their original order and timing");
        emptyToggle.setTooltip ("Remove the samples from pads after the last slice; "
                                "otherwise those pads keep what they had");
        snapToggle.onClick = [this] { applyFind(); };

        addAndMakeVisible (nameEditor);
        nameEditor.setTitle ("Name for the slice files and pads");
        nameEditor.setText (slice_export::baseName (source.name), false);
        nameEditor.onTextChange = [this] { updateFolderLabel(); updateInfo(); };

        addAndMakeVisible (changeFolderButton);
        changeFolderButton.setTooltip ("Choose the folder the slices are saved in");
        changeFolderButton.onClick = [this] { chooseFolder(); };

        addAndMakeVisible (saveButton);
        saveButton.setTooltip ("Save every slice as a numbered WAV file in this folder");
        saveButton.onClick = [this] { saveSlices(); };

        addAndMakeVisible (targetBox);
        targetBox.setTitle ("DrumMachine to fill");
        targetBox.onChange = [this]
        {
            const int index = targetBox.getSelectedItemIndex();
            const bool existing = juce::isPositiveAndBelow (index, (int) targets.size())
                               && targets[(size_t) index].trackId.isNotEmpty();
            emptyToggle.setEnabled (existing);
        };

        addAndMakeVisible (sendButton);
        sendButton.setTooltip ("Put slice 1 on pad 1, slice 2 on pad 2 and so on (up to 16 pads)");
        sendButton.onClick = [this] { sendToDrumMachine(); };

        addAndMakeVisible (status);
        status.setFont (theme::type::caption());

        modeChanged();
        updateFolderLabel();
        refreshTargets();
        applyFind();
        updateScrollBar();
        setSize (980, 500);
    }

    void SliceEditor::updateScrollBar()
    {
        const auto view = waveform.getVisibleRange();
        scrollBar.setRangeLimits (0.0, juce::jmax (1.0e-6, slices.getLength()), juce::dontSendNotification);
        scrollBar.setCurrentRange (view.getStart(), view.getLength(), juce::dontSendNotification);
        scrollBar.setEnabled (waveform.isZoomed());
        zoomOutButton.setEnabled (waveform.isZoomed());
        fitButton.setEnabled (waveform.isZoomed());
    }

    void SliceEditor::scrollBarMoved (juce::ScrollBar*, double newRangeStart)
    {
        const auto view = waveform.getVisibleRange();
        waveform.setVisibleRange (view.movedToStartAt (newRangeStart));
    }

    SliceEditor::~SliceEditor() { stopTimer(); }

    void SliceEditor::paint (juce::Graphics& g)
    {
        theme::chrome::studioBed (g, getLocalBounds().toFloat());
    }

    void SliceEditor::resized()
    {
        namespace sp = theme::space;
        auto r = getLocalBounds().reduced (sp::md);
        info.setBounds (r.removeFromTop (20));
        r.removeFromTop (sp::xs);
        status.setBounds (r.removeFromBottom (18));
        r.removeFromBottom (sp::xs);

        // Every row of controls is a full-size press target tall.
        constexpr int control = theme::metrics::control;
        auto drumRow = r.removeFromBottom (control);
        r.removeFromBottom (sp::sm);
        auto saveRow = r.removeFromBottom (control);
        r.removeFromBottom (sp::sm);
        auto findRow = r.removeFromBottom (control);
        r.removeFromBottom (sp::xs);
        auto hintRow = r.removeFromBottom (control);
        fitButton.setBounds (hintRow.removeFromRight (84));
        hintRow.removeFromRight (sp::xs);
        zoomInButton.setBounds (hintRow.removeFromRight (control));
        hintRow.removeFromRight (sp::xs);
        zoomOutButton.setBounds (hintRow.removeFromRight (control));
        hintRow.removeFromRight (sp::sm);
        editCutsButton.setBounds (hintRow.removeFromRight (92));
        hintRow.removeFromRight (sp::sm);
        hint.setBounds (hintRow);
        r.removeFromBottom (sp::xs);
        scrollBar.setBounds (r.removeFromBottom (14));
        r.removeFromBottom (2);
        waveform.setBounds (r);

        findLabel.setBounds (findRow.removeFromLeft (84));
        modeBox.setBounds (findRow.removeFromLeft (130));
        findRow.removeFromLeft (sp::sm);
        amountSlider.setBounds (findRow.withWidth (170));
        amountBox.setBounds (findRow.withWidth (170));
        findRow.removeFromLeft (170 + sp::lg);
        bpmLabel.setBounds (findRow.removeFromLeft (bpmSlider.isVisible() ? 36 : 100));
        if (bpmSlider.isVisible())
            bpmSlider.setBounds (findRow.removeFromLeft (100));
        findRow.removeFromLeft (sp::lg);
        fadeToggle.setBounds (findRow.removeFromRight (190));
        snapToggle.setBounds (findRow.removeFromRight (210));

        nameLabel.setBounds (saveRow.removeFromLeft (84));
        nameEditor.setBounds (saveRow.removeFromLeft (200));
        saveRow.removeFromLeft (sp::sm);
        saveButton.setBounds (saveRow.removeFromRight (120));
        saveRow.removeFromRight (sp::sm);
        changeFolderButton.setBounds (saveRow.removeFromRight (90));
        saveRow.removeFromRight (sp::sm);
        folderLabel.setBounds (saveRow);

        drumLabel.setBounds (drumRow.removeFromLeft (84));
        targetBox.setBounds (drumRow.removeFromLeft (260));
        drumRow.removeFromLeft (sp::md);
        sendButton.setBounds (drumRow.removeFromRight (170));
        drumRow.removeFromRight (sp::sm);
        clipToggle.setBounds (drumRow.removeFromLeft (250));
        emptyToggle.setBounds (drumRow.removeFromLeft (200));
    }

    void SliceEditor::focusWaveform()
    {
        focusTries = 25;   // about a second
        tryFocusWaveform();
    }

    void SliceEditor::tryFocusWaveform()
    {
        // Stop when the time is up, or when the user has picked another
        // control in here.
        const bool otherChosen = hasKeyboardFocus (true) && ! waveform.hasKeyboardFocus (false);
        if (focusTries-- <= 0 || otherChosen || ! waveform.isShowing())
        {
            stopTimer();
            return;
        }
        // JUCE ignores the request while another window has the focus, and
        // when the window gets it back late it restores the old focus; so
        // keep checking until the time is up.
        if (! waveform.hasKeyboardFocus (false))
            waveform.grabKeyboardFocus();
        if (! isTimerRunning())
            startTimer (40);
    }

    void SliceEditor::timerCallback() { tryFocusWaveform(); }

    void SliceEditor::keysToWaveform (juce::Component& clicked)
    {
        // Tabbed to and pressed from the keyboard: leave the focus there.
        if (! clicked.hasKeyboardFocus (false) && waveform.isShowing())
            waveform.grabKeyboardFocus();
    }

    bool SliceEditor::keyPressed (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress::escapeKey && onStopAudition)
        {
            onStopAudition();
            return true;
        }
        // The zoom keys work from anywhere in the window; text fields keep
        // the characters they take.
        return waveform.zoomKey (key);
    }

    void SliceEditor::modeChanged()
    {
        const auto mode = (FindMode) modeBox.getSelectedId();
        const bool useSlider = mode == FindMode::transients || mode == FindMode::equalParts;
        amountSlider.setVisible (useSlider);
        amountBox.setVisible (! useSlider);
        if (mode == FindMode::transients)
        {
            amountSlider.setTitle ("Sensitivity");
            amountSlider.setRange (0.0, 100.0, 1.0);
            amountSlider.setTextValueSuffix (" %");
            amountSlider.setValue (50.0, juce::dontSendNotification);
            amountSlider.setTooltip ("Sensitivity: higher finds softer hits");
        }
        else if (mode == FindMode::equalParts)
        {
            amountSlider.setTitle ("Number of slices");
            amountSlider.setRange (2.0, (double) audio_slicer::maximumSlices, 1.0);
            amountSlider.setTextValueSuffix (" slices");
            amountSlider.setValue (8.0, juce::dontSendNotification);
            amountSlider.setTooltip ("How many slices of equal length");
        }
        else if (mode == FindMode::noteGrid)
        {
            amountBox.clear (juce::dontSendNotification);
            const char* names[] = { "1/2 notes", "1/4 notes", "1/8 notes", "1/16 notes", "1/32 notes" };
            for (int i = 0; i < 5; ++i)
                amountBox.addItem (names[i], i + 1);
            amountBox.setSelectedId (3, juce::dontSendNotification);
        }
        else
        {
            amountBox.clear (juce::dontSendNotification);
            const char* names[] = { "Half bars", "1 bar", "2 bars", "4 bars" };
            for (int i = 0; i < 4; ++i)
                amountBox.addItem (names[i], i + 1);
            amountBox.setSelectedId (2, juce::dontSendNotification);
        }
    }

    double SliceEditor::findAmount() const
    {
        switch ((FindMode) modeBox.getSelectedId())
        {
            case FindMode::transients: return amountSlider.getValue() / 100.0;
            case FindMode::equalParts: return amountSlider.getValue();
            case FindMode::noteGrid:   return noteGridBeats[juce::jlimit (0, 4, amountBox.getSelectedId() - 1)];
            case FindMode::bars:       return barCounts[juce::jlimit (0, 3, amountBox.getSelectedId() - 1)];
        }
        return 0.0;
    }

    std::function<double (double)> SliceEditor::beatClock() const
    {
        return source.secondsAtBeat != nullptr ? source.secondsAtBeat
                                               : audio_slicer::constantTempo (bpmSlider.getValue());
    }

    void SliceEditor::applyFind()
    {
        findSlices ((FindMode) modeBox.getSelectedId(), findAmount());
    }

    void SliceEditor::findSlices (FindMode mode, double amount)
    {
        if (source.audio == nullptr)
            return;
        const double length = slices.getLength();
        std::vector<double> cuts;
        switch (mode)
        {
            case FindMode::transients:
                cuts = audio_slicer::detectTransients (*source.audio, source.sampleRate, (float) amount);
                break;
            case FindMode::noteGrid:
                cuts = audio_slicer::gridCuts (length, amount, beatClock());
                break;
            case FindMode::bars:
                cuts = audio_slicer::gridCuts (length, amount * source.beatsPerBar, beatClock());
                break;
            case FindMode::equalParts:
                cuts = audio_slicer::equalCuts (length, juce::roundToInt (amount));
                break;
        }
        if (snapToggle.getToggleState())
            for (auto& cut : cuts)
                cut = audio_slicer::snapToZeroCrossing (*source.audio, source.sampleRate, cut, 0.001);
        slices.setCuts (std::move (cuts));
        waveform.slicesReplaced();
        updateInfo();
        if (mode == FindMode::transients && slices.numSlices() < 2)
            setStatus ("No separate hits were found. Raise the sensitivity or choose another way to slice.", true);
    }

    juce::String SliceEditor::sliceName (int index) const
    {
        return slice_export::sliceName (slice_export::baseName (nameEditor.getText()), index, slices.numSlices());
    }

    std::vector<juce::AudioBuffer<float>> SliceEditor::renderAll() const
    {
        if (source.audio == nullptr)
            return {};
        return audio_slicer::renderSlices (*source.audio, source.sampleRate, slices,
                                           fadeToggle.getToggleState());
    }

    void SliceEditor::playSlice (int index)
    {
        if (source.audio == nullptr || onAudition == nullptr)
            return;
        onAudition (audio_slicer::renderSlice (*source.audio, source.sampleRate,
                                               slices.sliceStart (index), slices.sliceEnd (index),
                                               fadeToggle.getToggleState()),
                    source.sampleRate);
    }

    void SliceEditor::updateInfo()
    {
        const int count = slices.numSlices();
        juce::String text = slice_export::baseName (nameEditor.getText());
        if (source.audio != nullptr)
            text << juce::String::fromUTF8 ("  \xC2\xB7  ") << seconds (slices.getLength())
                 << juce::String::fromUTF8 ("  \xC2\xB7  ") << juce::String (source.sampleRate / 1000.0, 1) << " kHz "
                 << (source.audio->getNumChannels() == 1 ? "mono" : "stereo")
                 << juce::String::fromUTF8 ("  \xC2\xB7  ") << count << (count == 1 ? " slice" : " slices");
        info.setText (text, juce::dontSendNotification);

        if (slices.wasTruncated())
            setStatus ("Only the first " + juce::String (audio_slicer::maximumSlices)
                       + " slices are kept. Choose longer slices or a lower sensitivity.", true);
        else if (count > maximumPads)
            setStatus ("All " + juce::String (count) + " slices are saved as files. DrumMachine has 16 pads, "
                       "so it gets slices 1 to 16.", true);
        else
            setStatus (juce::String (count) + (count == 1 ? " slice." : " slices.")
                       + " DrumMachine gets pads 1 to " + juce::String (count) + ".");
    }

    void SliceEditor::setStatus (const juce::String& text, bool warning)
    {
        status.setText (text, juce::dontSendNotification);
        status.setColour (juce::Label::textColourId, warning ? theme::colour::warning : theme::colour::dim);
    }

    void SliceEditor::updateFolderLabel()
    {
        const auto folder = folderChosen ? saveFolder
                                         : slice_export::defaultFolder (source.samplesFolder, nameEditor.getText());
        folderLabel.setText ("Save to " + friendlyPath (folder), juce::dontSendNotification);
        folderLabel.setTooltip (folder.getFullPathName());
    }

    void SliceEditor::chooseFolder()
    {
        const auto start = folderChosen ? saveFolder : source.samplesFolder;
        chooser = std::make_unique<juce::FileChooser> ("Choose a folder for the slices", start);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
            [safe = juce::Component::SafePointer<SliceEditor> (this)] (const juce::FileChooser& fc)
            {
                if (safe == nullptr || fc.getResult() == juce::File())
                    return;
                safe->saveFolder = fc.getResult();
                safe->folderChosen = true;
                safe->updateFolderLabel();
            });
    }

    void SliceEditor::saveSlices()
    {
        const auto name = slice_export::baseName (nameEditor.getText());
        const auto folder = folderChosen ? saveFolder : slice_export::defaultFolder (source.samplesFolder, name);
        const auto existing = slice_export::existingFiles (
            slice_export::targetFiles (folder, name, slices.numSlices()));
        if (existing.isEmpty())
        {
            writeSlices (folder, name);
            return;
        }

        auto* alert = new juce::AlertWindow ("Replace existing files?",
            juce::String (existing.size()) + (existing.size() == 1 ? " file" : " files")
                + " with these names already exist in\n" + folder.getFullPathName()
                + "\n\nReplace " + (existing.size() == 1 ? "it?" : "them?"),
            juce::MessageBoxIconType::WarningIcon);
        alert->addButton ("Replace", 1);
        alert->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        alert->enterModalState (true, juce::ModalCallbackFunction::create (
            [safe = juce::Component::SafePointer<SliceEditor> (this), folder, name] (int result)
            {
                if (safe != nullptr && result == 1)
                    safe->writeSlices (folder, name);
            }), true);
    }

    void SliceEditor::writeSlices (juce::File folder, juce::String name)
    {
        class SaveJob final : public juce::ThreadWithProgressWindow
        {
        public:
            SaveJob (juce::File f, juce::String n, std::vector<juce::AudioBuffer<float>> s, double r)
                : juce::ThreadWithProgressWindow ("Saving slices...", true, true),
                  folder (std::move (f)), name (std::move (n)), slices (std::move (s)), rate (r) {}

            void run() override
            {
                result = slice_export::write (folder, name, slices, rate,
                    [this] (double fraction) { setProgress (fraction); return ! threadShouldExit(); });
            }

            slice_export::Result result;

        private:
            juce::File folder;
            juce::String name;
            std::vector<juce::AudioBuffer<float>> slices;
            double rate;
        };

        SaveJob job (folder, name, renderAll(), source.sampleRate);
        job.runThread();
        if (! job.result.ok())
        {
            setStatus (job.result.error, true);
            return;
        }
        setStatus ("Saved " + juce::String (job.result.written.size()) + " slices to "
                   + friendlyPath (folder) + ".");
        announce ("Saved " + juce::String (job.result.written.size()) + " slices.");
        if (onSaved)
            onSaved (folder, job.result.written);
    }

    void SliceEditor::refreshTargets()
    {
        const int previous = targetBox.getSelectedItemIndex();
        const auto previousId = juce::isPositiveAndBelow (previous, (int) targets.size())
                                    ? targets[(size_t) previous].trackId : juce::String();
        targets = { { {}, "New DrumMachine track" } };
        if (drumMachineTargets != nullptr)
            for (auto& target : drumMachineTargets())
                targets.push_back (std::move (target));

        targetBox.clear (juce::dontSendNotification);
        int select = 0;
        for (size_t i = 0; i < targets.size(); ++i)
        {
            targetBox.addItem (targets[i].label, (int) i + 1);
            if (targets[i].trackId == previousId)
                select = (int) i;
        }
        targetBox.setSelectedItemIndex (select, juce::sendNotificationSync);
    }

    SliceEditor::SendRequest SliceEditor::makeSendRequest() const
    {
        SendRequest request;
        const int index = targetBox.getSelectedItemIndex();
        if (juce::isPositiveAndBelow (index, (int) targets.size()))
            request.trackId = targets[(size_t) index].trackId;
        request.addMidiClip = clipToggle.getToggleState();
        request.emptyOtherPads = request.trackId.isNotEmpty() && emptyToggle.getToggleState();
        request.name = slice_export::baseName (nameEditor.getText());
        request.sampleRate = source.sampleRate;
        request.lengthSeconds = slices.getLength();
        const int count = juce::jmin (slices.numSlices(), maximumPads);
        for (int i = 0; i < count && source.audio != nullptr; ++i)
        {
            request.sliceNames.add (sliceName (i));
            request.slices.push_back (audio_slicer::renderSlice (*source.audio, source.sampleRate,
                                                                 slices.sliceStart (i), slices.sliceEnd (i),
                                                                 fadeToggle.getToggleState()));
            request.ranges.push_back ({ slices.sliceStart (i), slices.sliceEnd (i) - slices.sliceStart (i) });
        }
        return request;
    }

    void SliceEditor::sendToDrumMachine()
    {
        if (onSendToDrumMachine == nullptr || source.audio == nullptr)
            return;
        const auto message = onSendToDrumMachine (makeSendRequest());
        refreshTargets();
        if (message.isNotEmpty())
        {
            setStatus (message);
            announce (message);
        }
    }
}
