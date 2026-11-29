#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace dishsoap
{
    // Plugin preset save/recall (MESSAGE THREAD).
    //
    // A preset file is XML: the plugin's identity (so we never load a state
    // into the wrong plugin) wrapped around its state. For third-party
    // plugins the state is the opaque getStateInformation blob, base64'd;
    // our own bundled plugins (Phase 8) produce readable parameter XML
    // through the same call, so this code covers both.
    //
    // User presets live under ~/Documents/Dish Soap/Presets/<Plugin Name>/.
    // (Factory presets ship read-only with the app — Phase 8, when there's
    // something to ship them for.)
    class PresetManager
    {
    public:
        static juce::File userPresetFolderFor (const juce::String& pluginName)
        {
            return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                       .getChildFile ("Dish Soap").getChildFile ("Presets")
                       .getChildFile (juce::File::createLegalFileName (pluginName));
        }

        // ── Favourites ────────────────────────────────────────────────────────
        // Per plugin, stored as a plain newline-separated list beside that
        // plugin's user presets - no database, and it survives a preset folder
        // being copied to another machine along with the presets it names.
        static juce::File favouritesFileFor (const juce::String& pluginName)
        {
            return userPresetFolderFor (pluginName).getChildFile ("favourites.txt");
        }

        static juce::StringArray listFavourites (const juce::String& pluginName)
        {
            juce::StringArray out;
            out.addLines (favouritesFileFor (pluginName).loadFileAsString());
            out.removeEmptyStrings();
            return out;
        }

        static bool isFavourite (const juce::String& pluginName, const juce::String& presetLabel)
        {
            return listFavourites (pluginName).contains (presetLabel);
        }

        static void toggleFavourite (const juce::String& pluginName, const juce::String& presetLabel)
        {
            auto favs = listFavourites (pluginName);
            if (favs.contains (presetLabel)) favs.removeString (presetLabel);
            else                             favs.add (presetLabel);

            auto file = favouritesFileFor (pluginName);
            file.getParentDirectory().createDirectory();
            file.replaceWithText (favs.joinIntoString ("\n"));
        }

        // Write the plugin's current state as a self-contained, shareable
        // .dishsoappreset file (identity + base64 state) at an explicit path.
        static bool exportPreset (juce::AudioPluginInstance& instance, const juce::File& dest)
        {
            juce::MemoryBlock state;
            instance.getStateInformation (state);

            juce::XmlElement xml ("DishSoapPreset");
            xml.setAttribute ("plugin", instance.getPluginDescription().name);
            xml.setAttribute ("format", instance.getPluginDescription().pluginFormatName);
            xml.setAttribute ("uid", (int) instance.getPluginDescription().uniqueId);
            xml.setAttribute ("state", state.toBase64Encoding());
            return xml.writeTo (dest);
        }

        // ---- Metadata --------------------------------------------------------
        // Category, tags and author, stored as attributes beside the state. A
        // preset file that only knows its own name makes you open twenty of
        // them to find the bright one; three optional words fix that, and they
        // cost nothing when left blank.
        struct PresetMeta
        {
            juce::String category, tags, author;
            bool isEmpty() const { return category.isEmpty() && tags.isEmpty() && author.isEmpty(); }
        };

        static PresetMeta readMeta (const juce::File& file)
        {
            PresetMeta m;
            if (auto xml = juce::XmlDocument::parse (file); xml != nullptr
                && xml->hasTagName ("DishSoapPreset"))
            {
                m.category = xml->getStringAttribute ("category");
                m.tags     = xml->getStringAttribute ("tags");
                m.author   = xml->getStringAttribute ("author");
            }
            return m;
        }

        // Rewrites only the metadata, leaving the state blob alone - editing a
        // preset's tags must never risk its sound.
        static bool writeMeta (const juce::File& file, const PresetMeta& m)
        {
            auto xml = juce::XmlDocument::parse (file);
            if (xml == nullptr || ! xml->hasTagName ("DishSoapPreset"))
                return false;
            xml->setAttribute ("category", m.category);
            xml->setAttribute ("tags", m.tags);
            xml->setAttribute ("author", m.author);
            return xml->writeTo (file);
        }

        // Save into the user preset folder by name (so it shows in the browser).
        static bool savePreset (juce::AudioPluginInstance& instance,
                                const juce::String& presetName,
                                const PresetMeta& meta = {})
        {
            auto folder = userPresetFolderFor (instance.getPluginDescription().name);
            folder.createDirectory();
            auto dest = folder.getChildFile (
                juce::File::createLegalFileName (presetName) + ".dishsoappreset");
            if (! exportPreset (instance, dest))
                return false;
            if (! meta.isEmpty())
                writeMeta (dest, meta);
            return true;
        }

        static juce::Array<juce::File> listPresets (const juce::String& pluginName)
        {
            auto files = userPresetFolderFor (pluginName)
                             .findChildFiles (juce::File::findFiles, false, "*.dishsoappreset");
            files.sort();
            return files;
        }

        static bool loadPreset (juce::AudioPluginInstance& instance, const juce::File& file)
        {
            auto xml = juce::XmlDocument::parse (file);
            if (xml == nullptr || ! xml->hasTagName ("DishSoapPreset"))
                return false;

            // Identity check: never feed one plugin another plugin's state.
            if (xml->getStringAttribute ("plugin")
                    != instance.getPluginDescription().name)
                return false;

            juce::MemoryBlock state;
            if (! state.fromBase64Encoding (xml->getStringAttribute ("state")))
                return false;

            instance.setStateInformation (state.getData(), (int) state.getSize());
            return true;
        }
    };
}
