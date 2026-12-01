#pragma once

#include "../model/ProjectModel.h"

#include <vector>

namespace dishsoap
{
    // One track a stem export renders.
    struct StemChoice
    {
        int trackIndex = -1;
        juce::ValueTree track;
        bool bus = false;             // a bus or return, tapped where it sums
        bool onlyIfAudible = false;   // no clips: kept only if it turns out to play
    };

    // Some instruments play without any clip: a Beats pattern, a drone that is
    // always on, a plug-in with its own sequencer. Nothing in the project says
    // which do, so any MIDI track with an instrument that is switched on may.
    inline bool mayPlayWithoutClips (const juce::ValueTree& track)
    {
        if (track[ids::kind].toString() != "midi")
            return false;
        const auto instrument = ProjectModel::getInstrument (track);
        return instrument.isValid() && (bool) instrument.getProperty (ids::enabled, true);
    }

    // The tracks to render, for stemGroup 0 = tracks, 1 = buses and returns,
    // 2 = both. Tracks without clips come last, so the {index} numbers of the
    // others do not depend on which of those turn out to be silent.
    inline std::vector<StemChoice> chooseStems (const juce::ValueTree& tracks, int stemGroup)
    {
        std::vector<StemChoice> chosen, withoutClips;
        const bool includeTracks = stemGroup != 1, includeBuses = stemGroup != 0;
        for (int index = 0; index < tracks.getNumChildren(); ++index)
        {
            const auto track = tracks.getChild (index);
            const auto kind = track[ids::kind].toString();
            const bool hasClips = track.getChildWithName (ids::Clips).getNumChildren() > 0;
            if (includeBuses && (kind == "bus" || kind == "return"))
                chosen.push_back ({ index, track, true, false });
            else if (includeTracks && hasClips && (kind == "audio" || kind == "midi"))
                chosen.push_back ({ index, track, false, false });
            else if (includeTracks && mayPlayWithoutClips (track))
                withoutClips.push_back ({ index, track, false, true });
        }
        chosen.insert (chosen.end(), withoutClips.begin(), withoutClips.end());
        return chosen;
    }
}
