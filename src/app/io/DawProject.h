#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <vector>
#include "../model/ProjectModel.h"

namespace dishsoap::dawproject
{
    // Open DAWproject 1.0 interchange format (.dawproject = ZIP containing
    // metadata.xml, project.xml, and embedded audio/ media files).
    // Supports tracks (audio, MIDI, bus, return, VCA, Master), clips (audio +
    // MIDI with offsets, fades, loops, mutes), tempo/time-signature maps,
    // markers, mixer levels/pan/mute/solo/routing/sends, and track automation.

    struct ExportResult
    {
        bool ok = false;
        juce::String error;
        int tracksExported = 0;
        int audioClipsExported = 0;
        int midiClipsExported = 0;
        int audioFilesEmbedded = 0;
    };

    struct ImportResult
    {
        bool ok = false;
        juce::String error;
        int tracksImported = 0;
        int audioClipsImported = 0;
        int midiClipsImported = 0;
        int audioFilesExtracted = 0;
    };

    namespace detail
    {
        inline juce::String sanitizeZipFileName (const juce::String& name)
        {
            juce::String clean;
            for (auto ch : name)
            {
                if (juce::CharacterFunctions::isLetterOrDigit (ch)
                    || ch == '.' || ch == '_' || ch == '-')
                    clean << ch;
                else
                    clean << '_';
            }
            if (clean.isEmpty() || clean == "." || clean == "..")
                clean = "audio.wav";
            return clean;
        }

        // Strict path-traversal guard for ZIP entries and <File path="..."> refs.
        inline bool isSafeRelativeZipPath (const juce::String& rawPath)
        {
            const auto norm = rawPath.trim().replaceCharacter ('\\', '/');
            if (norm.isEmpty() || norm.startsWithChar ('/') || norm.containsChar (':'))
                return false;
            juce::StringArray parts;
            parts.addTokens (norm, "/", {});
            for (const auto& part : parts)
                if (part.isEmpty() || part == "." || part == "..")
                    return false;
            return ! parts.isEmpty();
        }

        inline juce::String argbToHexRgb (juce::uint32 argb)
        {
            const unsigned int rgb = (unsigned int) (argb & 0x00FFFFFFu);
            return "#" + juce::String::toHexString ((int) rgb).paddedLeft ('0', 6).toUpperCase();
        }

        inline bool parseHexRgb (const juce::String& hex, juce::uint32& argbOut)
        {
            auto s = hex.trim();
            if (s.startsWithChar ('#')) s = s.substring (1);
            if (s.length() == 6)
            {
                argbOut = 0xFF000000u | (juce::uint32) s.getHexValue32();
                return true;
            }
            if (s.length() == 8)
            {
                argbOut = (juce::uint32) s.getHexValue32();
                return true;
            }
            return false;
        }

        inline float parseGainDb (const juce::XmlElement& el, float fallbackDb = 0.0f)
        {
            if (! el.hasAttribute ("value"))
                return fallbackDb;
            const double v = el.getDoubleAttribute ("value", 1.0);
            const auto unit = el.getStringAttribute ("unit").toLowerCase();
            if (unit == "decibel" || unit == "db")
                return juce::jlimit (-60.0f, 6.0f, (float) v);
            if (v <= 1.0e-6)
                return -60.0f;
            return juce::jlimit (-60.0f, 6.0f, juce::Decibels::gainToDecibels ((float) v, -60.0f));
        }

        inline float parsePan (const juce::XmlElement& el, float fallbackPan = 0.0f)
        {
            if (! el.hasAttribute ("value"))
                return fallbackPan;
            const double v = el.getDoubleAttribute ("value", 0.5);
            const double minAttr = el.getDoubleAttribute ("min", 0.0);
            if (minAttr < 0.0)
                return juce::jlimit (-1.0f, 1.0f, (float) v);
            return juce::jlimit (-1.0f, 1.0f, (float) (v * 2.0 - 1.0));
        }

        inline double toBeats (double t, const juce::String& unit,
                               const music::TempoMap& tempo)
        {
            if (unit.equalsIgnoreCase ("seconds"))
                return tempo.toQuarters (juce::jmax (0.0, t));
            return juce::jmax (0.0, t);
        }

        inline double spanToBeats (double startBeat, double span,
                                   const juce::String& unit,
                                   const music::TempoMap& tempo)
        {
            if (unit.equalsIgnoreCase ("seconds"))
            {
                const double s0 = tempo.toSeconds (startBeat);
                return juce::jmax (0.0, tempo.toQuarters (s0 + juce::jmax (0.0, span)) - startBeat);
            }
            return juce::jmax (0.0, span);
        }

        inline double spanToSeconds (double startBeat, double span,
                                     const juce::String& unit,
                                     const music::TempoMap& tempo)
        {
            if (unit.equalsIgnoreCase ("beats"))
                return juce::jmax (0.0, tempo.secondsBetween (startBeat, startBeat + juce::jmax (0.0, span)));
            return juce::jmax (0.0, span);
        }

        inline int findZipEntryIndex (const juce::ZipFile& zip, const juce::String& wantedPath)
        {
            const auto normWanted = wantedPath.trim().replaceCharacter ('\\', '/');
            int idx = zip.getIndexOfFileName (normWanted, true);
            if (idx >= 0) return idx;
            for (int i = 0; i < zip.getNumEntries(); ++i)
            {
                if (const auto* entry = zip.getEntry (i))
                    if (entry->filename.replaceCharacter ('\\', '/').equalsIgnoreCase (normWanted))
                        return i;
            }
            return -1;
        }
    }

    // ── Export Dish Soap ProjectModel -> .dawproject ZIP archive ──────────────
    inline ExportResult exportDawProject (const ProjectModel& model,
                                          const juce::File& targetFile,
                                          const juce::String& appVersion = "0.1.1")
    {
        ExportResult result;
        if (targetFile == juce::File())
        {
            result.error = "No target file specified.";
            return result;
        }

        juce::AudioFormatManager formatManager;
        formatManager.registerBasicFormats();

        // 1) metadata.xml
        auto metaXml = std::make_unique<juce::XmlElement> ("MetaData");
        const auto md = model.getProjectMetadata();
        const auto title = md.title.isNotEmpty()
            ? md.title
            : (model.state[ids::name].toString().isNotEmpty()
                   ? model.state[ids::name].toString()
                   : targetFile.getFileNameWithoutExtension());
        if (auto* el = metaXml->createNewChildElement ("Title"))
            el->addTextElement (title);
        if (md.artist.isNotEmpty())
            if (auto* el = metaXml->createNewChildElement ("Artist"))
                el->addTextElement (md.artist);
        if (auto* el = metaXml->createNewChildElement ("Comment"))
            el->addTextElement ("Exported from Dish Soap DAW");

        // 2) project.xml
        auto projectXml = std::make_unique<juce::XmlElement> ("Project");
        projectXml->setAttribute ("version", "1.0");

        if (auto* appEl = projectXml->createNewChildElement ("Application"))
        {
            appEl->setAttribute ("name", "Dish Soap DAW");
            appEl->setAttribute ("version", appVersion);
        }

        const auto tempoMap = model.tempoMap();
        const auto sigMap   = model.timeSignatureMap();
        const auto initSig  = sigMap.atQuarter (0.0);

        if (auto* transportEl = projectXml->createNewChildElement ("Transport"))
        {
            if (auto* tempoEl = transportEl->createNewChildElement ("Tempo"))
            {
                tempoEl->setAttribute ("id", "id_tempo");
                tempoEl->setAttribute ("unit", "bpm");
                tempoEl->setAttribute ("value", tempoMap.bpmAtQuarter (0.0));
            }
            if (auto* sigEl = transportEl->createNewChildElement ("TimeSignature"))
            {
                sigEl->setAttribute ("id", "id_timesig");
                sigEl->setAttribute ("numerator", initSig.num);
                sigEl->setAttribute ("denominator", initSig.den);
            }
        }

        // Map Dish Soap track IDs -> DAWproject XML track/channel/param IDs.
        struct TrackXmlIds
        {
            juce::String trackId;
            juce::String channelId;
            juce::String volParamId;
            juce::String panParamId;
            juce::String muteParamId;
        };
        std::map<juce::String, TrackXmlIds> trackIds;
        int nextTrackNum = 1;
        for (const auto track : model.tracks())
        {
            const auto kind = track[ids::kind].toString();
            if (kind == "folder")
                continue;
            const auto dsId = track[ids::id].toString();
            const auto tag = juce::String (nextTrackNum++);
            trackIds[dsId] = {
                "t_" + tag, "ch_" + tag,
                "p_" + tag + "_vol", "p_" + tag + "_pan", "p_" + tag + "_mute"
            };
        }

        // Deduplicated audio files to embed inside audio/ in the ZIP.
        struct EmbeddedAudio
        {
            juce::File file;
            juce::String zipPath;
            int channels = 2;
            int sampleRate = 44100;
            double durationSeconds = 0.0;
        };
        std::map<juce::String, EmbeddedAudio> embeddedAudioBySourceId;
        std::set<juce::String> usedZipPaths;
        int nextAudioFileNum = 1;

        auto ensureAudioFile = [&] (const juce::ValueTree& source) -> const EmbeddedAudio*
        {
            const auto srcId = source[ids::id].toString();
            if (auto it = embeddedAudioBySourceId.find (srcId); it != embeddedAudioBySourceId.end())
                return &it->second;

            const juce::File f (source[ids::file].toString());
            EmbeddedAudio info;
            info.file = f;
            if (f.existsAsFile())
            {
                const auto baseName = detail::sanitizeZipFileName (f.getFileName());
                auto candidate = "audio/" + juce::String (nextAudioFileNum++).paddedLeft ('0', 2)
                               + "_" + baseName;
                while (usedZipPaths.count (candidate) > 0)
                    candidate = "audio/" + juce::String (nextAudioFileNum++).paddedLeft ('0', 2)
                              + "_" + baseName;
                usedZipPaths.insert (candidate);
                info.zipPath = candidate;

                if (auto r = std::unique_ptr<juce::AudioFormatReader> (formatManager.createReaderFor (f)))
                {
                    info.channels = juce::jmax (1, (int) r->numChannels);
                    info.sampleRate = juce::jmax (1, (int) std::llround (r->sampleRate));
                    info.durationSeconds = r->sampleRate > 0.0
                        ? (double) r->lengthInSamples / r->sampleRate : 0.0;
                }
            }
            auto [it, _] = embeddedAudioBySourceId.emplace (srcId, std::move (info));
            return &it->second;
        };

        // ── <Structure> ───────────────────────────────────────────────────────
        auto* structureEl = projectXml->createNewChildElement ("Structure");

        // Master track.
        {
            auto* masterTrackEl = structureEl->createNewChildElement ("Track");
            masterTrackEl->setAttribute ("id", "t_master");
            masterTrackEl->setAttribute ("name", "Master");
            masterTrackEl->setAttribute ("contentType", "audio");
            masterTrackEl->setAttribute ("loaded", "true");
            auto* chEl = masterTrackEl->createNewChildElement ("Channel");
            chEl->setAttribute ("id", "ch_master");
            chEl->setAttribute ("role", "master");
            chEl->setAttribute ("audioChannels", 2);
            auto* volEl = chEl->createNewChildElement ("Volume");
            volEl->setAttribute ("id", "p_master_vol");
            volEl->setAttribute ("unit", "linear");
            volEl->setAttribute ("value", (double) juce::Decibels::decibelsToGain (model.getMasterGainDb()));
            auto* panEl = chEl->createNewChildElement ("Pan");
            panEl->setAttribute ("id", "p_master_pan");
            panEl->setAttribute ("unit", "normalized");
            panEl->setAttribute ("value", 0.5);
            auto* muteEl = chEl->createNewChildElement ("Mute");
            muteEl->setAttribute ("id", "p_master_mute");
            muteEl->setAttribute ("value", "false");
        }

        int nextSendNum = 1;
        for (const auto track : model.tracks())
        {
            const auto kind = track[ids::kind].toString();
            if (kind == "folder")
                continue;
            const auto dsId = track[ids::id].toString();
            const auto& xid = trackIds[dsId];

            auto* trackEl = structureEl->createNewChildElement ("Track");
            trackEl->setAttribute ("id", xid.trackId);
            trackEl->setAttribute ("name", track[ids::name].toString());
            trackEl->setAttribute ("contentType", kind == "midi" ? "notes" : "audio");
            trackEl->setAttribute ("loaded", "true");
            if (track.hasProperty (ids::colour))
                trackEl->setAttribute ("color", detail::argbToHexRgb (
                    (juce::uint32) (int) track[ids::colour]));

            auto* chEl = trackEl->createNewChildElement ("Channel");
            chEl->setAttribute ("id", xid.channelId);
            const auto role = kind == "bus"    ? "submix"
                            : kind == "return" ? "effect"
                            : kind == "vca"    ? "vca"
                                               : "regular";
            chEl->setAttribute ("role", role);
            chEl->setAttribute ("audioChannels", 2);
            if (kind != "vca")
            {
                const auto outId = ProjectModel::getTrackOutput (track);
                const auto outIt = trackIds.find (outId);
                chEl->setAttribute ("destination",
                    outIt != trackIds.end() ? outIt->second.channelId : juce::String ("ch_master"));
            }
            chEl->setAttribute ("solo", ProjectModel::getTrackSolo (track) ? "true" : "false");

            auto* volEl = chEl->createNewChildElement ("Volume");
            volEl->setAttribute ("id", xid.volParamId);
            volEl->setAttribute ("unit", "linear");
            volEl->setAttribute ("value", (double) juce::Decibels::decibelsToGain (
                ProjectModel::getTrackGainDb (track)));

            auto* panEl = chEl->createNewChildElement ("Pan");
            panEl->setAttribute ("id", xid.panParamId);
            panEl->setAttribute ("unit", "normalized");
            panEl->setAttribute ("value",
                juce::jlimit (0.0, 1.0, ((double) ProjectModel::getTrackPan (track) + 1.0) * 0.5));

            auto* muteEl = chEl->createNewChildElement ("Mute");
            muteEl->setAttribute ("id", xid.muteParamId);
            muteEl->setAttribute ("value", ProjectModel::getTrackMute (track) ? "true" : "false");

            const auto sendsNode = ProjectModel::getSends (track);
            if (sendsNode.isValid() && sendsNode.getNumChildren() > 0)
            {
                juce::XmlElement* sendsEl = nullptr;
                for (const auto send : sendsNode)
                {
                    const auto destIt = trackIds.find (send[ids::dest].toString());
                    if (destIt == trackIds.end())
                        continue;
                    if (sendsEl == nullptr)
                        sendsEl = chEl->createNewChildElement ("Sends");
                    auto* sendEl = sendsEl->createNewChildElement ("Send");
                    const auto sid = juce::String (nextSendNum++);
                    sendEl->setAttribute ("id", "s_" + sid);
                    sendEl->setAttribute ("destination", destIt->second.channelId);
                    sendEl->setAttribute ("type",
                        send[ids::prePost].toString() == "pre" ? "pre" : "post");
                    auto* sv = sendEl->createNewChildElement ("Volume");
                    sv->setAttribute ("id", "p_s" + sid + "_vol");
                    sv->setAttribute ("unit", "linear");
                    sv->setAttribute ("value", (double) juce::Decibels::decibelsToGain (
                        (float) send.getProperty (ids::level, -6.0f)));
                    auto* se = sendEl->createNewChildElement ("Enable");
                    se->setAttribute ("id", "p_s" + sid + "_en");
                    se->setAttribute ("value", (bool) send.getProperty (ids::on, true) ? "true" : "false");
                }
            }

            ++result.tracksExported;
        }

        // ── <Arrangement> ─────────────────────────────────────────────────────
        auto* arrangementEl = projectXml->createNewChildElement ("Arrangement");
        arrangementEl->setAttribute ("id", "arr_1");

        if (auto* tsAutoEl = arrangementEl->createNewChildElement ("TimeSignatureAutomation"))
        {
            tsAutoEl->setAttribute ("target", "id_timesig");
            for (const auto& pt : sigMap.points)
            {
                auto* ptEl = tsAutoEl->createNewChildElement ("TimeSignaturePoint");
                ptEl->setAttribute ("time", pt.quarter);
                ptEl->setAttribute ("numerator", pt.signature.num);
                ptEl->setAttribute ("denominator", pt.signature.den);
            }
        }

        if (auto* tempoAutoEl = arrangementEl->createNewChildElement ("TempoAutomation"))
        {
            tempoAutoEl->setAttribute ("target", "id_tempo");
            for (const auto& pt : tempoMap.points)
            {
                auto* ptEl = tempoAutoEl->createNewChildElement ("RealPoint");
                ptEl->setAttribute ("time", pt.quarter);
                ptEl->setAttribute ("value", pt.bpm);
                ptEl->setAttribute ("interpolation", pt.linearToNext ? "linear" : "hold");
            }
        }

        const auto markersNode = model.state.getChildWithName (ids::Markers);
        if (markersNode.isValid() && markersNode.getNumChildren() > 0)
        {
            auto* markersEl = arrangementEl->createNewChildElement ("Markers");
            for (const auto mk : markersNode)
            {
                auto* mkEl = markersEl->createNewChildElement ("Marker");
                mkEl->setAttribute ("time", (double) mk.getProperty (ids::time, 0.0));
                mkEl->setAttribute ("name", mk[ids::name].toString());
            }
        }

        auto* rootLanesEl = arrangementEl->createNewChildElement ("Lanes");
        rootLanesEl->setAttribute ("timeUnit", "beats");

        for (const auto track : model.tracks())
        {
            const auto kind = track[ids::kind].toString();
            if (kind == "folder")
                continue;
            const auto dsId = track[ids::id].toString();
            const auto& xid = trackIds[dsId];

            auto* trackLanesEl = rootLanesEl->createNewChildElement ("Lanes");
            trackLanesEl->setAttribute ("track", xid.trackId);

            const auto clipsNode = track.getChildWithName (ids::Clips);
            if (clipsNode.isValid() && clipsNode.getNumChildren() > 0)
            {
                auto* clipsEl = trackLanesEl->createNewChildElement ("Clips");
                for (const auto clip : clipsNode)
                {
                    const auto source = model.getSourceById (clip[ids::contentRef].toString());
                    if (! source.isValid())
                        continue;

                    const double startQ = (double) clip.getProperty (ids::start, 0.0);
                    const double lenQ   = (double) clip.getProperty (ids::length, 0.0);
                    if (lenQ <= 0.0)
                        continue;

                    auto* clipEl = clipsEl->createNewChildElement ("Clip");
                    clipEl->setAttribute ("time", startQ);
                    clipEl->setAttribute ("duration", lenQ);
                    if (const auto clipName = clip[ids::name].toString(); clipName.isNotEmpty())
                        clipEl->setAttribute ("name", clipName);
                    if (ProjectModel::getClipMuted (clip))
                        clipEl->setAttribute ("enable", "false");

                    const double fadeInSec  = model.clipFadeInSeconds (clip);
                    const double fadeOutSec = model.clipFadeOutSeconds (clip);
                    if (fadeInSec > 0.0)
                        clipEl->setAttribute ("fadeInTime",
                            detail::spanToBeats (startQ, fadeInSec, "seconds", tempoMap));
                    if (fadeOutSec > 0.0)
                        clipEl->setAttribute ("fadeOutTime",
                            detail::spanToBeats (startQ + lenQ, fadeOutSec, "seconds", tempoMap));

                    const auto srcType = source[ids::type].toString();
                    if (srcType == "midi")
                    {
                        clipEl->setAttribute ("contentTimeUnit", "beats");
                        const double offsetQ = (double) clip.getProperty (ids::contentOffset, 0.0);
                        if (offsetQ > 0.0)
                            clipEl->setAttribute ("playStart", offsetQ);
                        const double loopQ = (double) clip.getProperty (ids::loopLength, 0.0);
                        if (loopQ > 0.0)
                        {
                            clipEl->setAttribute ("loopStart", 0.0);
                            clipEl->setAttribute ("loopEnd", loopQ);
                        }

                        auto* notesEl = clipEl->createNewChildElement ("Notes");
                        for (const auto n : ProjectModel::getNotes (source))
                        {
                            auto* nEl = notesEl->createNewChildElement ("Note");
                            nEl->setAttribute ("time", (double) n.getProperty (ids::start, 0.0));
                            nEl->setAttribute ("duration", juce::jmax (0.01, (double) n.getProperty (ids::length, 0.25)));
                            nEl->setAttribute ("key", juce::jlimit (0, 127, (int) n.getProperty (ids::note, 60)));
                            nEl->setAttribute ("vel", juce::jlimit (0.0, 1.0, (double) n.getProperty (ids::velocity, 0.8)));
                            nEl->setAttribute ("channel", ProjectModel::getNoteChannel (n) - 1);
                        }
                        ++result.midiClipsExported;
                    }
                    else if (srcType == "audio")
                    {
                        clipEl->setAttribute ("contentTimeUnit", "seconds");
                        const double offsetSec = model.clipOffsetSeconds (clip);
                        if (offsetSec > 0.0)
                            clipEl->setAttribute ("playStart", offsetSec);
                        const double loopSec = model.clipLoopLengthSeconds (clip);
                        if (loopSec > 0.0)
                        {
                            clipEl->setAttribute ("loopStart", 0.0);
                            clipEl->setAttribute ("loopEnd", loopSec);
                        }

                        const auto* embedded = ensureAudioFile (source);
                        auto* audioEl = clipEl->createNewChildElement ("Audio");
                        audioEl->setAttribute ("channels", embedded->channels);
                        audioEl->setAttribute ("sampleRate", embedded->sampleRate);
                        const double durSec = embedded->durationSeconds > 0.0
                            ? embedded->durationSeconds
                            : offsetSec + model.clipLengthSeconds (clip);
                        audioEl->setAttribute ("duration", durSec);
                        auto* fileEl = audioEl->createNewChildElement ("File");
                        if (embedded->zipPath.isNotEmpty())
                        {
                            fileEl->setAttribute ("path", embedded->zipPath);
                            fileEl->setAttribute ("external", "false");
                        }
                        else
                        {
                            fileEl->setAttribute ("path", source[ids::file].toString());
                            fileEl->setAttribute ("external", "true");
                        }
                        ++result.audioClipsExported;
                    }
                }
            }

            // Export Volume, Pan, and Mute automation lanes.
            if (auto lane = ProjectModel::getLane (track, ids::gainDb);
                lane.isValid() && lane.getNumChildren() > 0)
            {
                auto* ptsEl = trackLanesEl->createNewChildElement ("Points");
                ptsEl->setAttribute ("target", xid.volParamId);
                ptsEl->setAttribute ("unit", "linear");
                for (const auto pt : lane)
                {
                    auto* pEl = ptsEl->createNewChildElement ("RealPoint");
                    pEl->setAttribute ("time", (double) pt.getProperty (ids::time, 0.0));
                    pEl->setAttribute ("value", (double) juce::Decibels::decibelsToGain (
                        (float) pt.getProperty (ids::value, 0.0f)));
                    pEl->setAttribute ("interpolation", "linear");
                }
            }
            if (auto lane = ProjectModel::getLane (track, ids::pan);
                lane.isValid() && lane.getNumChildren() > 0)
            {
                auto* ptsEl = trackLanesEl->createNewChildElement ("Points");
                ptsEl->setAttribute ("target", xid.panParamId);
                ptsEl->setAttribute ("unit", "normalized");
                for (const auto pt : lane)
                {
                    auto* pEl = ptsEl->createNewChildElement ("RealPoint");
                    pEl->setAttribute ("time", (double) pt.getProperty (ids::time, 0.0));
                    pEl->setAttribute ("value",
                        juce::jlimit (0.0, 1.0, ((double) pt.getProperty (ids::value, 0.0) + 1.0) * 0.5));
                    pEl->setAttribute ("interpolation", "linear");
                }
            }
            if (auto lane = ProjectModel::getLane (track, ids::mute);
                lane.isValid() && lane.getNumChildren() > 0)
            {
                auto* ptsEl = trackLanesEl->createNewChildElement ("Points");
                ptsEl->setAttribute ("target", xid.muteParamId);
                for (const auto pt : lane)
                {
                    auto* pEl = ptsEl->createNewChildElement ("BoolPoint");
                    pEl->setAttribute ("time", (double) pt.getProperty (ids::time, 0.0));
                    pEl->setAttribute ("value", (float) pt.getProperty (ids::value, 0.0f) >= 0.5f ? "true" : "false");
                }
            }
        }

        // 3) Assemble ZIP atomically via TemporaryFile.
        juce::XmlElement::TextFormat xmlFmt;
        xmlFmt.customEncoding = "UTF-8";
        const auto metaText = metaXml->toString (xmlFmt);
        const auto projText = projectXml->toString (xmlFmt);

        juce::ZipFile::Builder builder;
        const auto now = juce::Time::getCurrentTime();
        builder.addEntry (std::make_unique<juce::MemoryInputStream> (metaText.toRawUTF8(), metaText.getNumBytesAsUTF8(), true),
                          5, "metadata.xml", now);
        builder.addEntry (std::make_unique<juce::MemoryInputStream> (projText.toRawUTF8(), projText.getNumBytesAsUTF8(), true),
                          5, "project.xml", now);

        for (const auto& [srcId, info] : embeddedAudioBySourceId)
        {
            if (info.zipPath.isNotEmpty() && info.file.existsAsFile())
            {
                const auto ext = info.file.getFileExtension().toLowerCase();
                const int level = (ext == ".flac" || ext == ".mp3" || ext == ".ogg" || ext == ".m4a") ? 0 : 1;
                builder.addFile (info.file, level, info.zipPath);
                ++result.audioFilesEmbedded;
            }
        }

        targetFile.getParentDirectory().createDirectory();
        juce::TemporaryFile tmp (targetFile);
        {
            juce::FileOutputStream out (tmp.getFile());
            if (! out.openedOk())
            {
                result.error = "Could not open output file for writing.";
                return result;
            }
            if (! builder.writeToStream (out, nullptr))
            {
                result.error = "Failed to write DAWproject ZIP archive.";
                return result;
            }
            out.flush();
        }
        if (! tmp.overwriteTargetFileWithTemporary())
        {
            result.error = "Could not finalize DAWproject file.";
            return result;
        }

        result.ok = true;
        return result;
    }

    // ── Import .dawproject ZIP archive -> Dish Soap ProjectModel ──────────────
    inline ImportResult importDawProject (ProjectModel& targetModel,
                                          const juce::File& dawProjectFile,
                                          const juce::File& mediaExtractDir)
    {
        ImportResult result;
        if (! dawProjectFile.existsAsFile())
        {
            result.error = "DAWproject file does not exist.";
            return result;
        }

        juce::ZipFile zip (dawProjectFile);
        if (zip.getNumEntries() <= 0)
        {
            result.error = "Not a valid DAWproject ZIP archive.";
            return result;
        }

        const int projIdx = detail::findZipEntryIndex (zip, "project.xml");
        if (projIdx < 0)
        {
            result.error = "Archive is missing project.xml.";
            return result;
        }

        std::unique_ptr<juce::XmlElement> projectXml;
        if (auto stream = std::unique_ptr<juce::InputStream> (zip.createStreamForEntry (projIdx)))
            projectXml = juce::XmlDocument::parse (stream->readEntireStreamAsString());
        if (projectXml == nullptr || ! projectXml->hasTagName ("Project"))
        {
            result.error = "Invalid or corrupted project.xml.";
            return result;
        }

        ProjectModel imported;
        // Start with a fresh metadata block.
        ProjectMetadata metadata;
        metadata.title = dawProjectFile.getFileNameWithoutExtension();
        if (const int metaIdx = detail::findZipEntryIndex (zip, "metadata.xml"); metaIdx >= 0)
        {
            if (auto stream = std::unique_ptr<juce::InputStream> (zip.createStreamForEntry (metaIdx)))
            {
                if (auto metaXml = juce::XmlDocument::parse (stream->readEntireStreamAsString()))
                {
                    if (const auto* t = metaXml->getChildByName ("Title"))
                        if (t->getAllSubText().trim().isNotEmpty())
                            metadata.title = t->getAllSubText().trim();
                    if (const auto* a = metaXml->getChildByName ("Artist"))
                        metadata.artist = a->getAllSubText().trim();
                }
            }
        }
        imported.setProjectMetadata (metadata);
        imported.state.setProperty (ids::name, metadata.title, nullptr);

        // 1) Transport initial tempo & time signature.
        double initialBpm = 120.0;
        int initialNum = 4, initialDen = 4;
        if (const auto* transportEl = projectXml->getChildByName ("Transport"))
        {
            if (const auto* tempoEl = transportEl->getChildByName ("Tempo"))
                initialBpm = juce::jlimit (20.0, 300.0, tempoEl->getDoubleAttribute ("value", 120.0));
            if (const auto* sigEl = transportEl->getChildByName ("TimeSignature"))
            {
                initialNum = juce::jlimit (1, 16, sigEl->getIntAttribute ("numerator", 4));
                initialDen = sigEl->getIntAttribute ("denominator", 4);
                if (initialDen != 2 && initialDen != 4 && initialDen != 8 && initialDen != 16)
                    initialDen = 4;
            }
        }
        imported.setBpm (initialBpm);
        imported.setTimeSig (initialNum, initialDen);

        // 2) Arrangement TempoAutomation, TimeSignatureAutomation, and Markers.
        if (const auto* arrEl = projectXml->getChildByName ("Arrangement"))
        {
            if (const auto* tempoAuto = arrEl->getChildByName ("TempoAutomation"))
            {
                for (const auto* pt : tempoAuto->getChildIterator())
                {
                    if (! pt->hasTagName ("RealPoint")) continue;
                    const double q = juce::jmax (0.0, pt->getDoubleAttribute ("time", 0.0));
                    const double bpm = juce::jlimit (20.0, 300.0, pt->getDoubleAttribute ("value", initialBpm));
                    const bool linear = pt->getStringAttribute ("interpolation", "hold").equalsIgnoreCase ("linear");
                    if (q <= 1.0e-6)
                    {
                        imported.setBpm (bpm);
                        if (auto first = imported.tempoPoints().getChild (0); first.isValid())
                        {
                            imported.setTempoPoint (first, 0.0, bpm);
                            imported.setTempoPointRampToNext (first, linear);
                        }
                    }
                    else
                    {
                        imported.addTempoPoint (q, bpm, linear);
                    }
                }
            }
            if (const auto* sigAuto = arrEl->getChildByName ("TimeSignatureAutomation"))
            {
                for (const auto* pt : sigAuto->getChildIterator())
                {
                    if (! pt->hasTagName ("TimeSignaturePoint")) continue;
                    const double q = juce::jmax (0.0, pt->getDoubleAttribute ("time", 0.0));
                    const int num = juce::jlimit (1, 16, pt->getIntAttribute ("numerator", initialNum));
                    int den = pt->getIntAttribute ("denominator", initialDen);
                    if (den != 2 && den != 4 && den != 8 && den != 16) den = 4;
                    if (q <= 1.0e-6)
                        imported.setTimeSig (num, den);
                    else
                        imported.addTimeSignaturePoint (q, num, den);
                }
            }
            if (const auto* markersEl = arrEl->getChildByName ("Markers"))
            {
                const auto tm = imported.tempoMap();
                for (const auto* mk : markersEl->getChildIterator())
                {
                    if (! mk->hasTagName ("Marker")) continue;
                    const double q = juce::jmax (0.0, mk->getDoubleAttribute ("time", 0.0));
                    imported.addMarker (tm.toSeconds (q), mk->getStringAttribute ("name", "Marker"));
                }
            }
        }

        const auto tempoMap = imported.tempoMap();

        // 3) Structure: parse tracks, channels, and parameter IDs.
        struct ParamBinding
        {
            juce::ValueTree track;
            juce::String paramName;   // "gainDb" | "pan" | "mute"
            juce::String unit;        // "linear" | "decibel" | "normalized"
            double minVal = 0.0;
        };
        struct PendingRouting
        {
            juce::ValueTree track;
            juce::String destChannelId;
            struct PendingSend
            {
                juce::String destChannelId;
                float levelDb = -6.0f;
                bool preFader = false;
                bool on = true;
            };
            std::vector<PendingSend> sends;
        };

        std::map<juce::String, juce::ValueTree> trackByXmlId;
        std::map<juce::String, juce::ValueTree> trackByChannelId;
        std::map<juce::String, ParamBinding> paramByXmlId;
        std::vector<PendingRouting> pendingRoutings;
        juce::String masterChannelId;
        bool removedDefaultTrack = false;

        auto ensureDefaultTrackRemoved = [&] ()
        {
            if (! removedDefaultTrack && imported.tracks().getNumChildren() == 1)
            {
                imported.tracks().removeChild (0, nullptr);
                removedDefaultTrack = true;
            }
        };

        std::function<void (const juce::XmlElement&, const juce::String&)> parseTrackElement =
            [&] (const juce::XmlElement& trackEl, const juce::String& parentFolderId)
        {
            const auto xmlId = trackEl.getStringAttribute ("id");
            const auto name  = trackEl.getStringAttribute ("name", "Track");
            const auto contentType = trackEl.getStringAttribute ("contentType").toLowerCase();
            const auto* chEl = trackEl.getChildByName ("Channel");
            const auto role  = chEl != nullptr ? chEl->getStringAttribute ("role").toLowerCase() : juce::String();

            if (role == "master")
            {
                if (chEl != nullptr)
                {
                    masterChannelId = chEl->getStringAttribute ("id");
                    if (const auto* volEl = chEl->getChildByName ("Volume"))
                        imported.setMasterGainDb (detail::parseGainDb (*volEl, 0.0f));
                }
                return;
            }

            // Nested folder / track group (<Track contentType="tracks"> containing child <Track>s).
            bool hasChildTracks = false;
            for (const auto* child : trackEl.getChildIterator())
                if (child->hasTagName ("Track")) { hasChildTracks = true; break; }

            if (hasChildTracks || contentType == "tracks")
            {
                ensureDefaultTrackRemoved();
                auto folder = imported.addFolderTrack (name);
                if (parentFolderId.isNotEmpty())
                    imported.setTrackFolder (folder, parentFolderId);
                const auto fid = folder[ids::id].toString();
                for (const auto* child : trackEl.getChildIterator())
                    if (child->hasTagName ("Track"))
                        parseTrackElement (*child, fid);
                return;
            }

            ensureDefaultTrackRemoved();
            juce::ValueTree dsTrack;
            if (role == "submix")
                dsTrack = imported.addBusTrack (name);
            else if (role == "effect")
                dsTrack = imported.addReturnTrack (name);
            else if (role == "vca")
                dsTrack = imported.addVcaTrack (name);
            else if (contentType.contains ("notes") && ! contentType.contains ("audio"))
                dsTrack = imported.addMidiTrack (name);
            else
                dsTrack = imported.addAudioTrack (name);

            if (parentFolderId.isNotEmpty())
                imported.setTrackFolder (dsTrack, parentFolderId);

            juce::uint32 argb = 0;
            if (detail::parseHexRgb (trackEl.getStringAttribute ("color"), argb))
                imported.setTrackColour (dsTrack, argb);

            if (xmlId.isNotEmpty())
                trackByXmlId[xmlId] = dsTrack;

            if (chEl != nullptr)
            {
                const auto chId = chEl->getStringAttribute ("id");
                if (chId.isNotEmpty())
                    trackByChannelId[chId] = dsTrack;

                if (chEl->getBoolAttribute ("solo", false))
                    imported.setTrackSolo (dsTrack, true);

                if (const auto* volEl = chEl->getChildByName ("Volume"))
                {
                    imported.setTrackGainDb (dsTrack, detail::parseGainDb (*volEl, 0.0f));
                    if (const auto pid = volEl->getStringAttribute ("id"); pid.isNotEmpty())
                        paramByXmlId[pid] = { dsTrack, ids::gainDb.toString(),
                                              volEl->getStringAttribute ("unit", "linear"),
                                              volEl->getDoubleAttribute ("min", 0.0) };
                }
                if (const auto* panEl = chEl->getChildByName ("Pan"))
                {
                    imported.setTrackPan (dsTrack, detail::parsePan (*panEl, 0.0f));
                    if (const auto pid = panEl->getStringAttribute ("id"); pid.isNotEmpty())
                        paramByXmlId[pid] = { dsTrack, ids::pan.toString(),
                                              panEl->getStringAttribute ("unit", "normalized"),
                                              panEl->getDoubleAttribute ("min", 0.0) };
                }
                if (const auto* muteEl = chEl->getChildByName ("Mute"))
                {
                    imported.setTrackMute (dsTrack, muteEl->getBoolAttribute ("value", false));
                    if (const auto pid = muteEl->getStringAttribute ("id"); pid.isNotEmpty())
                        paramByXmlId[pid] = { dsTrack, ids::mute.toString(), "bool", 0.0 };
                }

                PendingRouting pr;
                pr.track = dsTrack;
                pr.destChannelId = chEl->getStringAttribute ("destination");
                if (const auto* sendsEl = chEl->getChildByName ("Sends"))
                {
                    for (const auto* sendEl : sendsEl->getChildIterator())
                    {
                        if (! sendEl->hasTagName ("Send")) continue;
                        PendingRouting::PendingSend ps;
                        ps.destChannelId = sendEl->getStringAttribute ("destination");
                        ps.preFader = sendEl->getStringAttribute ("type").equalsIgnoreCase ("pre");
                        if (const auto* sv = sendEl->getChildByName ("Volume"))
                            ps.levelDb = detail::parseGainDb (*sv, -6.0f);
                        if (const auto* se = sendEl->getChildByName ("Enable"))
                            ps.on = se->getBoolAttribute ("value", true);
                        if (ps.destChannelId.isNotEmpty())
                            pr.sends.push_back (ps);
                    }
                }
                pendingRoutings.push_back (std::move (pr));
            }
            ++result.tracksImported;
        };

        if (const auto* structureEl = projectXml->getChildByName ("Structure"))
            for (const auto* child : structureEl->getChildIterator())
                if (child->hasTagName ("Track"))
                    parseTrackElement (*child, {});

        // Resolve bus outputs & sends now that all channels exist.
        for (const auto& pr : pendingRoutings)
        {
            if (pr.destChannelId.isNotEmpty() && pr.destChannelId != masterChannelId)
            {
                if (auto it = trackByChannelId.find (pr.destChannelId); it != trackByChannelId.end())
                    imported.setTrackOutput (pr.track, it->second[ids::id].toString());
            }
            for (const auto& ps : pr.sends)
            {
                if (auto it = trackByChannelId.find (ps.destChannelId); it != trackByChannelId.end())
                {
                    auto sendNode = imported.addSend (pr.track, it->second[ids::id].toString());
                    if (sendNode.isValid())
                    {
                        imported.setSendLevelDb (sendNode, ps.levelDb);
                        imported.setSendPreFader (sendNode, ps.preFader);
                        imported.setSendOn (sendNode, ps.on);
                    }
                }
            }
        }

        // Safe audio extractor (deduplicated per ZIP path).
        std::map<juce::String, juce::File> extractedFiles;
        auto extractZipAudio = [&] (const juce::String& relPath) -> juce::File
        {
            const auto norm = relPath.trim().replaceCharacter ('\\', '/');
            if (! detail::isSafeRelativeZipPath (norm))
                return {};
            if (auto it = extractedFiles.find (norm); it != extractedFiles.end())
                return it->second;

            const int entryIdx = detail::findZipEntryIndex (zip, norm);
            if (entryIdx < 0)
                return {};

            mediaExtractDir.createDirectory();
            const juce::File dest = mediaExtractDir.getChildFile (norm);
            if (! dest.isAChildOf (mediaExtractDir))
                return {};
            dest.getParentDirectory().createDirectory();

            std::unique_ptr<juce::InputStream> in (zip.createStreamForEntry (entryIdx));
            if (in == nullptr)
                return {};

            juce::TemporaryFile tmp (dest);
            {
                juce::FileOutputStream out (tmp.getFile());
                if (! out.openedOk())
                    return {};
                out.writeFromInputStream (*in, -1);
                out.flush();
            }
            if (! tmp.overwriteTargetFileWithTemporary())
                return {};

            extractedFiles[norm] = dest;
            ++result.audioFilesExtracted;
            return dest;
        };

        // Helper to locate nested <Audio> (direct, under <Warps>, or under <Clips>/<Clip>).
        std::function<const juce::XmlElement* (const juce::XmlElement&)> findAudioElement =
            [&] (const juce::XmlElement& el) -> const juce::XmlElement*
        {
            if (el.hasTagName ("Audio")) return &el;
            for (const auto* child : el.getChildIterator())
                if (child->hasTagName ("Audio") || child->hasTagName ("Warps")
                    || child->hasTagName ("Clips") || child->hasTagName ("Clip")
                    || child->hasTagName ("Lanes"))
                    if (const auto* found = findAudioElement (*child))
                        return found;
            return nullptr;
        };

        std::function<const juce::XmlElement* (const juce::XmlElement&)> findNotesElement =
            [&] (const juce::XmlElement& el) -> const juce::XmlElement*
        {
            if (el.hasTagName ("Notes")) return &el;
            for (const auto* child : el.getChildIterator())
                if (child->hasTagName ("Notes") || child->hasTagName ("Lanes")
                    || child->hasTagName ("Clips") || child->hasTagName ("Clip"))
                    if (const auto* found = findNotesElement (*child))
                        return found;
            return nullptr;
        };

        // 4) Arrangement Lanes: clips + track automation.
        std::function<void (const juce::XmlElement&, juce::ValueTree, const juce::String&)> parseLanes =
            [&] (const juce::XmlElement& lanesEl, juce::ValueTree currentTrack,
                 const juce::String& inheritedUnit)
        {
            const auto unit = lanesEl.getStringAttribute ("timeUnit", inheritedUnit);
            if (const auto trAttr = lanesEl.getStringAttribute ("track"); trAttr.isNotEmpty())
                if (auto it = trackByXmlId.find (trAttr); it != trackByXmlId.end())
                    currentTrack = it->second;

            for (const auto* child : lanesEl.getChildIterator())
            {
                if (child->hasTagName ("Lanes"))
                {
                    parseLanes (*child, currentTrack, unit);
                }
                else if (child->hasTagName ("Clips") && currentTrack.isValid())
                {
                    const auto clipsUnit = child->getStringAttribute ("timeUnit", unit);
                    for (const auto* clipEl : child->getChildIterator())
                    {
                        if (! clipEl->hasTagName ("Clip")) continue;
                        const double startQ = detail::toBeats (
                            clipEl->getDoubleAttribute ("time", 0.0), clipsUnit, tempoMap);
                        const double durQ = detail::spanToBeats (
                            startQ, clipEl->getDoubleAttribute ("duration", 0.0), clipsUnit, tempoMap);
                        if (durQ <= 1.0e-6)
                            continue;
                        const double startSec = tempoMap.toSeconds (startQ);
                        const double lenSec   = tempoMap.secondsBetween (startQ, startQ + durQ);
                        const auto clipName   = clipEl->getStringAttribute ("name",
                                                    currentTrack[ids::name].toString());
                        const auto contentUnit = clipEl->getStringAttribute ("contentTimeUnit", clipsUnit);
                        const double playStart = clipEl->getDoubleAttribute ("playStart", 0.0);
                        const bool clipMuted   = ! clipEl->getBoolAttribute ("enable", true);
                        const double fadeInSec = detail::spanToSeconds (
                            startQ, clipEl->getDoubleAttribute ("fadeInTime", 0.0), clipsUnit, tempoMap);
                        const double fadeOutSec = detail::spanToSeconds (
                            startQ + durQ, clipEl->getDoubleAttribute ("fadeOutTime", 0.0), clipsUnit, tempoMap);

                        if (const auto* notesEl = findNotesElement (*clipEl))
                        {
                            // Upgrade track kind to MIDI if it was tagged "audio notes" / regular.
                            if (currentTrack[ids::kind].toString() != "midi")
                                currentTrack.setProperty (ids::kind, "midi", nullptr);

                            const auto srcId = imported.addMidiSource();
                            auto src = imported.getSourceById (srcId);
                            for (const auto* nEl : notesEl->getChildIterator())
                            {
                                if (! nEl->hasTagName ("Note")) continue;
                                const double nStartQ = detail::toBeats (
                                    nEl->getDoubleAttribute ("time", 0.0), contentUnit, tempoMap);
                                const double nDurQ = juce::jmax (0.01, detail::spanToBeats (
                                    nStartQ, nEl->getDoubleAttribute ("duration", 0.25),
                                    contentUnit, tempoMap));
                                const int key = juce::jlimit (0, 127, nEl->getIntAttribute ("key", 60));
                                double vel = nEl->getDoubleAttribute ("vel", 0.8);
                                if (vel > 1.0) vel /= 127.0;
                                const int ch0 = juce::jlimit (0, 15, nEl->getIntAttribute ("channel", 0));
                                auto noteNode = imported.addNoteBeats (
                                    src, key, nStartQ, nDurQ, (float) juce::jlimit (0.01, 1.0, vel));
                                if (noteNode.isValid() && ch0 > 0)
                                    imported.setNoteChannel (noteNode, ch0 + 1);
                            }

                            auto newClip = imported.addClip (currentTrack, srcId, startSec, lenSec, clipName);
                            if (newClip.isValid())
                            {
                                const double offsetQ = detail::toBeats (playStart, contentUnit, tempoMap);
                                if (offsetQ > 0.0)
                                    newClip.setProperty (ids::contentOffset, offsetQ, nullptr);
                                if (clipEl->hasAttribute ("loopEnd"))
                                {
                                    const double ls = clipEl->getDoubleAttribute ("loopStart", 0.0);
                                    const double le = clipEl->getDoubleAttribute ("loopEnd", 0.0);
                                    const double lq = detail::spanToBeats (startQ, le - ls, contentUnit, tempoMap);
                                    if (lq > 1.0e-4)
                                        newClip.setProperty (ids::loopLength, lq, nullptr);
                                }
                                if (clipMuted)
                                    imported.setClipMuted (newClip, true);
                                ++result.midiClipsImported;
                            }
                        }
                        else if (const auto* audioEl = findAudioElement (*clipEl))
                        {
                            const auto* fileEl = audioEl->getChildByName ("File");
                            if (fileEl == nullptr) continue;
                            const auto relPath = fileEl->getStringAttribute ("path");
                            const bool isExternal = fileEl->getBoolAttribute ("external", false);
                            juce::File audioFile;
                            if (! isExternal)
                                audioFile = extractZipAudio (relPath);
                            else if (juce::File::isAbsolutePath (relPath))
                                audioFile = juce::File (relPath);
                            else
                                audioFile = dawProjectFile.getParentDirectory().getChildFile (relPath);

                            if (audioFile == juce::File())
                                continue;

                            const auto srcId = imported.addAudioSource (audioFile);
                            auto newClip = imported.addClip (currentTrack, srcId, startSec, lenSec, clipName);
                            if (newClip.isValid())
                            {
                                const double offsetSec = detail::spanToSeconds (
                                    startQ, playStart, contentUnit, tempoMap);
                                if (offsetSec > 0.0)
                                    imported.slipClipContent (newClip, offsetSec);
                                if (fadeInSec > 0.0 || fadeOutSec > 0.0)
                                    imported.setClipFades (newClip, fadeInSec, fadeOutSec, false);
                                if (clipEl->hasAttribute ("loopEnd"))
                                {
                                    const double ls = clipEl->getDoubleAttribute ("loopStart", 0.0);
                                    const double le = clipEl->getDoubleAttribute ("loopEnd", 0.0);
                                    const double lSec = detail::spanToSeconds (startQ, le - ls, contentUnit, tempoMap);
                                    if (lSec > 1.0e-4)
                                        imported.setClipLoopLengthSeconds (newClip, lSec);
                                }
                                if (clipMuted)
                                    imported.setClipMuted (newClip, true);
                                ++result.audioClipsImported;
                            }
                        }
                    }
                }
                else if (child->hasTagName ("Points"))
                {
                    const auto targetId = child->getStringAttribute ("target");
                    auto it = paramByXmlId.find (targetId);
                    if (it == paramByXmlId.end() || ! it->second.track.isValid())
                        continue;
                    const auto& binding = it->second;
                    const auto ptsUnit = child->getStringAttribute ("unit", binding.unit);
                    auto lane = imported.getOrCreateLane (binding.track, binding.paramName);
                    for (const auto* pt : child->getChildIterator())
                    {
                        if (! pt->hasTagName ("RealPoint") && ! pt->hasTagName ("BoolPoint"))
                            continue;
                        const double q = detail::toBeats (
                            pt->getDoubleAttribute ("time", 0.0), unit, tempoMap);
                        const double sec = tempoMap.toSeconds (q);
                        float val = 0.0f;
                        if (binding.paramName == ids::mute.toString())
                        {
                            val = pt->getBoolAttribute ("value", false) ? 1.0f : 0.0f;
                        }
                        else if (binding.paramName == ids::gainDb.toString())
                        {
                            const double raw = pt->getDoubleAttribute ("value", 1.0);
                            if (ptsUnit.equalsIgnoreCase ("decibel") || ptsUnit.equalsIgnoreCase ("db"))
                                val = juce::jlimit (-60.0f, 6.0f, (float) raw);
                            else
                                val = raw <= 1.0e-6 ? -60.0f
                                    : juce::jlimit (-60.0f, 6.0f, juce::Decibels::gainToDecibels ((float) raw, -60.0f));
                        }
                        else if (binding.paramName == ids::pan.toString())
                        {
                            const double raw = pt->getDoubleAttribute ("value", 0.5);
                            val = binding.minVal < 0.0
                                ? juce::jlimit (-1.0f, 1.0f, (float) raw)
                                : juce::jlimit (-1.0f, 1.0f, (float) (raw * 2.0 - 1.0));
                        }
                        imported.addAutomationPoint (lane, sec, val);
                    }
                }
            }
        };

        if (const auto* arrEl = projectXml->getChildByName ("Arrangement"))
            if (const auto* rootLanes = arrEl->getChildByName ("Lanes"))
                parseLanes (*rootLanes, {}, rootLanes->getStringAttribute ("timeUnit", "beats"));

        // Commit atomically into targetModel (keeps all ValueTree listeners alive).
        targetModel.state.copyPropertiesAndChildrenFrom (imported.state, nullptr);
        targetModel.undo.clearUndoHistory();
        result.ok = true;
        return result;
    }
}
