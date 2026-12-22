#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <vector>

namespace dishsoap
{
    namespace audio_startup
    {
        struct StartupAudioResult
        {
            bool opened = false;
            bool usedSavedState = false;
            bool outputOnlyFallback = false;
            bool discardedEmptySavedState = false;
            juce::String lastError;
        };

        // True only when a persisted DEVICESETUP XML names at least one real
        // input or output device. An empty DEVICESETUP saved after a failed
        // boot makes JUCE skip default selection and leave audio dead forever.
        inline bool hasUsableSavedAudioDevice (const juce::XmlElement* xml)
        {
            if (xml == nullptr || ! xml->hasTagName ("DEVICESETUP"))
                return false;
            return xml->getStringAttribute ("audioDeviceName").trim().isNotEmpty()
                || xml->getStringAttribute ("audioOutputDeviceName").trim().isNotEmpty()
                || xml->getStringAttribute ("audioInputDeviceName").trim().isNotEmpty();
        }

        inline bool shouldPersistAudioDeviceState (const juce::AudioDeviceManager& dm)
        {
            return dm.getCurrentAudioDevice() != nullptr;
        }

        // Skip ALSA virtual/filter/dummy PCM endpoints when hunting for a
        // working fallback output device.
        inline bool isLowPriorityAlsaVirtualOutput (const juce::String& name)
        {
            const auto trimmed = name.trim();
            if (trimmed.isEmpty())
                return true;

            static const char* const exactVirtualIds[] = {
                "null", "lavrate", "samplerate", "speexrate",
                "speex", "upmix", "vdownmix", "oss"
            };
            for (const char* id : exactVirtualIds)
                if (trimmed.equalsIgnoreCase (id))
                    return true;

            static const char* const virtualPhrases[] = {
                "Discard all samples",
                "Rate Converter Plugin",
                "Plugin using Speex",
                "Plugin for channel",
                "Open Sound System",
                "USB Stream Output"
            };
            for (const char* phrase : virtualPhrases)
                if (trimmed.containsIgnoreCase (phrase))
                    return true;

            return false;
        }

        inline StartupAudioResult openStartupAudioDevice (juce::AudioDeviceManager& dm,
                                                          const juce::XmlElement* savedState)
        {
            StartupAudioResult result;
            const bool savedUsable = hasUsableSavedAudioDevice (savedState);
            result.discardedEmptySavedState = (savedState != nullptr && ! savedUsable);

            auto tryExplicitSetup = [&] (const juce::String& typeName,
                                         const juce::String& outName,
                                         const juce::String& inName,
                                         int numIn,
                                         int numOut) -> bool
            {
                juce::XmlElement probeXml ("DEVICESETUP");
                if (typeName.isNotEmpty())
                    probeXml.setAttribute ("deviceType", typeName);
                probeXml.setAttribute ("audioOutputDeviceName", outName);
                probeXml.setAttribute ("audioInputDeviceName", numIn > 0 ? inName : juce::String());

                // Passing explicit device names in a DEVICESETUP XML bypasses
                // AudioDeviceManager::insertDefaultDeviceNames() (avoiding the
                // slow ALSA hint-pair crawl) and updates createStateXml() when
                // the device opens.
                const auto error = dm.initialise (numIn, numOut, &probeXml, false);
                if (error.isNotEmpty())
                    result.lastError = error;
                return dm.getCurrentAudioDevice() != nullptr;
            };

            // Attempt 1: valid saved state.
            if (savedUsable)
            {
                const auto error = dm.initialise (2, 16, savedState, false);
                if (error.isNotEmpty())
                    result.lastError = error;
                if (dm.getCurrentAudioDevice() != nullptr)
                {
                    result.opened = true;
                    result.usedSavedState = true;
                    return result;
                }

                const auto savedType = savedState->getStringAttribute ("deviceType").trim();
                const auto savedUnified = savedState->getStringAttribute ("audioDeviceName").trim();
                const auto savedOut = savedUnified.isNotEmpty()
                    ? savedUnified
                    : savedState->getStringAttribute ("audioOutputDeviceName").trim();
                const auto savedIn = savedUnified.isNotEmpty()
                    ? savedUnified
                    : savedState->getStringAttribute ("audioInputDeviceName").trim();

                if (savedOut.isNotEmpty() && savedIn.isNotEmpty()
                    && tryExplicitSetup (savedType, savedOut, {}, 0, 2))
                {
                    result.opened = true;
                    result.usedSavedState = true;
                    result.outputOnlyFallback = true;
                    return result;
                }
            }

            // Ensure device types are scanned once.
            const auto& types = dm.getAvailableDeviceTypes();
            const auto currentTypeName = dm.getCurrentAudioDeviceType();

            std::vector<int> orderedTypeIndices;
            orderedTypeIndices.reserve ((size_t) types.size());
            for (int i = 0; i < types.size(); ++i)
                if (currentTypeName.isNotEmpty() && types.getUnchecked (i)->getTypeName() == currentTypeName)
                    orderedTypeIndices.push_back (i);
            for (int i = 0; i < types.size(); ++i)
                if (currentTypeName.isEmpty() || types.getUnchecked (i)->getTypeName() != currentTypeName)
                    orderedTypeIndices.push_back (i);

            // Attempt 2: explicit default device on available device types.
            std::vector<juce::String> triedDefaultOutputs ((size_t) types.size());
            for (const int idx : orderedTypeIndices)
            {
                auto* type = types.getUnchecked (idx);
                const auto typeName = type->getTypeName();
                const auto outNames = type->getDeviceNames (false);
                if (outNames.isEmpty())
                    continue;

                const int defOutIdx = juce::jlimit (0, outNames.size() - 1, type->getDefaultDeviceIndex (false));
                const auto defaultOut = outNames[defOutIdx];
                triedDefaultOutputs[(size_t) idx] = defaultOut;

                const auto inNames = type->getDeviceNames (true);
                const auto defaultIn = inNames.isEmpty()
                    ? juce::String()
                    : inNames[juce::jlimit (0, inNames.size() - 1, type->getDefaultDeviceIndex (true))];

                if (defaultIn.isNotEmpty())
                {
                    if (tryExplicitSetup (typeName, defaultOut, defaultIn, 2, 16))
                    {
                        result.opened = true;
                        return result;
                    }
                    if (tryExplicitSetup (typeName, defaultOut, defaultIn, 2, 2))
                    {
                        result.opened = true;
                        return result;
                    }
                }

                if (tryExplicitSetup (typeName, defaultOut, {}, 0, 2))
                {
                    result.opened = true;
                    result.outputOnlyFallback = defaultIn.isNotEmpty();
                    return result;
                }
            }

            // Attempt 3: other non-virtual output devices (0 in, 2 out).
            for (const int idx : orderedTypeIndices)
            {
                auto* type = types.getUnchecked (idx);
                const auto typeName = type->getTypeName();
                const auto outNames = type->getDeviceNames (false);
                for (const auto& name : outNames)
                {
                    if (name == triedDefaultOutputs[(size_t) idx]
                        || isLowPriorityAlsaVirtualOutput (name))
                        continue;

                    if (tryExplicitSetup (typeName, name, {}, 0, 2))
                    {
                        result.opened = true;
                        result.outputOnlyFallback = true;
                        return result;
                    }
                }
            }

            // Attempt 4: final JUCE default fallback.
            const auto fallbackError = dm.initialiseWithDefaultDevices (0, 2);
            if (fallbackError.isNotEmpty())
                result.lastError = fallbackError;
            if (dm.getCurrentAudioDevice() != nullptr)
            {
                result.opened = true;
                result.outputOnlyFallback = true;
                return result;
            }

            return result;
        }
    }
}
