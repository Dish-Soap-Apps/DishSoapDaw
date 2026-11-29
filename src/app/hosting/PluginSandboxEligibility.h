#pragma once

namespace dishsoap::plugin_sandbox
{
    enum class Role { audioEffect, instrument, midiEffect, unsupported };

    // Deliberately bounded rollout policy. Keeping this separate from the
    // controller lifecycle makes every exclusion explicit and testable.
    struct Eligibility
    {
        bool enabled = false;
        Role role = Role::unsupported;
        bool hasSidechain = false;
        bool hasAuxiliaryOutputs = false;
        int inputBusCount = 0;
        int outputBusCount = 0;
        int inputChannelCount = 0;
        int outputChannelCount = 0;
        int mainInputChannelCount = 0;
        int mainOutputChannelCount = 0;
    };

    constexpr bool isEligible (const Eligibility& candidate) noexcept
    {
        const bool stereoMainOutput = candidate.outputBusCount >= 1
            && candidate.mainOutputChannelCount == 2;
        const bool validEffectOutputs = candidate.hasAuxiliaryOutputs
            ? candidate.outputBusCount >= 2
                && candidate.outputChannelCount > 2
                && candidate.outputChannelCount <= 32
            : candidate.outputChannelCount == 2;
        const bool ordinaryStereo = ! candidate.hasSidechain
            && candidate.inputBusCount >= 1
            && candidate.mainInputChannelCount == 2
            && candidate.inputChannelCount == 2;
        const bool stereoWithKey = candidate.hasSidechain
            && candidate.inputBusCount >= 2
            && candidate.mainInputChannelCount == 2
            && (candidate.inputChannelCount == 3 || candidate.inputChannelCount == 4);

        const bool effect = candidate.role == Role::audioEffect
            && stereoMainOutput
            && validEffectOutputs
            && (ordinaryStereo || stereoWithKey);
        const bool instrument = candidate.role == Role::instrument
            && ! candidate.hasSidechain
            && candidate.inputChannelCount == 0
            && candidate.outputBusCount >= 1
            && candidate.mainOutputChannelCount == 2
            && candidate.outputChannelCount >= 2
            && candidate.outputChannelCount <= 32;
        const bool midiEffect = candidate.role == Role::midiEffect
            && ! candidate.hasSidechain
            && ! candidate.hasAuxiliaryOutputs
            && candidate.inputChannelCount == 0
            && candidate.outputChannelCount == 0;

        return candidate.enabled && (effect || instrument || midiEffect);
    }
}
