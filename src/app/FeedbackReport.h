#pragma once

#include <juce_core/juce_core.h>

#if JUCE_LINUX || JUCE_MAC || JUCE_BSD
 #include <sys/utsname.h>
#endif

// Help > Report a bug / Send feedback / Copy system info. Nothing is sent by
// the app: these open the project's GitHub pages in the user's browser, with
// the details below filled into the form for the user to read, edit or remove
// before they submit anything.
//
// The details are what a report needs to be useful and nothing that points
// at a person: no file or project paths, no user, computer or audio-device
// names.
namespace dishsoap::feedback
{
    inline constexpr const char* repositoryUrl = "https://github.com/Dish-Soap-Apps/DishSoapDaw";

    struct SystemInfo
    {
        juce::String appVersion;        // "0.1.0"
        juce::String packageKind;       // "AppImage", "release archive", "built from source"
        juce::String operatingSystem;   // "Ubuntu 24.04.1 LTS (kernel 6.8.0-45-generic)"
        juce::String cpuArchitecture;   // "x86_64"
        juce::String audioBackend;      // "ALSA", "JACK"; empty when no device is open
        double sampleRate = 0.0;
        int bufferSize = 0;
    };

    // The lines that go into a report, plain text.
    inline juce::String describe (const SystemInfo& info)
    {
        juce::StringArray lines;
        lines.add ("Dish Soap " + (info.appVersion.isNotEmpty() ? info.appVersion : juce::String ("(unknown version)"))
                   + (info.packageKind.isNotEmpty() ? " (" + info.packageKind + ")" : juce::String()));
        lines.add ("OS: " + info.operatingSystem
                   + (info.cpuArchitecture.isNotEmpty() ? ", " + info.cpuArchitecture : juce::String()));
        if (info.audioBackend.isEmpty())
            lines.add ("Audio: no device open");
        else
            lines.add ("Audio: " + info.audioBackend
                       + (info.sampleRate > 0.0 ? ", " + juce::String (juce::roundToInt (info.sampleRate)) + " Hz"
                                                : juce::String())
                       + (info.bufferSize > 0 ? ", " + juce::String (info.bufferSize) + " samples"
                                              : juce::String()));
        return lines.joinIntoString ("\n");
    }

    // GitHub's bug-report form with the version and system details filled in.
    // The query names are the field ids in .github/ISSUE_TEMPLATE/bug_report.yml.
    inline juce::URL bugReportUrl (const SystemInfo& info)
    {
        return juce::URL (juce::String (repositoryUrl) + "/issues/new")
            .withParameter ("template", "bug_report.yml")
            .withParameter ("version", info.appVersion)
            .withParameter ("system", describe (info));
    }

    // Ideas, questions and general impressions go to Discussions, so the issue
    // list stays a list of things to fix.
    inline juce::URL feedbackUrl()
    {
        return juce::URL (juce::String (repositoryUrl) + "/discussions");
    }

    // How this copy was installed: the AppImage runtime sets APPIMAGE, and a
    // release archive keeps its licenses folder beside the executable.
    inline juce::String packageKind (const juce::File& executable)
    {
        if (juce::SystemStats::getEnvironmentVariable ("APPIMAGE", {}).isNotEmpty())
            return "AppImage";
        if (executable.getSiblingFile ("licenses").isDirectory())
            return "release archive";
        return "built from source";
    }

    inline juce::String cpuArchitecture()
    {
       #if JUCE_ARM && JUCE_64BIT
        return "arm64";
       #elif JUCE_ARM
        return "arm";
       #elif JUCE_INTEL && JUCE_64BIT
        return "x86_64";
       #elif JUCE_INTEL
        return "x86";
       #else
        return {};
       #endif
    }

    // The distribution's own name for itself (os-release) and the kernel,
    // where the platform has them; JUCE's name otherwise.
    inline juce::String operatingSystemName()
    {
        juce::String name;
       #if JUCE_LINUX || JUCE_BSD
        for (const auto& line : juce::StringArray::fromLines (juce::File ("/etc/os-release").loadFileAsString()))
            if (line.startsWith ("PRETTY_NAME="))
                name = line.fromFirstOccurrenceOf ("=", false, false).trim().unquoted();
       #endif
        if (name.isEmpty())
            name = juce::SystemStats::getOperatingSystemName();
       #if JUCE_LINUX || JUCE_MAC || JUCE_BSD
        utsname system {};
        if (uname (&system) == 0 && system.release[0] != 0)
            name << " (kernel " << system.release << ")";
       #endif
        return name;
    }
}
