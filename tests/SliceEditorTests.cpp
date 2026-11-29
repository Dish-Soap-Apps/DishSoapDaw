// The Chop to samples window's waveform: zooming, scrolling and keeping the
// keyboard's slice on screen.

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "ui/SliceEditor.h"
#include "HitTargetTestSupport.h"

using namespace dishsoap;
using Catch::Approx;

namespace
{
    // A key as the keyboard delivers it: a key code and the character typed.
    juce::KeyPress typed (juce::juce_wchar character)
    {
        return juce::KeyPress ((int) character, juce::ModifierKeys(), character);
    }

    struct WaveFixture
    {
        static constexpr double rate = 48000.0;
        juce::ScopedJuceInitialiser_GUI gui;
        std::shared_ptr<juce::AudioBuffer<float>> audio;
        audio_slicer::SliceSet slices { 8.0 };
        std::unique_ptr<SliceWaveform> wave;
        int viewChanges = 0;

        WaveFixture()
        {
            audio = std::make_shared<juce::AudioBuffer<float>> (1, (int) (8.0 * rate));
            for (int i = 0; i < audio->getNumSamples(); ++i)
                audio->setSample (0, i, 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 110.0 * i / rate));
            slices.setCuts ({ 1.0, 2.0, 4.0, 6.0 });   // slices: 0-1, 1-2, 2-4, 4-6, 6-8
            wave = std::make_unique<SliceWaveform> (slices, audio, rate);
            wave->setSize (1004, 216);   // a 1000-pixel-wide wave area
            wave->onViewChanged = [this] { ++viewChanges; };
        }

        // A wheel turn over the waveform at x (pixels), with or without Ctrl.
        void wheel (float x, float deltaY, bool ctrl)
        {
            auto source = juce::Desktop::getInstance().getMainMouseSource();
            const juce::ModifierKeys mods (ctrl ? juce::ModifierKeys::ctrlModifier : 0);
            const juce::MouseEvent e (source, { x, 100.0f }, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                      wave.get(), wave.get(), juce::Time::getCurrentTime(),
                                      { x, 100.0f }, juce::Time::getCurrentTime(), 0, false);
            juce::MouseWheelDetails details {};
            details.deltaY = deltaY;
            wave->mouseWheelMove (e, details);
        }
    };
}

TEST_CASE ("The slicer waveform zooms around the selected slice and back out", "[slices][zoom]")
{
    WaveFixture f;
    CHECK_FALSE (f.wave->isZoomed());
    CHECK (f.wave->getVisibleRange() == juce::Range<double> (0.0, 8.0));

    f.wave->setSelectedSlice (2);   // 2-4 s, middle at 3 s
    f.wave->zoomIn();
    CHECK (f.wave->isZoomed());
    CHECK (f.wave->getVisibleRange().getLength() == Approx (4.0));
    CHECK (f.wave->getVisibleRange().getStart() == Approx (1.5));   // 3 s stays where it was on screen
    CHECK (f.viewChanges == 1);

    f.wave->zoomOut();
    CHECK_FALSE (f.wave->isZoomed());
    f.wave->zoomOut();   // already showing everything
    CHECK (f.wave->getVisibleRange() == juce::Range<double> (0.0, 8.0));
    CHECK (f.viewChanges == 2);

    f.wave->zoomToSlice (3);   // 4-6 s with a tenth either side
    CHECK (f.wave->getVisibleRange().getStart() == Approx (3.8));
    CHECK (f.wave->getVisibleRange().getEnd() == Approx (6.2));
    f.wave->zoomToFit();
    CHECK_FALSE (f.wave->isZoomed());
}

TEST_CASE ("The slicer view stays inside the audio and stops near one sample per pixel", "[slices][zoom]")
{
    WaveFixture f;
    f.wave->setVisibleRange ({ -3.0, -1.0 });
    CHECK (f.wave->getVisibleRange() == juce::Range<double> (0.0, 2.0));
    f.wave->setVisibleRange ({ 7.0, 9.0 });
    CHECK (f.wave->getVisibleRange() == juce::Range<double> (6.0, 8.0));
    f.wave->setVisibleRange ({ 3.0, 3.0 + 1.0e-6 });
    CHECK (f.wave->getVisibleRange().getLength() == Approx (1000.0 / WaveFixture::rate));
    f.wave->setVisibleRange ({ -1.0, 20.0 });
    CHECK_FALSE (f.wave->isZoomed());
}

TEST_CASE ("Ctrl+wheel zooms at the pointer, the wheel scrolls, keys zoom and follow the slice",
           "[slices][zoom]")
{
    WaveFixture f;
    // The pointer at 3/4 of the way across: 6 s. Zooming keeps 6 s under it.
    const float x = 2.0f + 750.0f;
    f.wheel (x, 0.5f, true);
    const auto zoomed = f.wave->getVisibleRange();
    CHECK (zoomed.getLength() == Approx (8.0 * std::exp (-1.0)));
    CHECK (zoomed.getStart() + 0.75 * zoomed.getLength() == Approx (6.0));

    // A plain wheel turn scrolls while zoomed in (down = later).
    f.wheel (x, -0.2f, false);
    CHECK (f.wave->getVisibleRange().getStart() == Approx (zoomed.getStart() + 0.1 * zoomed.getLength()));
    CHECK (f.wave->getVisibleRange().getLength() == Approx (zoomed.getLength()));

    // Keys: 0 shows it all, + zooms in, Z fits the slice, Left follows the slice.
    CHECK (f.wave->keyPressed (typed ('0')));
    CHECK_FALSE (f.wave->isZoomed());
    f.wave->setSelectedSlice (4);   // 6-8 s
    CHECK (f.wave->keyPressed (typed ('z')));
    // 5.8-8.2 s would run past the end, so the view moves back inside.
    CHECK (f.wave->getVisibleRange().getStart() == Approx (5.6));
    CHECK (f.wave->getVisibleRange().getEnd() == Approx (8.0));
    CHECK (f.wave->keyPressed (juce::KeyPress (juce::KeyPress::homeKey)));   // slice 1, 0-1 s
    CHECK (f.wave->getVisibleRange().contains (0.0));
    CHECK (f.wave->getVisibleRange().contains (0.99));
    CHECK (f.wave->keyPressed (typed ('+')));
    CHECK (f.wave->getVisibleRange().getLength() == Approx (1.2));
    CHECK (f.wave->keyPressed (typed ('-')));
    CHECK (f.wave->getVisibleRange().getLength() == Approx (2.4));
    CHECK (f.wave->keyPressed (juce::KeyPress (juce::KeyPress::numberPadAdd)));
    CHECK (f.wave->getVisibleRange().getLength() == Approx (1.2));
}

TEST_CASE ("The zoom keys work from anywhere in the Chop window, and Ctrl+Z is left for undo",
           "[slices][zoom]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    SliceEditor::Source source;
    auto audio = std::make_shared<juce::AudioBuffer<float>> (1, 4 * 48000);
    audio->clear();
    source.audio = audio;
    source.sampleRate = 48000.0;
    source.name = "Loop";
    SliceEditor editor (source);
    editor.setSize (980, 500);

    // Every control under the waveform is a full-size press target.
    {
        std::vector<hit_target_test::SmallTarget> small;
        hit_target_test::collectSmallTargets (editor, small);
        INFO (hit_target_test::summarise (small));
        CHECK (small.empty());
    }

    SliceWaveform* wave = nullptr;
    for (auto* child : editor.getChildren())
        if (auto* found = dynamic_cast<SliceWaveform*> (child))
            wave = found;
    REQUIRE (wave != nullptr);

    // A key the focused button or list passes up reaches the waveform.
    CHECK (editor.keyPressed (typed ('+')));
    CHECK (wave->isZoomed());
    CHECK (editor.keyPressed (typed ('0')));
    CHECK_FALSE (wave->isZoomed());

    // Ctrl+Z is not Z: it stays with undo instead of zooming.
    const juce::KeyPress undo ('z', juce::ModifierKeys::ctrlModifier, 'z');
    CHECK_FALSE (wave->zoomKey (undo));
    CHECK_FALSE (editor.keyPressed (undo));
    CHECK_FALSE (wave->isZoomed());

    // Other keys still go on to the window.
    CHECK_FALSE (editor.keyPressed (typed ('q')));
}
