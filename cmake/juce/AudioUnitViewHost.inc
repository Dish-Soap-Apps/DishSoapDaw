    struct AutoResizingNSViewComponent final : public ViewComponentBaseClass,
                                               private AsyncUpdater
    {
       #if JUCE_MAC
        // Keep the AU's layout in its own logical coordinate system. Mounting
        // a constraint-based AU directly in the scaled peer lets its minimum
        // width fight the host's zoom and can grow the entire native window.
        ~AutoResizingNSViewComponent() override { setView (nullptr); }

        void setView (void* nextView)
        {
            cancelPendingUpdate();
            if (frameObserver != nil)
                [[NSNotificationCenter defaultCenter] removeObserver: frameObserver];
            frameObserver = nil;
            pluginView = nil;
            ViewComponentBaseClass::setView (nullptr);
            container = nil;

            if (nextView == nullptr)
                return;

            pluginView = static_cast<NSView*> (nextView);
            [pluginView setFrameOrigin: NSZeroPoint];
            const auto size = [pluginView frame].size;
            container = [[NSView alloc] initWithFrame: NSMakeRect (0, 0, size.width, size.height)];
            [container setAutoresizesSubviews: NO];
            [container setBoundsSize: size];
            [container addSubview: pluginView];
            setSize (roundToInt (size.width), roundToInt (size.height));
            ViewComponentBaseClass::setView (container);
            [container release]; // retained by NSViewComponent
            [pluginView setPostsFrameChangedNotifications: YES];
            frameObserver = [[NSNotificationCenter defaultCenter]
                addObserverForName: NSViewFrameDidChangeNotification object: pluginView queue: nil
                usingBlock: ^(NSNotification*) { triggerAsyncUpdate(); }];
        }

        void resizeToFitView()
        {
            if (pluginView != nil)
            {
                const auto size = [pluginView frame].size;
                setSize (roundToInt (size.width), roundToInt (size.height));
                resized();
            }
        }

        void resized() override
        {
            if (container != nil)
                [container setBoundsSize: NSMakeSize (getWidth(), getHeight())];
        }

        NSView* pluginView = nil;
        NSView* container = nil;
        id frameObserver = nil;
       #endif

        void childBoundsChanged (Component*) override  { triggerAsyncUpdate(); }
        void handleAsyncUpdate() override              { resizeToFitView(); }
    };
