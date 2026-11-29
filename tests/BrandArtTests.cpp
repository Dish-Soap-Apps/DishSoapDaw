#include <catch2/catch_test_macros.hpp>
#include "ui/theme/BrandArt.h"
#include "ui/SplashScreen.h"
#include "ui/AboutPanel.h"
#include "ui/WelcomePanel.h"

TEST_CASE ("Brand artwork preserves the supplied mark, small cut and wordmark", "[branding]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    const auto mark = dishsoap::brand::mark();
    const auto wordmark = dishsoap::brand::lockup();
    REQUIRE (mark != nullptr);
    REQUIRE (wordmark != nullptr);
    CHECK (mark->getDrawableBounds() == juce::Rectangle<float> (1024.0f, 1024.0f));
    CHECK (wordmark->getDrawableBounds() == juce::Rectangle<float> (3000.0f, 1141.0f));

    for (const auto* drawable : { mark.get(), wordmark.get() })
    {
        const auto* raster = dynamic_cast<const juce::DrawableImage*> (drawable);
        REQUIRE (raster != nullptr);
        const auto& image = raster->getImage();
        CHECK (image.hasAlphaChannel());
        CHECK (image.getPixelAt (0, 0).getAlpha() == 0);
    }

    // The small cut is a drawing of the bottle: taller than wide, and it
    // paints the bottle's purple and the white waveform when drawn at the
    // size the rail uses.
    const auto small = dishsoap::brand::markSmall();
    REQUIRE (small != nullptr);
    const auto smallBounds = small->getDrawableBounds();
    CHECK (smallBounds.getHeight() > smallBounds.getWidth());
    juce::Image canvas (juce::Image::ARGB, 26, 26, true);
    {
        juce::Graphics g (canvas);
        small->drawWithin (g, canvas.getBounds().toFloat(), juce::RectanglePlacement::centred, 1.0f);
    }
    CHECK (canvas.getPixelAt (0, 0).getAlpha() == 0);
    int purple = 0, white = 0;
    for (int y = 0; y < canvas.getHeight(); ++y)
        for (int x = 0; x < canvas.getWidth(); ++x)
        {
            const auto pixel = canvas.getPixelAt (x, y);
            if (pixel.getAlpha() < 250)
                continue;
            if (pixel == juce::Colour (0xff5b34d6))
                ++purple;
            else if (pixel.getBrightness() > 0.95f && pixel.getSaturation() < 0.1f)
                ++white;
        }
    CHECK (purple > 60);
    CHECK (white > 8);

    // All consumers decode the same resources, not independently maintained logos.
    const auto icon = dishsoap::brand::icon();
    REQUIRE (icon != nullptr);
    CHECK (icon->getDrawableBounds() == mark->getDrawableBounds());
}

TEST_CASE ("Brand surfaces render at normal and compact sizes", "[branding]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::SplashScreen splash;
    for (const auto bounds : { juce::Rectangle<int> (800, 600),
                               juce::Rectangle<int> (520, 480) })
    {
        splash.setBounds (bounds);
        const auto image = splash.createComponentSnapshot (splash.getLocalBounds());
        REQUIRE (image.isValid());
        CHECK (image.getWidth() == bounds.getWidth());
        CHECK (image.getHeight() == bounds.getHeight());
    }
    dishsoap::AboutPanel about;
    dishsoap::WelcomePanel welcome;
    CHECK (about.createComponentSnapshot (about.getLocalBounds()).isValid());
    CHECK (welcome.createComponentSnapshot (welcome.getLocalBounds()).isValid());
}

// Explicit opt-in: review the actual component painters without changing a
// user's preferences, opening a session, or replacing historical baselines.
TEST_CASE ("Render current brand surfaces for visual review", "[.][branding-preview]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    const auto path = juce::SystemStats::getEnvironmentVariable ("DISHSOAP_BRAND_PREVIEW_DIR", {});
    REQUIRE (path.isNotEmpty());
    const juce::File directory (path);
    REQUIRE (directory.createDirectory().wasOk());
    const auto capture = [&] (juce::Component& component, const juce::String& name)
    {
        const auto image = component.createComponentSnapshot (component.getLocalBounds());
        auto stream = directory.getChildFile (name + ".png").createOutputStream();
        REQUIRE (stream != nullptr);
        REQUIRE (stream->setPosition (0));
        REQUIRE (stream->truncate().wasOk());
        REQUIRE (juce::PNGImageFormat{}.writeImageToStream (image, *stream));
    };
    dishsoap::SplashScreen splash;
    splash.setSize (800, 600);
    capture (splash, "splash");
    splash.setSize (520, 480);
    capture (splash, "splash-compact");
    dishsoap::AboutPanel about;
    capture (about, "about");
    dishsoap::WelcomePanel welcome;
    capture (welcome, "welcome");
}
