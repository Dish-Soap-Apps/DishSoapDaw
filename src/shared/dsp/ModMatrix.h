#pragma once

#include <array>
#include <algorithm>

namespace dishsoap::dsp
{
    enum class ModSource : int
    {
        off = 0,
        lfo1,
        lfo2,
        filterEnvelope,
        ampEnvelope,
        velocity,
        modWheel,
        pressure,
        timbre
    };

    enum class ModDestination : int
    {
        pitch = 0,
        cutoff,
        resonance,
        timbre,
        level,
        position   // appended: sampler grain/source position; old choice indices stay stable
    };

    struct ModSlot
    {
        ModSource source = ModSource::off;
        ModDestination destination = ModDestination::pitch;
        float amount = 0.0f; // bipolar -1..1
    };

    struct ModulationFrame
    {
        float pitchSemitones = 0.0f; // +/- 12 semitones per full route
        float cutoffOctaves = 0.0f;  // +/- 4 octaves per full route
        float resonance = 0.0f;      // additive +/- 1
        float timbre = 0.0f;         // additive +/- 0.5 (mix or position)
        float level = 0.0f;          // additive gain multiplier around unity
        float position = 0.0f;       // additive normalized source-position offset (+/- 0.5)
    };

    inline float modulationSourceValue (ModSource source, float lfo1, float lfo2,
                                        float filterEnvelope, float ampEnvelope,
                                        float velocity, float modWheel = 0.0f,
                                        float pressure = 0.0f, float timbre = 0.0f) noexcept
    {
        switch (source)
        {
            case ModSource::lfo1:           return std::clamp (lfo1, -1.0f, 1.0f);
            case ModSource::lfo2:           return std::clamp (lfo2, -1.0f, 1.0f);
            case ModSource::filterEnvelope: return std::clamp (filterEnvelope, 0.0f, 1.0f);
            case ModSource::ampEnvelope:    return std::clamp (ampEnvelope, 0.0f, 1.0f);
            case ModSource::velocity:       return std::clamp (velocity, 0.0f, 1.0f);
            case ModSource::modWheel:       return std::clamp (modWheel, 0.0f, 1.0f);
            case ModSource::pressure:       return std::clamp (pressure, 0.0f, 1.0f);
            case ModSource::timbre:         return std::clamp (timbre, 0.0f, 1.0f);
            case ModSource::off:            return 0.0f;
        }
        return 0.0f;
    }

    inline ModulationFrame evaluateModMatrix (const std::array<ModSlot, 4>& slots,
                                              float lfo1, float lfo2,
                                              float filterEnvelope, float ampEnvelope,
                                              float velocity, float modWheel = 0.0f,
                                              float pressure = 0.0f, float timbre = 0.0f) noexcept
    {
        ModulationFrame result;
        for (const auto& slot : slots)
        {
            const float value = modulationSourceValue (slot.source, lfo1, lfo2,
                filterEnvelope, ampEnvelope, velocity, modWheel, pressure, timbre)
                * std::clamp (slot.amount, -1.0f, 1.0f);
            switch (slot.destination)
            {
                case ModDestination::pitch:     result.pitchSemitones += value * 12.0f; break;
                case ModDestination::cutoff:    result.cutoffOctaves += value * 4.0f; break;
                case ModDestination::resonance: result.resonance += value; break;
                case ModDestination::timbre:    result.timbre += value * 0.5f; break;
                case ModDestination::level:     result.level += value; break;
                case ModDestination::position:  result.position += value * 0.5f; break;
            }
        }
        return result;
    }

    inline int activeModRoutes (const std::array<ModSlot, 4>& slots) noexcept
    {
        return (int) std::count_if (slots.begin(), slots.end(), [] (const ModSlot& slot)
        {
            return slot.source != ModSource::off && slot.amount != 0.0f;
        });
    }
}
