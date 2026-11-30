# Local threading fix for the pinned JUCE 8.0.13 sources. Uses the
# fail-closed dishsoap_patch_juce_literal() helper from JuceGuiFixes.cmake:
# an upstream change to the patched text stops the configure step for review.

# JUCE creates every Linux thread with an explicit scheduling policy, and
# pthread_create fails outright when the kernel refuses it. A process running
# under SCHED_IDLE may not go back to SCHED_OTHER without privileges, so not
# one JUCE thread started: no timer ever fired and the program froze while
# opening. Desktops put programs there (Pop!_OS's system76-scheduler does it
# to build tools, and everything they start inherits it).
#
# When an ordinary thread is refused its policy, create it with its parent's
# instead. A refused realtime request still fails, because its callers rely
# on that to fall back (PlaybackEngine's render workers, the ALSA patch in
# JuceAudioFixes.cmake).
# Regression test: "Linux threads: ..." in tests/EngineTests.cpp.
dishsoap_patch_juce_literal(
    "${juce_SOURCE_DIR}/modules/juce_core/native/juce_Threads_linux.cpp"
    "    threadId = threadHandle = makeThreadHandle (attr, this, [] (void* userData) -> void*
    {
        auto* myself = static_cast<Thread*> (userData);

        juce_threadEntryPoint (myself);

        return nullptr;
    });

    return threadId != nullptr;"
    "    const auto threadEntryProc = [] (void* userData) -> void*
    {
        auto* myself = static_cast<Thread*> (userData);

        juce_threadEntryPoint (myself);

        return nullptr;
    };

    threadId = threadHandle = makeThreadHandle (attr, this, threadEntryProc);

    // Dish Soap: an ordinary thread whose policy is refused inherits its
    // parent's (see cmake/JuceThreadFixes.cmake).
    if (threadId == nullptr && ! isRealtime())
    {
        PosixThreadAttribute inherited { threadStackSize };
        pthread_attr_setinheritsched (inherited.get(), PTHREAD_INHERIT_SCHED);
        threadId = threadHandle = makeThreadHandle (inherited, this, threadEntryProc);
    }

    return threadId != nullptr;")
