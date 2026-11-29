#include <juce_gui_extra/juce_gui_extra.h>

#include "AudioEditorComponent.h"
#include "ui/theme/DishSoapLookAndFeel.h"
#include "settings/AppSettings.h"

namespace dishsoap
{
    // Dish Soap Audio: the bundled standalone destructive audio editor. One
    // application instance owns a tabbed set of documents — the DAW (or file
    // manager) hands it files on the command line and later launches forward
    // additional files into the existing tab set.
    class DishSoapAudioApplication : public juce::JUCEApplication
    {
    public:
        DishSoapAudioApplication() = default;

        const juce::String getApplicationName() override    { return "Dish Soap Audio"; }
        const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
        bool moreThanOneInstanceAllowed() override          { return false; }

        void initialise (const juce::String& commandLine) override
        {
            const bool startupSmoke = juce::JUCEApplicationBase::getCommandLineParameterArray()
                                          .contains ("--startup-smoke")
                                      || juce::StringArray::fromTokens (commandLine, true)
                                             .contains ("--startup-smoke");
            juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
            // The editor follows the Interface scale chosen in the DAW's
            // Settings, so the two are the same size on the same screen. It
            // only reads the setting: the DAW is where it is changed.
            {
                AppSettings settings;
                if (const double scale = settings.getUiScale(); std::abs (scale - 1.0) > 0.001)
                    juce::Desktop::getInstance().setGlobalScaleFactor ((float) scale);
            }
            mainWindow = std::make_unique<MainWindow> ("Dish Soap Audio", startupSmoke);
            openFromCommandLine (commandLine);
            if (startupSmoke)
                juce::Timer::callAfterDelay (1500, [] { JUCEApplication::quit(); });
        }

        // The DAW "sends" files by launching us again — route to this instance.
        void anotherInstanceStarted (const juce::String& commandLine) override
        {
            openFromCommandLine (commandLine);
            if (mainWindow != nullptr)
                mainWindow->toFront (true);
        }

        void shutdown() override
        {
            mainWindow = nullptr;
            juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        }

        void systemRequestedQuit() override
        {
            auto* content = mainWindow != nullptr
                ? dynamic_cast<AudioEditorComponent*> (mainWindow->getContentComponent())
                : nullptr;
            if (content != nullptr && content->hasUnsavedChanges())
                content->confirmQuit ([] { JUCEApplication::quit(); });
            else
                quit();
        }

        class MainWindow : public juce::DocumentWindow
        {
        public:
            MainWindow (const juce::String& name, bool startupSmoke)
                : DocumentWindow (name,
                                  juce::Desktop::getInstance().getDefaultLookAndFeel()
                                      .findColour (juce::ResizableWindow::backgroundColourId),
                                  DocumentWindow::allButtons)
            {
                setUsingNativeTitleBar (true);
                setContentOwned (new AudioEditorComponent (! startupSmoke), true);
                setResizable (true, true);
                setResizeLimits (720, 420, 10000, 10000);
                centreWithSize (getWidth(), getHeight());
                setVisible (true);
                scaleNotifier = std::make_unique<juce::NativeScaleFactorNotifier> (
                    this, [this] (float)
                    {
                        if (auto* content = getContentComponent())
                        {
                            content->sendLookAndFeelChange();
                            content->repaint();
                        }
                    });
            }

            void closeButtonPressed() override
            {
                JUCEApplication::getInstance()->systemRequestedQuit();
            }

        private:
            std::unique_ptr<juce::NativeScaleFactorNotifier> scaleNotifier;

            JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
        };

    private:
        void openFromCommandLine (const juce::String& commandLine)
        {
            // Every quoted-or-plain token that names an existing file becomes
            // a tab. AudioEditorComponent validates the actual audio format.
            for (const auto& token : juce::StringArray::fromTokens (commandLine, true))
            {
                const auto path = token.unquoted();
                const juce::File f = juce::File::isAbsolutePath (path)
                    ? juce::File (path)
                    : juce::File::getCurrentWorkingDirectory().getChildFile (path);
                if (f.existsAsFile())
                {
                    if (auto* content = dynamic_cast<AudioEditorComponent*> (
                            mainWindow != nullptr ? mainWindow->getContentComponent() : nullptr))
                        content->requestOpen (f);
                }
            }
        }

        DishSoapLookAndFeel lookAndFeel;
        std::unique_ptr<MainWindow> mainWindow;
    };
}

START_JUCE_APPLICATION (dishsoap::DishSoapAudioApplication)
