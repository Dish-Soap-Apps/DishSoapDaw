#include <juce_gui_extra/juce_gui_extra.h>
#include "MainComponent.h"
#include "ui/theme/DishSoapLookAndFeel.h"

namespace dishsoap
{
    // The JUCEApplication is the program: it owns the top-level window and the
    // app-wide LookAndFeel. START_JUCE_APPLICATION (bottom) wires it to main().
    class DishSoapApplication : public juce::JUCEApplication
    {
    public:
        DishSoapApplication() = default;

        const juce::String getApplicationName() override    { return "Dish Soap"; }
        const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
        bool moreThanOneInstanceAllowed() override          { return true; }

        void initialise (const juce::String& commandLine) override
        {
            const bool startupSmoke = juce::JUCEApplicationBase::getCommandLineParameterArray()
                                          .contains ("--startup-smoke")
                                      || juce::StringArray::fromTokens (commandLine, true)
                                             .contains ("--startup-smoke");
            juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
            mainWindow = std::make_unique<MainWindow> ("Dish Soap", startupSmoke);

            // CI/package startup smoke: reaching this point proves the complete
            // MainWindow/MainComponent constructor returned and the message
            // loop can service a timer. A startup block therefore times out at
            // the caller instead of becoming a false-positive process launch.
            if (startupSmoke)
                juce::Timer::callAfterDelay (1500, [] { JUCEApplication::quit(); });
        }

        void shutdown() override
        {
            mainWindow = nullptr;
            juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        }

        // Quit guard: with unsaved changes, offer Save / Don't Save / Cancel
        // instead of silently dropping work (window close routes here too).
        void systemRequestedQuit() override
        {
            auto* content = mainWindow != nullptr
                ? dynamic_cast<MainComponent*> (mainWindow->getContentComponent())
                : nullptr;
            if (content != nullptr && content->hasUnsavedChanges())
                content->confirmQuit ([] { JUCEApplication::quit(); });
            else
                quit();
        }

        // Native menu bar (macOS): the same four menus the in-toolbar Menu
        // button shows, built by the same TransportBar code. On Windows and
        // Linux the toolbar button remains the only menu - a menu bar strip
        // inside the window would just cost vertical space there.
        class NativeMenus : public juce::MenuBarModel
        {
        public:
            explicit NativeMenus (MainComponent& c) : content (c) {}

            juce::StringArray getMenuBarNames() override
            {
                return TransportBar::menuNames();
            }

            juce::PopupMenu getMenuForIndex (int index, const juce::String&) override
            {
                return content.getTransportBar().buildMenu (index);
            }

            void menuItemSelected (int itemId, int) override
            {
                content.getTransportBar().handleMenuResult (itemId);
            }

        private:
            MainComponent& content;
        };

        // A resizable document window whose content is the MainComponent.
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
                setContentOwned (new MainComponent (startupSmoke), true);
               #if JUCE_MAC
                if (auto* c = dynamic_cast<MainComponent*> (getContentComponent()))
                {
                    nativeMenus = std::make_unique<NativeMenus> (*c);
                    juce::MenuBarModel::setMacMainMenu (nativeMenus.get());
                }
               #endif
                setResizable (true, true);
                setResizeLimits (theme::metrics::windowMinWidth, theme::metrics::windowMinHeight, 10000, 10000);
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

            // Popped-out plug-in windows stay above this window on screen;
            // keep JUCE's own window order agreeing with that.
            void broughtToFront() override
            {
                DocumentWindow::broughtToFront();
                if (auto* c = dynamic_cast<MainComponent*> (getContentComponent()))
                    c->keepPluginWindowsAboveMainWindow();
            }

            ~MainWindow() override
            {
               #if JUCE_MAC
                // Detach before the model dies - the OS keeps the pointer.
                juce::MenuBarModel::setMacMainMenu (nullptr);
               #endif
            }

        private:
            std::unique_ptr<NativeMenus> nativeMenus;
            std::unique_ptr<juce::NativeScaleFactorNotifier> scaleNotifier;

            JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
        };

    private:
        DishSoapLookAndFeel lookAndFeel;
        std::unique_ptr<MainWindow> mainWindow;
    };
}

START_JUCE_APPLICATION (dishsoap::DishSoapApplication)
