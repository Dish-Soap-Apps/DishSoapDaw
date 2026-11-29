#pragma once

#include "Eq.h"
#include "core/PluginUI.h"
#include <array>
#include <cmath>

namespace dishsoap
{
    // The graphical face of the EQ: a log-frequency response graph with a live
    // curve and one draggable handle per band. Drag a handle to set freq (x) +
    // gain (y); mouse-wheel over a peak handle to change its Q.
    //
    // Behind the curve are two spectra of the sound itself: grey going in,
    // green coming out, so what the EQ did can be seen as well as what it was
    // asked to do. The graph has two scales, both labelled: the curve's gain
    // down the left edge and the spectra's level down the right. The selected
    // band's frequency, gain and width are written at the top left.
    class EqEditor : public juce::AudioProcessorEditor,
                     private juce::Timer
    {
    public:
        explicit EqEditor (EqProcessor& p) : juce::AudioProcessorEditor (p), proc (p)
        {
            setTitle ("Parametric equalizer");
            setDescription ("Five draggable EQ bands with high-pass, low-pass, dynamic and mid-side controls");
            // The band's width first (the wheel also sets it, over a band's
            // point), then its four dynamic controls.
            const char* suffixes[] = { "_q", "_dyn", "_threshold", "_attack", "_release" };
            const double defaults[] = { 0.707, 0.0, -24.0, 10.0, 150.0 };
            for (int band = 0; band < eq::kNumBands; ++band)
            {
                for (int control = 0; control < numDynamicControls; ++control)
                {
                    auto slider = std::make_unique<juce::Slider> (
                        juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
                    slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 62, 15);
                    slider->setColour (juce::Slider::rotarySliderFillColourId, bandColour (band));
                    slider->setColour (juce::Slider::rotarySliderOutlineColourId,
                                       pui::line);
                    slider->setColour (juce::Slider::thumbColourId, pui::text);
                    slider->setColour (juce::Slider::textBoxTextColourId,
                                       pui::dim);
                    slider->setColour (juce::Slider::textBoxBackgroundColourId,
                                       juce::Colours::transparentBlack);
                    slider->setColour (juce::Slider::textBoxOutlineColourId,
                                       juce::Colours::transparentBlack);
                    slider->setDoubleClickReturnValue (true, defaults[control]);
                    if (control > 0)
                        slider->setTextValueSuffix (control < 3 ? " dB" : " ms");
                    // When each one does something (see refreshBandControls).
                    if (control == 0)
                        slider->setTooltip ("How narrow the band is: higher is narrower. "
                                            "Works for the Bell and Notch shapes");
                    else if (control == 1)
                        slider->setTooltip ("How far the band's gain moves with the level. "
                                            "Works for every shape but Notch");
                    else
                        slider->setTooltip ("Works when Range is not 0 and the shape is not Notch");
                    addAndMakeVisible (*slider);

                    const auto id = juce::String (eq::kBands[band].id) + suffixes[control];
                    dynamicAttachments[(size_t) band][(size_t) control]
                        = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                            proc.state(), id, *slider);
                    if (control == 0)
                    {
                        // Q has no unit, so the read-out names it, and keeps
                        // to two decimals instead of the parameter's seven.
                        slider->textFromValueFunction = [] (double value)
                        {
                            return "Q " + juce::String (value, 2);
                        };
                        slider->valueFromTextFunction = [] (const juce::String& typed)
                        {
                            return typed.retainCharacters ("0123456789.").getDoubleValue();
                        };
                        slider->updateText();
                    }
                    dynamicSliders[(size_t) band][(size_t) control] = std::move (slider);
                }

                auto typeBox = std::make_unique<juce::ComboBox>();
                typeBox->addItemList ({ "Low Shelf", "Bell", "Notch", "High Shelf" }, 1);
                typeBox->setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
                typeBox->setColour (juce::ComboBox::textColourId, pui::text);
                typeBox->setColour (juce::ComboBox::outlineColourId, bandColour (band).withAlpha (0.5f));
                typeBox->setTooltip ("Shape: the kind of filter this band is (low shelf, bell, notch or high shelf)");
                typeBox->onChange = [this] { refreshBandControls(); repaint(); };
                addAndMakeVisible (*typeBox);
                typeAttachments[(size_t) band]
                    = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
                        proc.state(), juce::String (eq::kBands[band].id) + "_type", *typeBox);
                typeBoxes[(size_t) band] = std::move (typeBox);

                auto modeBox = std::make_unique<juce::ComboBox>();
                modeBox->addItemList ({ "Stereo", "Mid", "Side" }, 1);
                modeBox->setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
                modeBox->setColour (juce::ComboBox::textColourId, pui::text);
                modeBox->setColour (juce::ComboBox::outlineColourId, bandColour (band).withAlpha (0.5f));
                modeBox->setTooltip ("Applies to: the full stereo signal, only its centre (Mid), or only its sides (Side)");
                modeBox->onChange = [this] { repaint(); };
                addAndMakeVisible (*modeBox);
                modeAttachments[(size_t) band]
                    = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
                        proc.state(), juce::String (eq::kBands[band].id) + "_mode", *modeBox);
                modeBoxes[(size_t) band] = std::move (modeBox);
            }

            outputSlider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            outputSlider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 62, 15);
            outputSlider.setColour (juce::Slider::rotarySliderFillColourId, pui::accent2);
            outputSlider.setColour (juce::Slider::rotarySliderOutlineColourId, pui::line);
            outputSlider.setColour (juce::Slider::thumbColourId, pui::text);
            outputSlider.setColour (juce::Slider::textBoxTextColourId, pui::dim);
            outputSlider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            outputSlider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            outputSlider.setTextValueSuffix (" dB");
            outputSlider.setDoubleClickReturnValue (true, 0.0);
            outputSlider.setTooltip ("Output level: turns the whole result up or down");
            addAndMakeVisible (outputSlider);
            outputAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                proc.state(), "output", outputSlider);

            // The slope of each cut filter: the wheel over its handle switches
            // it too, but that is no use without a wheel.
            hpSlopeButton.setTooltip ("High-pass slope: 12 or 24 dB per octave. "
                                      "Works once the high-pass is raised above 20 Hz");
            hpSlopeButton.setTitle ("High-pass slope");
            hpSlopeButton.setLookAndFeel (&buttonLookAndFeel);
            hpSlopeButton.onClick = [this] { proc.toggleHpSlope(); refreshBandControls(); repaint(); };
            addAndMakeVisible (hpSlopeButton);
            lpSlopeButton.setTooltip ("Low-pass slope: 12 or 24 dB per octave. "
                                      "Works once the low-pass is brought below 20 kHz");
            lpSlopeButton.setTitle ("Low-pass slope");
            lpSlopeButton.setLookAndFeel (&buttonLookAndFeel);
            lpSlopeButton.onClick = [this] { proc.toggleLpSlope(); refreshBandControls(); repaint(); };
            addAndMakeVisible (lpSlopeButton);

            selectBand (0);
            setSize (720, 504);
            startTimerHz (30);
        }

        ~EqEditor() override
        {
            stopTimer();
            hpSlopeButton.setLookAndFeel (nullptr);
            lpSlopeButton.setLookAndFeel (nullptr);
        }

        void paint (juce::Graphics& g) override
        {
            auto gb = graph();

            pui::background (g, getLocalBounds().toFloat());
            auto graphCard = gb.toFloat().expanded (1.0f, 0.0f);
            g.setColour (pui::bg0.withAlpha (0.86f));
            g.fillRoundedRectangle (graphCard, 4.0f);
            g.setColour (pui::line);
            g.drawRoundedRectangle (graphCard.reduced (0.5f), 4.0f, 1.0f);

            g.setColour (pui::accent2); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (pui::bg0);     g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (pui::text); g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("EQ", 38, 0, 260, 36, juce::Justification::centredLeft);
            g.setColour (pui::faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 DYNAMIC EQ"),
                        0, 0, getWidth() - 16 - 2 * slopeButtonWidth - 12, 36, juce::Justification::centredRight);

            // Grid + labels.
            g.setColour (pui::line.withAlpha (0.48f));
            for (double f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
                g.drawVerticalLine ((int) freqToX (f), (float) gb.getY(), (float) gb.getBottom());
            for (int db = -18; db <= 18; db += 6)
                g.drawHorizontalLine ((int) dbToY (db), (float) gb.getX(), (float) gb.getRight());

            g.setColour (pui::dim.withAlpha (0.42f));   // 0 dB emphasised
            g.drawHorizontalLine ((int) dbToY (0.0), (float) gb.getX(), (float) gb.getRight());

            // The sound itself, behind the EQ curve: its spectrum going in
            // (grey) and coming out (green).
            {
                const auto before = spectrumPath (proc.spectrum(), gb);
                const auto after = spectrumPath (proc.spectrumAfter(), gb);
                const auto filled = [&gb] (juce::Path path)
                {
                    path.lineTo ((float) gb.getRight(), (float) gb.getBottom());
                    path.lineTo ((float) gb.getX(), (float) gb.getBottom());
                    path.closeSubPath();
                    return path;
                };
                g.saveState();
                g.reduceClipRegion (gb);
                g.setColour (pui::before.withAlpha (0.22f)); g.fillPath (filled (before));
                g.setColour (pui::after.withAlpha (0.13f));  g.fillPath (filled (after));
                g.setColour (pui::before.withAlpha (0.55f)); g.strokePath (before, juce::PathStrokeType (1.0f));
                g.setColour (pui::after.withAlpha (0.85f));  g.strokePath (after, juce::PathStrokeType (1.2f));
                g.restoreState();
            }

            // The frequency scale, under the graph.
            g.setColour (pui::faint);
            g.setFont (juce::FontOptions (10.0f));
            for (auto fl : { std::pair<double, const char*> { 50.0, "50" }, { 100.0, "100" }, { 200.0, "200" },
                             { 500.0, "500" }, { 1000.0, "1k" }, { 2000.0, "2k" }, { 5000.0, "5k" },
                             { 10000.0, "10k" } })
                g.drawText (fl.second, (int) freqToX (fl.first) - 16, gb.getBottom() + 1, 32, 13,
                            juce::Justification::centred);
            g.drawText ("Hz", gb.getRight() - 24, gb.getBottom() + 1, 24, 13, juce::Justification::centredRight);

            // Combined response curve (+ a soft fill to the 0 dB line). The
            // dim curve is the static target; the bright curve moves with the
            // live dynamic gain so you can see what the detector is doing.
            bool anyDynamic = false;
            bool anySpatial = false;
            for (int b = 0; b < eq::kNumBands; ++b)
            {
                anyDynamic = anyDynamic || (proc.bandType (b) != eq::BandType::notch
                    && std::abs (proc.bandDynamicRange (b)) >= 0.05f);
                anySpatial = anySpatial || proc.bandMode (b) != eq::BandMode::stereo;
            }

            // Scales, key and the selected band's read-out go under the curve
            // and the handles, so a handle dragged to the top stays in view.
            drawGraphLabels (g, gb, anyDynamic, anySpatial);

            auto responsePath = [&] (bool live, int channelPath)
            {
                juce::Path path;
                for (int x = gb.getX(); x <= gb.getRight(); ++x)
                {
                    const double db = juce::Decibels::gainToDecibels (
                        combinedMag (xToFreq ((float) x), live, channelPath), -100.0);
                    if (x == gb.getX()) path.startNewSubPath ((float) x, dbToY (db));
                    else                path.lineTo ((float) x, dbToY (db));
                }
                return path;
            };

            if (anySpatial)
            {
                const auto midCurve = responsePath (true, (int) eq::BandMode::mid);
                const auto sideCurve = responsePath (true, (int) eq::BandMode::side);
                g.setColour (pui::accent);
                g.strokePath (midCurve, juce::PathStrokeType (2.0f));
                g.setColour (pui::accent2);
                g.strokePath (sideCurve, juce::PathStrokeType (2.0f));
            }
            else
            {
                if (anyDynamic)
                {
                    g.setColour (pui::dim.withAlpha (0.55f));
                    g.strokePath (responsePath (false, 0), juce::PathStrokeType (1.0f));
                }

                const auto curve = responsePath (true, 0);
                juce::Path fill (curve);
                fill.lineTo ((float) gb.getRight(), dbToY (0.0));
                fill.lineTo ((float) gb.getX(),     dbToY (0.0));
                fill.closeSubPath();
                g.setColour (pui::accent.withAlpha (0.14f));
                g.fillPath (fill);
                g.setColour (pui::accent);
                g.strokePath (curve, juce::PathStrokeType (2.0f));
            }

            // HP/LP handles: squares on the bottom edge, dragged sideways.
            // They live on the graph rather than in a control strip because the
            // graph is the thing you are already pointing at, and a cut you can
            // see the shape of is easier to set than a number.
            {
                const float yBase = (float) gb.getBottom() - 6.0f;
                auto drawCut = [&] (float hz, bool on, bool steep, const char* label)
                {
                    const float x = freqToX (hz);
                    g.setColour (on ? pui::warn : pui::line);
                    g.fillRoundedRectangle (x - 6.0f, yBase - 6.0f, 12.0f, 12.0f, 2.0f);
                    // The name is written above the handle, on the graph's dark
                    // ground, so it takes the handle's colour, not the ground's.
                    g.setColour (on ? pui::warn : pui::dim);
                    g.setFont (juce::FontOptions (10.0f));
                    // The name stays inside the graph when the handle is at
                    // an edge, which is where a cut that is off sits.
                    const float labelX = juce::jlimit ((float) gb.getX() + 2.0f, (float) gb.getRight() - 78.0f, x - 38.0f);
                    g.drawText (juce::String (label) + (on ? (steep ? " 24" : " 12") : ""),
                                juce::Rectangle<float> (labelX, yBase - 20.0f, 76.0f, 12.0f),
                                juce::Justification::centred);
                };
                drawCut (proc.hpFreq(), proc.hpFreq() > 20.5f,    proc.hpSteep(), "High-pass");
                drawCut (proc.lpFreq(), proc.lpFreq() < 19900.0f, proc.lpSteep(), "Low-pass");
            }

            // Band handles.
            for (int b = 0; b < eq::kNumBands; ++b)
            {
                const float x = freqToX (proc.bandFreq (b));
                const bool notch = proc.bandType (b) == eq::BandType::notch;
                const float shownGain = notch ? 0.0f : proc.bandGain (b);
                const float y = dbToY (shownGain);
                const float range = proc.bandDynamicRange (b);
                if (! notch && std::abs (range) >= 0.05f)
                {
                    const float rangeY = dbToY (juce::jlimit (-18.0f, 18.0f,
                        proc.bandGain (b) + range));
                    const float liveY = dbToY (juce::jlimit (-18.0f, 18.0f,
                        proc.bandGain (b) + proc.bandDynamicGain (b)));
                    g.setColour (bandColour (b).withAlpha (0.35f));
                    g.drawLine (x, y, x, rangeY, 1.5f);
                    g.setColour (bandColour (b).withAlpha (0.9f));
                    g.drawEllipse (x - 8.0f, liveY - 8.0f, 16.0f, 16.0f, 1.5f);
                }
                g.setColour (bandColour (b).withAlpha (0.92f));
                if (notch)
                {
                    juce::Path diamond;
                    diamond.startNewSubPath (x, y - 7.0f);
                    diamond.lineTo (x + 7.0f, y);
                    diamond.lineTo (x, y + 7.0f);
                    diamond.lineTo (x - 7.0f, y);
                    diamond.closeSubPath();
                    g.fillPath (diamond);
                }
                else
                {
                    g.fillEllipse (x - 6.0f, y - 6.0f, 12.0f, 12.0f);
                }
                g.setColour (pui::text.withAlpha (0.85f));
                g.drawEllipse (x - (b == selectedBand ? 8.0f : 6.0f),
                               y - (b == selectedBand ? 8.0f : 6.0f),
                               b == selectedBand ? 16.0f : 12.0f,
                               b == selectedBand ? 16.0f : 12.0f, 1.5f);
            }

            drawDynamicPanel (g);
        }

        void resized() override
        {
            auto panel = dynamicPanel();
            auto controls = dialRow();
            auto outputArea = controls.removeFromRight (76);
            const int width = controls.getWidth() / numDynamicControls;
            // Each dial right under its name and its read-out right under the
            // dial (the default dial is drawn 10 px inside its room).
            const auto dialBounds = [this] (juce::Rectangle<int> column)
            {
                const int room = juce::jmin (column.getWidth(), column.getHeight() - dialLabelHeight - valueHeight + 6);
                return juce::Rectangle<int> (column.getX(), column.getY() + dialLabelHeight - 6,
                                             column.getWidth(), room + valueHeight);
            };
            for (int band = 0; band < eq::kNumBands; ++band)
            {
                for (int control = 0; control < numDynamicControls; ++control)
                    dynamicSliders[(size_t) band][(size_t) control]->setBounds (
                        dialBounds ({ controls.getX() + control * width, controls.getY(), width, controls.getHeight() }));
                auto info = panel.withTrimmedRight (panel.getWidth() - 205);
                typeBoxes[(size_t) band]->setBounds (info.getX() + 3, info.getY() + combosTop, 96, 36);
                modeBoxes[(size_t) band]->setBounds (info.getX() + 104, info.getY() + combosTop, 96, 36);
            }
            outputSlider.setBounds (dialBounds (outputArea));
            lpSlopeButton.setBounds (getWidth() - 10 - slopeButtonWidth, 1, slopeButtonWidth, 36);
            hpSlopeButton.setBounds (lpSlopeButton.getX() - 6 - slopeButtonWidth, 1, slopeButtonWidth, 36);
        }

        // -2 = the HP handle, -3 = the LP handle, >= 0 = a band.
        int cutHandleAt (juce::Point<float> p) const
        {
            auto gb = graph();
            // A full-size grab zone around each handle at the bottom edge.
            if (p.y < (float) gb.getBottom() - 36.0f)
                return 0;
            const float toHp = std::abs (p.x - freqToX (proc.hpFreq()));
            const float toLp = std::abs (p.x - freqToX (proc.lpFreq()));
            if (toHp < 18.0f && toHp <= toLp) return -2;
            if (toLp < 18.0f)                 return -3;
            return 0;
        }

        // Where a cut handle is drawn, and where a band's point is.
        juce::Point<float> cutMarker (int cut) const
        {
            return { freqToX (cut == -2 ? proc.hpFreq() : proc.lpFreq()), (float) graph().getBottom() - 8.0f };
        }
        juce::Point<float> bandPoint (int b) const
        {
            const float shownGain = proc.bandType (b) == eq::BandType::notch ? 0.0f : proc.bandGain (b);
            return { freqToX (proc.bandFreq (b)), dbToY (shownGain) };
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (dynamicPanel().contains (e.getPosition()))
            {
                for (int band = 0; band < eq::kNumBands; ++band)
                    if (bandTab (band).contains (e.getPosition()))
                    {
                        selectBand (band);
                        return;
                    }
                return;
            }
            // A band's point pulled down beside a cut handle is still the
            // nearer of the two when the press is on it.
            const int band = nearestHandle (e.position);
            if (const int cut = cutHandleAt (e.position); cut < 0)
            {
                const bool bandNearer = band >= 0
                    && bandPoint (band).getDistanceFrom (e.position) < cutMarker (cut).getDistanceFrom (e.position);
                if (! bandNearer)
                {
                    dragBand = cut;
                    return;
                }
            }
            dragBand = band;
            if (dragBand >= 0) selectBand (dragBand);
        }

        // Double-click a cut handle to switch it off - the fastest way to undo
        // a filter is the same gesture everywhere else in the app.
        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (const int cut = cutHandleAt (e.position); cut == -2) proc.setHpFreq (20.0f);
            else if (cut == -3)                                      proc.setLpFreq (20000.0f);
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            auto gbb = graph();
            const float clampedX = juce::jlimit ((float) gbb.getX(), (float) gbb.getRight(), e.position.x);
            if (dragBand == -2) { proc.setHpFreq ((float) xToFreq (clampedX)); repaint(); return; }
            if (dragBand == -3) { proc.setLpFreq ((float) xToFreq (clampedX)); repaint(); return; }
            if (dragBand < 0)
                return;
            auto gb = graph();
            proc.setBandFreq (dragBand, (float) xToFreq (juce::jlimit ((float) gb.getX(), (float) gb.getRight(), e.position.x)));
            if (proc.bandType (dragBand) != eq::BandType::notch)
                proc.setBandGain (dragBand, (float) yToDb (juce::jlimit (
                    (float) gb.getY(), (float) gb.getBottom(), e.position.y)));
            repaint();
        }

        void mouseUp (const juce::MouseEvent&) override { dragBand = -1; }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            // Over a cut handle, the wheel switches 12 <-> 24 dB/oct.
            if (const int cut = cutHandleAt (e.position); cut < 0)
            {
                if (cut == -2) proc.toggleHpSlope();
                else           proc.toggleLpSlope();
                repaint();
                return;
            }

            const int b = nearestHandle (e.position);
            if (b >= 0 && (proc.bandType (b) == eq::BandType::peak
                           || proc.bandType (b) == eq::BandType::notch))
            {
                const float q = proc.bandQ (b) * (w.deltaY > 0.0f ? 1.12f : 0.89f);
                proc.setBandQ (b, juce::jlimit (0.1f, 10.0f, q));
                repaint();
            }
        }

    private:
        void timerCallback() override
        {
            proc.spectrum().update();
            proc.spectrumAfter().update();
            refreshBandControls();
            repaint();
        }

        juce::Rectangle<int> graph() const
        {
            return getLocalBounds().reduced (10).withTrimmedTop (38).withTrimmedBottom (panelHeight + 14);
        }

        juce::Rectangle<int> dynamicPanel() const
        {
            auto bounds = getLocalBounds().reduced (10);
            return bounds.removeFromBottom (panelHeight);
        }

        // The panel's dials: their names, the dials and their read-outs, as
        // one block centred in the panel's height.
        juce::Rectangle<int> dialRow() const
        {
            auto row = dynamicPanel().withTrimmedLeft (220).reduced (3, 8);
            const int width = (row.getWidth() - 76) / numDynamicControls;
            const int blockHeight = juce::jmin (row.getHeight(), dialLabelHeight - 6 + width + valueHeight);
            return row.withSizeKeepingCentre (row.getWidth(), blockHeight);
        }

        // Where the info column's rows sit, from the top of the panel.
        static constexpr int panelHeight = 152;
        static constexpr int captionsTop = 47, combosTop = 60, meterTop = 104, statusTop = 132;
        static constexpr int dialLabelHeight = 12, valueHeight = 15;

        juce::Rectangle<int> bandTab (int band) const
        {
            auto tabs = dynamicPanel().withTrimmedRight (dynamicPanel().getWidth() - 205)
                                      .withTrimmedTop (7).withHeight (36);
            const int width = tabs.getWidth() / eq::kNumBands;
            return { tabs.getX() + band * width, tabs.getY(), width - 3, tabs.getHeight() };
        }

        float  freqToX (double f) const
        {
            auto gb = graph();
            const double t = std::log (f / 20.0) / std::log (20000.0 / 20.0);
            return (float) (gb.getX() + t * gb.getWidth());
        }
        double xToFreq (float x) const
        {
            auto gb = graph();
            const double t = juce::jlimit (0.0, 1.0, ((double) x - gb.getX()) / (double) gb.getWidth());
            return 20.0 * std::pow (20000.0 / 20.0, t);
        }
        float  dbToY (double db) const
        {
            auto gb = graph();
            db = juce::jlimit (-18.0, 18.0, db);
            return (float) (gb.getBottom() - ((db + 18.0) / 36.0) * gb.getHeight());
        }
        double yToDb (float y) const
        {
            auto gb = graph();
            return juce::jlimit (0.0, 1.0, ((double) gb.getBottom() - y) / (double) gb.getHeight()) * 36.0 - 18.0;
        }

        double combinedMag (double f, bool includeDynamic, int channelPath = 0) const
        {
            double m = 1.0;
            const double s = proc.currentSampleRate();
            for (int b = 0; b < eq::kNumBands; ++b)
            {
                const auto mode = proc.bandMode (b);
                if (channelPath > 0 && mode != eq::BandMode::stereo
                    && (int) mode != channelPath)
                    continue;
                dsp::Biquad bq;
                const float freq = proc.bandFreq (b);
                const float gain = proc.bandGain (b)
                    + (includeDynamic ? proc.bandDynamicGain (b) : 0.0f);
                const float q = proc.bandQ (b);
                switch (proc.bandType (b))
                {
                    case eq::BandType::lowShelf:  bq.makeLowShelf  (s, freq, gain); break;
                    case eq::BandType::highShelf: bq.makeHighShelf (s, freq, gain); break;
                    case eq::BandType::peak:      bq.makePeak      (s, freq, q, gain); break;
                    case eq::BandType::notch:     bq.makeNotch     (s, freq, q); break;
                }
                m *= bq.magnitude (f, s);
            }

            // The HP/LP have to be in the drawn curve too - a graph that omits
            // them would show a flat bottom end while the audio has none.
            const float hpF = proc.hpFreq(), lpF = proc.lpFreq();
            if (hpF > 20.5f)
            {
                dsp::Biquad h; h.makeHighpass (s, hpF, 0.707f);
                const double mag = h.magnitude (f, s);
                m *= proc.hpSteep() ? mag * mag : mag;
            }
            if (lpF < 19900.0f)
            {
                dsp::Biquad lo; lo.makeLowpass (s, lpF, 0.707f);
                const double mag = lo.magnitude (f, s);
                m *= proc.lpSteep() ? mag * mag : mag;
            }
            return m;
        }

        // One spectrum as a line across the graph. The analyser gives 0 to 1
        // for -100 to 0 dB, which is drawn bottom to top.
        juce::Path spectrumPath (const dsp::SpectrumAnalyser& analyser, juce::Rectangle<int> gb) const
        {
            const double s = proc.currentSampleRate();
            juce::Path path;
            for (int x = gb.getX(); x <= gb.getRight(); ++x)
            {
                const float mag = analyser.magnitudeForFreq (xToFreq ((float) x), s);
                const float y = (float) gb.getBottom() - mag * (float) gb.getHeight();
                if (x == gb.getX()) path.startNewSubPath ((float) x, y);
                else                path.lineTo ((float) x, y);
            }
            return path;
        }

        static juce::String frequencyText (float hz)
        {
            return hz < 1000.0f ? juce::String (juce::roundToInt (hz)) + " Hz"
                                : juce::String (hz / 1000.0f, hz < 10000.0f ? 2 : 1) + " kHz";
        }
        static juce::String gainText (float db)
        {
            if (std::abs (db) < 0.05f)
                return "0.0 dB";
            return (db > 0.0f ? "+" : "") + juce::String (db, 1) + " dB";
        }

        // What the selected band is set to, or the cut filter being dragged.
        juce::String selectionText() const
        {
            if (dragBand == -2)
                return "High-pass   " + (proc.hpFreq() > 20.5f
                    ? frequencyText (proc.hpFreq()) + (proc.hpSteep() ? "   24 dB/oct" : "   12 dB/oct")
                    : juce::String ("off"));
            if (dragBand == -3)
                return "Low-pass   " + (proc.lpFreq() < 19900.0f
                    ? frequencyText (proc.lpFreq()) + (proc.lpSteep() ? "   24 dB/oct" : "   12 dB/oct")
                    : juce::String ("off"));

            const int b = selectedBand;
            const auto type = proc.bandType (b);
            juce::String text = juce::String (eq::kBands[b].name) + "   " + frequencyText (proc.bandFreq (b));
            text << "   " << (type == eq::BandType::notch ? juce::String ("notch") : gainText (proc.bandGain (b)));
            if (type == eq::BandType::peak || type == eq::BandType::notch)
                text << "   Q " << juce::String (proc.bandQ (b), 2);
            else
                text << "   shelf";
            return text;
        }

        // The graph's two scales, its key and the selected band's read-out.
        void drawGraphLabels (juce::Graphics& g, juce::Rectangle<int> gb, bool anyDynamic, bool anySpatial)
        {
            // Left edge: the gain of the EQ curve. Each label sits just above
            // its grid line, so a flat curve along 0 dB does not run through
            // the "0 dB".
            const auto gainColour = pui::accent.interpolatedWith (pui::faint, 0.45f);
            g.setFont (juce::FontOptions (10.0f));
            g.setColour (gainColour);
            for (int db = 12; db >= -12; db -= 6)
                g.drawText ((db > 0 ? "+" : "") + juce::String (db) + " dB", gb.getX() + 4, (int) dbToY (db) - 14, 44, 12,
                            juce::Justification::centredLeft);
            g.drawText ("EQ gain", gb.getX() + 4, (int) dbToY (12.0) - 26, 60, 12, juce::Justification::centredLeft);

            // Right edge: the level of the two spectra. A full-scale sine
            // reads 6 dB under the analyser's own top (its window is scaled to
            // average 1, and half a sine's energy is in each of two bins), so
            // the labels are placed to read 0 dB for one.
            const auto levelY = [&gb] (float db)
            {
                return (float) gb.getBottom() - (db - 6.02f + 100.0f) / 100.0f * (float) gb.getHeight();
            };
            g.setColour (pui::before.withAlpha (0.8f));
            for (int db = -20; db >= -80; db -= 20)
            {
                const int y = (int) levelY ((float) db);
                g.drawHorizontalLine (y, (float) gb.getRight() - 5.0f, (float) gb.getRight());
                g.drawText (juce::String (db) + " dB", gb.getRight() - 52, y - 6, 44, 12,
                            juce::Justification::centredRight);
            }
            g.drawText ("Level", gb.getRight() - 52, (int) levelY (-20.0f) - 21, 44, 12, juce::Justification::centredRight);

            // The key, top right.
            const juce::Font keyFont (juce::FontOptions (10.5f));
            juce::StringArray names { "Before", "After" };
            juce::Array<juce::Colour> colours { pui::before, pui::after };
            if (anySpatial)
            {
                names.add ("Mid curve");  colours.add (pui::accent);
                names.add ("Side curve"); colours.add (pui::accent2);
            }
            else
            {
                names.add ("EQ curve"); colours.add (pui::accent);
                if (anyDynamic) { names.add ("At rest"); colours.add (pui::dim.withAlpha (0.7f)); }
            }
            int keyWidth = 0;
            for (const auto& name : names)
                keyWidth += 10 + 5 + juce::GlyphArrangement::getStringWidthInt (keyFont, name) + 14;
            auto key = juce::Rectangle<int> (gb.getRight() - 6 - keyWidth, gb.getY() + 4, keyWidth, 16);
            g.setColour (pui::bg0.withAlpha (0.72f));
            g.fillRoundedRectangle (key.expanded (4, 0).toFloat(), 3.0f);
            for (int i = 0; i < names.size(); ++i)
                pui::legendKey (g, key, colours[i], names[i]);

            // The selected band, top left.
            const juce::Font readoutFont (juce::FontOptions (11.0f).withStyle ("Bold"));
            const auto text = selectionText();
            const int textWidth = juce::GlyphArrangement::getStringWidthInt (readoutFont, text);
            const juce::Rectangle<int> tab (gb.getX() + 4, gb.getY() + 4, textWidth + 14, 16);
            g.setColour (pui::bg0.withAlpha (0.72f));
            g.fillRoundedRectangle (tab.toFloat(), 3.0f);
            g.setColour (dragBand < -1 ? pui::warn : bandColour (selectedBand));
            g.setFont (readoutFont);
            g.drawText (text, tab, juce::Justification::centred);
        }

        void drawDynamicPanel (juce::Graphics& g)
        {
            const auto panel = dynamicPanel();
            auto panelF = panel.toFloat();
            g.setColour (juce::Colours::black.withAlpha (0.28f));
            g.fillRoundedRectangle (panelF.translated (0.0f, 2.0f), 5.0f);
            g.setGradientFill ({ pui::panelHi, panelF.getX(), panelF.getY(),
                                 pui::panel, panelF.getX(), panelF.getBottom(), false });
            g.fillRoundedRectangle (panelF, 5.0f);
            g.setColour (pui::line);
            g.drawRoundedRectangle (panelF.reduced (0.5f), 5.0f, 1.0f);

            for (int band = 0; band < eq::kNumBands; ++band)
            {
                const auto tab = bandTab (band);
                g.setColour (band == selectedBand
                    ? bandColour (band).withAlpha (0.85f) : pui::panelHi);
                g.fillRoundedRectangle (tab.toFloat(), 3.0f);
                g.setColour (band == selectedBand ? pui::bg0 : pui::dim);
                g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                // "Low Mid" and "High Mid" go over two lines rather than
                // being shortened.
                g.drawFittedText (eq::kBands[band].name, tab.reduced (2, 2), juce::Justification::centred, 2, 1.0f);
            }

            const float level = proc.bandDetectorLevel (selectedBand);
            const float threshold = proc.bandThreshold (selectedBand);
            const float movement = proc.bandDynamicGain (selectedBand);
            const float range = proc.bandDynamicRange (selectedBand);
            const bool notch = proc.bandType (selectedBand) == eq::BandType::notch;
            const bool active = ! notch && std::abs (range) >= 0.05f;

            // The level this band's dynamics listen to, -60 to 0 dB, with the
            // threshold marked on it. It reads only while the band is dynamic
            // (Range not 0): a static band measures nothing.
            auto info = panel.withTrimmedRight (panel.getWidth() - 205);
            // What the two drop-downs choose.
            g.setColour (pui::dim);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("Shape", info.getX() + 5, info.getY() + captionsTop, 92, 12, juce::Justification::centredLeft);
            g.drawText ("Applies to", info.getX() + 106, info.getY() + captionsTop, 92, 12, juce::Justification::centredLeft);

            auto meter = juce::Rectangle<float> ((float) info.getX() + 3.0f,
                (float) info.getY() + (float) meterTop, (float) info.getWidth() - 8.0f, 7.0f);
            g.setColour (pui::bg0);
            g.fillRoundedRectangle (meter, 3.0f);
            const float level01 = juce::jlimit (0.0f, 1.0f, (level + 60.0f) / 60.0f);
            const float threshold01 = juce::jlimit (0.0f, 1.0f, (threshold + 60.0f) / 60.0f);
            if (level01 > 0.0f)
            {
                g.setColour (bandColour (selectedBand).withAlpha (active ? 0.85f : 0.25f));
                g.fillRoundedRectangle (meter.withWidth (meter.getWidth() * level01), 3.0f);
            }
            g.setColour (pui::setPoint.withAlpha (active ? 1.0f : 0.4f));
            g.fillRect (juce::Rectangle<float> (meter.getX() + meter.getWidth() * threshold01 - 1.0f,
                                                meter.getY() - 2.0f, 2.0f, meter.getHeight() + 4.0f));

            g.setColour (pui::faint);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("-60", info.getX() + 3, info.getY() + meterTop + 9, 26, 12,
                        juce::Justification::centredLeft);
            g.drawText ("0 dB", info.getRight() - 38, info.getY() + meterTop + 9, 34, 12,
                        juce::Justification::centredRight);
            auto meterKey = juce::Rectangle<int> (info.getX() + 31, info.getY() + meterTop + 8, 134, 14);
            pui::legendKey (g, meterKey, bandColour (selectedBand), "Level");
            pui::legendKey (g, meterKey, pui::setPoint, "Threshold");

            g.setColour (pui::dim);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText (notch ? juce::String ("Notch: no dynamics")
                              : active ? ("Gain moved " + gainText (movement))
                                       : juce::String ("Static (Range is 0)"),
                        info.getX() + 3, info.getY() + statusTop, 112, 12,
                        juce::Justification::centredLeft);
            // What the dynamics listen to: the EQ's own input, or the
            // sidechain when the host feeds one.
            const bool external = proc.uiExternalSidechain.load (std::memory_order_relaxed);
            g.setColour (external ? pui::accent2 : pui::faint);
            g.drawText (external ? "Hears: sidechain" : "Hears: input",
                        info.getRight() - 88, info.getY() + statusTop, 85, 12,
                        juce::Justification::centredRight);

            static const char* labels[numDynamicControls] =
                { "WIDTH (Q)", "RANGE", "THRESHOLD", "ATTACK", "RELEASE" };
            auto controls = dialRow();
            auto outputArea = controls.removeFromRight (76);
            const int width = controls.getWidth() / numDynamicControls;
            g.setColour (pui::faint);
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            for (int control = 0; control < numDynamicControls; ++control)
                g.drawText (labels[control], controls.getX() + control * width,
                            controls.getY(), width, dialLabelHeight, juce::Justification::centred);
            g.drawText ("OUTPUT", outputArea.getX(), outputArea.getY(),
                        outputArea.getWidth(), dialLabelHeight, juce::Justification::centred);
        }

        void selectBand (int band)
        {
            selectedBand = juce::jlimit (0, eq::kNumBands - 1, band);
            for (int b = 0; b < eq::kNumBands; ++b)
            {
                for (int control = 0; control < numDynamicControls; ++control)
                    dynamicSliders[(size_t) b][(size_t) control]->setVisible (b == selectedBand);
                typeBoxes[(size_t) b]->setVisible (b == selectedBand);
                modeBoxes[(size_t) b]->setVisible (b == selectedBand);
            }
            refreshBandControls();
            repaint();
        }

        void refreshBandControls()
        {
            const auto type = proc.bandType (selectedBand);
            const bool dynamicAvailable = type != eq::BandType::notch;
            auto& sliders = dynamicSliders[(size_t) selectedBand];
            // Width shapes a bell or a notch; the shelves do not use it.
            pui::setActive (*sliders[0],
                            type == eq::BandType::peak || type == eq::BandType::notch);
            // A notch has no gain to move, so no dynamics at all. Otherwise
            // Range is the amount: at 0 the band is static and the processor
            // never reads Threshold, Attack or Release.
            pui::setActive (*sliders[1], dynamicAvailable);
            const bool dynamicInUse = dynamicAvailable
                && std::abs (sliders[1]->getValue()) >= 0.05;
            for (int control = 2; control < numDynamicControls; ++control)
                pui::setActive (*sliders[(size_t) control], dynamicInUse);
            // The cut filters are out of the signal at their end stops, and a
            // slope with no filter does nothing.
            pui::setActive (hpSlopeButton, proc.hpFreq() > 20.5f);
            pui::setActive (lpSlopeButton, proc.lpFreq() < 19900.0f);
            hpSlopeButton.setButtonText (proc.hpSteep() ? "High-pass 24 dB" : "High-pass 12 dB");
            lpSlopeButton.setButtonText (proc.lpSteep() ? "Low-pass 24 dB" : "Low-pass 12 dB");
        }

        int nearestHandle (juce::Point<float> p) const
        {
            int best = -1;
            float bestD = 20.0f;
            for (int b = 0; b < eq::kNumBands; ++b)
            {
                const float shownGain = proc.bandType (b) == eq::BandType::notch
                    ? 0.0f : proc.bandGain (b);
                const juce::Point<float> h (freqToX (proc.bandFreq (b)), dbToY (shownGain));
                const float d = p.getDistanceFrom (h);
                if (d < bestD) { bestD = d; best = b; }
            }
            return best;
        }

        juce::Colour bandColour (int b) const
        {
            const juce::Colour colours[eq::kNumBands] = {
                pui::accent2.interpolatedWith (pui::accent, 0.18f),
                pui::accent2,
                pui::warn,
                pui::danger,
                pui::accent
            };
            return colours[juce::jlimit (0, eq::kNumBands - 1, b)];
        }

        EqProcessor& proc;
        int dragBand = -1;
        int selectedBand = 0;
        static constexpr int numDynamicControls = 5;   // the band's width, then its dynamics
        using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
        std::array<std::array<std::unique_ptr<juce::Slider>, numDynamicControls>,
                   eq::kNumBands> dynamicSliders;
        std::array<std::array<std::unique_ptr<SliderAttachment>, numDynamicControls>,
                   eq::kNumBands> dynamicAttachments;
        using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
        std::array<std::unique_ptr<juce::ComboBox>, eq::kNumBands> typeBoxes, modeBoxes;
        std::array<std::unique_ptr<ComboAttachment>, eq::kNumBands> typeAttachments,
                                                                    modeAttachments;
        juce::Slider outputSlider;
        juce::TextButton hpSlopeButton, lpSlopeButton;
        static constexpr int slopeButtonWidth = 116;
        // The two slope buttons' words at a size that fits them.
        struct ButtonLookAndFeel : juce::LookAndFeel_V4
        {
            juce::Font getTextButtonFont (juce::TextButton&, int) override { return juce::FontOptions (12.5f); }
        };
        ButtonLookAndFeel buttonLookAndFeel;
        std::unique_ptr<SliderAttachment> outputAttachment;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EqEditor)
    };
}
