# Drag and drop into hosted plug-in editors. A plug-in's editor runs its own
# toolkit (each bundled plug-in carries its own copy of JUCE) inside a window
# of Dish Soap's, so the app's in-app drags cannot reach it; only the
# platform's drag and drop can. See src/app/ui/PluginEditorDrops.h.
# Covered by DesktopWindowTests: [plugin-editor-drops] and, on Linux, the
# native X11 cases (DesktopWindowNativeX11Tests).

# 1. An in-app drag hands itself to the system drag where the drag container
#    asks for it: the container component may carry a native function property
#    "dishsoapSystemDragHandOff" (screenX, screenY, description) returning the
#    files to drag there. Containers without it (every plug-in) are unchanged.
set(dishsoap_drag_container "${juce_SOURCE_DIR}/modules/juce_gui_basics/mouse/juce_DragAndDropContainer.cpp")

dishsoap_patch_juce_literal("${dishsoap_drag_container}"
    [=[    void updateLocation (const bool canDoExternalDrag, Point<int> screenPos)
    {
        auto details = sourceDetails;

        setNewScreenPos (screenPos);
]=]
    [=[    void updateLocation (const bool canDoExternalDrag, Point<int> screenPos)
    {
        auto details = sourceDetails;

        setNewScreenPos (screenPos);

        if (canDoExternalDrag && handOffToSystemDragIfRequested (screenPos))
            return;   // Dish Soap: now a system drag; this object has been deleted
]=])

dishsoap_patch_juce_literal("${dishsoap_drag_container}"
    [=[    void checkForExternalDrag (DragAndDropTarget::SourceDetails& details, Point<int> screenPos)
]=]
    [=[    // Dish Soap: places only the platform's drag and drop can reach, such as
    // a plug-in editor running its own toolkit inside the app's window. The
    // container component's "dishsoapSystemDragHandOff" native function
    // (screenX, screenY, description) returns the files to drag there.
    bool handOffToSystemDragIfRequested (Point<int> screenPos)
    {
        auto* container = dynamic_cast<Component*> (&owner);

        if (container == nullptr)
            return false;

        const auto handOff = container->getProperties()["dishsoapSystemDragHandOff"];

        if (! handOff.isMethod())
            return false;

        var arguments[] { screenPos.x, screenPos.y, sourceDetails.description };
        const auto offered = handOff.getNativeFunction() (var::NativeFunctionArgs (var(), arguments, 3));
        StringArray files;

        if (auto* list = offered.getArray())
            for (const auto& file : *list)
                files.add (file.toString());

        if (files.isEmpty() || ! ComponentPeer::getCurrentModifiersRealtime().isAnyMouseButtonDown())
            return false;

        Component::SafePointer<Component> source (sourceDetails.sourceComponent.get());

        MessageManager::callAsync ([files, source]
        {
            if (ComponentPeer::getCurrentModifiersRealtime().isAnyMouseButtonDown())
                DragAndDropContainer::performExternalDragDropOfFiles (files, false, source.getComponent());
        });

        deleteSelf();
        return true;
    }

    void checkForExternalDrag (DragAndDropTarget::SourceDetails& details, Point<int> screenPos)
]=])
unset(dishsoap_drag_container)

# 2. X11 only. JUCE's XDND sender targets the outermost drop-aware window under
#    the pointer. JUCE marks all of its own windows drop-aware, so a drop never
#    reached the plug-in's window inside them. When that outermost window is
#    one of this process's own, look deeper for a drop-aware window that is
#    not (the plug-in's). Windows and macOS already deliver to the innermost
#    registered window or view.
set(dishsoap_x11_drag "${juce_SOURCE_DIR}/modules/juce_gui_basics/native/juce_DragAndDrop_linux.cpp")

dishsoap_patch_juce_literal("${dishsoap_x11_drag}"
    [=[    ::Window externalFindDragTargetWindow (::Window target)
    {
        if (target == None)
            return None;

        if (isWindowDnDAware (target))
            return target;
]=]
    [=[    // Dish Soap: a drop-aware window under the pointer inside one of our
    // own windows that is not ours: an embedded plug-in editor's window.
    ::Window findEmbeddedForeignDropTarget (::Window ownWindow)
    {
        auto window = ownWindow;

        for (int depth = 0; depth < 32; ++depth)
        {
            ::Window child = None, phonyWin;
            int phony;
            unsigned int uphony;

            if (! X11Symbols::getInstance()->xQueryPointer (getDisplay(), window, &phonyWin, &child, &phony, &phony, &phony, &phony, &uphony)
                || child == None)
                break;

            if (getPeerFor (child) == nullptr && isWindowDnDAware (child))
                return child;

            window = child;
        }

        return ownWindow;
    }

    ::Window externalFindDragTargetWindow (::Window target)
    {
        if (target == None)
            return None;

        if (isWindowDnDAware (target))
            return getPeerFor (target) != nullptr ? findEmbeddedForeignDropTarget (target) : target;
]=])
unset(dishsoap_x11_drag)

# 3. X11 only. A system drag grabs the pointer for the window it started in,
#    but X still reports movement and the button release over the app's other
#    windows (a popped-out plug-in window's preset bar, say) to those windows.
#    JUCE looked for the drag in the reporting window only, so a release there
#    never ended the drag and left the pointer grabbed. Route both to the drag
#    in progress, whichever window started it.
set(dishsoap_x11_windows "${juce_SOURCE_DIR}/modules/juce_gui_basics/native/juce_XWindowSystem_linux.cpp")

dishsoap_patch_juce_literal("${dishsoap_x11_windows}"
    [=[static std::unordered_map<LinuxComponentPeer*, X11DragState> dragAndDropStateMap;
]=]
    [=[static std::unordered_map<LinuxComponentPeer*, X11DragState> dragAndDropStateMap;

// Dish Soap: the system drag this app is running, if any. There is at most
// one: it holds the pointer grab.
static X11DragState* findExternalDragInProgress (LinuxComponentPeer* peer)
{
    if (auto found = dragAndDropStateMap.find (peer);
        found != dragAndDropStateMap.end() && found->second.isDragging())
        return &found->second;

    for (auto& entry : dragAndDropStateMap)
        if (entry.second.isDragging())
            return &entry.second;

    return nullptr;
}
]=])

dishsoap_patch_juce_literal("${dishsoap_x11_windows}"
    [=[    auto& dragState = dragAndDropStateMap[peer];

    if (dragState.isDragging())
        dragState.handleExternalDragButtonReleaseEvent();
]=]
    [=[    if (auto* dragState = findExternalDragInProgress (peer))   // Dish Soap: any window's drag
        dragState->handleExternalDragButtonReleaseEvent();
]=])

dishsoap_patch_juce_literal("${dishsoap_x11_windows}"
    [=[    auto& dragState = dragAndDropStateMap[peer];

    if (dragState.isDragging())
        dragState.handleExternalDragMotionNotify();
]=]
    [=[    if (auto* dragState = findExternalDragInProgress (peer))   // Dish Soap: any window's drag
        dragState->handleExternalDragMotionNotify();
]=])
unset(dishsoap_x11_windows)

# 4. X11 only. Before a system drag enters a drop target embedded in another
#    window (a plug-in editor inside a plug-in window), the target is sent a
#    ConfigureNotify with its real geometry. JUCE refreshes an embedded
#    window's screen position only on configure events, pointer entry and
#    button release, and none of those reach it while the drag holds the
#    pointer. So after its window had moved, a JUCE editor (every bundled
#    plug-in, and many third-party ones) placed the drop where its window
#    used to be: Beats loaded the sample on the selected pad, not the one
#    under the pointer. Top-level windows are left alone; the window manager
#    keeps them informed.
set(dishsoap_x11_drag "${juce_SOURCE_DIR}/modules/juce_gui_basics/native/juce_DragAndDrop_linux.cpp")

dishsoap_patch_juce_literal("${dishsoap_x11_drag}"
    [=[    void handleExternalDragMotionNotify()
    {
]=]
    [=[    // Dish Soap: tells an embedded drop target where it really is.
    void sendCurrentGeometryIfEmbedded()
    {
        auto* display = getDisplay();
        auto* x = X11Symbols::getInstance();
        XWindowSystemUtilities::ScopedXLock xLock;

        ::Window root = None, parent = None;
        ::Window* children = nullptr;
        unsigned int numChildren = 0;

        if (! x->xQueryTree (display, targetWindow, &root, &parent, &children, &numChildren))
            return;

        if (children != nullptr)
            x->xFree (children);

        if (parent == None || parent == root)
            return;

        if (const auto wmState = getAtoms().state; wmState != None)
        {
            XWindowSystemUtilities::GetXProperty prop (display, targetWindow, wmState, 0, 1, false, AnyPropertyType);

            if (prop.success && prop.actualType != None)
                return;   // a top-level window inside a window manager's frame
        }

        XWindowAttributes attributes;

        if (! x->xGetWindowAttributes (display, targetWindow, &attributes))
            return;

        XEvent event;
        zerostruct (event);
        event.xconfigure.type              = ConfigureNotify;
        event.xconfigure.display           = display;
        event.xconfigure.event             = targetWindow;
        event.xconfigure.window            = targetWindow;
        event.xconfigure.x                 = attributes.x;
        event.xconfigure.y                 = attributes.y;
        event.xconfigure.width             = attributes.width;
        event.xconfigure.height            = attributes.height;
        event.xconfigure.border_width      = attributes.border_width;
        event.xconfigure.above             = None;
        event.xconfigure.override_redirect = attributes.override_redirect;
        x->xSendEvent (display, targetWindow, False, StructureNotifyMask, &event);
    }

    void handleExternalDragMotionNotify()
    {
]=])

dishsoap_patch_juce_literal("${dishsoap_x11_drag}"
    [=[            targetWindow = newTargetWindow;
            sendExternalDragAndDropEnter();
]=]
    [=[            targetWindow = newTargetWindow;
            sendCurrentGeometryIfEmbedded();   // Dish Soap: see above
            sendExternalDragAndDropEnter();
]=])
unset(dishsoap_x11_drag)
