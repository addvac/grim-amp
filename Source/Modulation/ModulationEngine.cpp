#include "Modulation/ModulationEngine.h"

namespace grim::ModulationEngine
{
void beginBlock (EngineSnapshot& snapshot, const TransportInfo& transport) noexcept
{
    for (auto& m : snapshot.modulators)
        m.module->beginBlock (transport);
}

void voiceStarted (EngineSnapshot& snapshot, int voiceIndex) noexcept
{
    for (auto& m : snapshot.modulators)
        m.module->startVoice (voiceIndex);
}

namespace
{
    void fillSourceRow (const EngineSnapshot& snapshot, const VoiceManager& voices, const GlobalInputs& inputs,
                        int voiceIndex, float* row) noexcept
    {
        for (int i = 0; i < kNumMacros; ++i)
            row[(int) FixedSource::macro1 + i] = inputs.macros[(size_t) i];

        row[(int) FixedSource::modWheel] = inputs.modWheel;
        row[(int) FixedSource::pitchBend] = inputs.pitchBend;
        row[(int) FixedSource::aftertouch] = inputs.aftertouch;

        if (voiceIndex >= 0)
        {
            const auto& v = voices.getVoice (voiceIndex);
            row[(int) FixedSource::velocity] = v.velocity;
            row[(int) FixedSource::keyTrack] = juce::jlimit (-1.0f, 1.0f, ((float) v.note - 60.0f) / 60.0f);
            row[(int) FixedSource::ampEnvelope] = v.lastEnvelope;
            row[(int) FixedSource::noteRandom] = v.noteRandom;
        }
        else
        {
            row[(int) FixedSource::velocity] = 0.0f;
            row[(int) FixedSource::keyTrack] = 0.0f;
            row[(int) FixedSource::ampEnvelope] = 0.0f;
            row[(int) FixedSource::noteRandom] = 0.0f;
        }

        const auto lookupVoice = juce::jmax (0, voiceIndex);
        for (const auto& m : snapshot.modulators)
            row[m.sourceIndex] = m.module->isEnabled() ? m.module->getValue (lookupVoice) : 0.0f;
    }

    inline float shapeSource (float value, bool routeBipolar, bool sourceBipolar) noexcept
    {
        return (routeBipolar && ! sourceBipolar) ? value * 2.0f - 1.0f : value;
    }
}

void evaluate (EngineSnapshot& snapshot, const VoiceManager& voices, const GlobalInputs& inputs) noexcept
{
    const auto numSources = (size_t) snapshot.numSources;
    const auto numDest = (size_t) snapshot.numDestinations();
    const auto active = voices.getActiveVoices();
    const auto reference = voices.getReferenceVoice();
    const auto referenceIsActive = ! active.empty();

    // 1. Sources
    for (const auto v : active)
        fillSourceRow (snapshot, voices, inputs, v, snapshot.voiceSourceValues.data() + (size_t) v * numSources);

    fillSourceRow (snapshot, voices, inputs, reference, snapshot.globalSourceValues.data());

    // 2. Routes
    for (const auto v : active)
        std::fill_n (snapshot.voiceModOffsets.data() + (size_t) v * numDest, numDest, 0.0f);
    std::fill (snapshot.globalModOffsets.begin(), snapshot.globalModOffsets.end(), 0.0f);

    for (const auto& route : snapshot.routes)
    {
        const auto depth = route.state->depth.load (std::memory_order_relaxed);
        const auto bipolar = route.state->bipolar.load (std::memory_order_relaxed);

        const auto globalAmount = shapeSource (snapshot.globalSourceValues[(size_t) route.source], bipolar,
                                               route.sourceIsBipolar) * depth;

        if (route.destinationIsPerVoice)
        {
            for (const auto v : active)
            {
                const auto value = snapshot.voiceSourceValues[(size_t) v * numSources + (size_t) route.source];
                snapshot.voiceModOffsets[(size_t) v * numDest + (size_t) route.destination]
                    += shapeSource (value, bipolar, route.sourceIsBipolar) * depth;
            }
        }
        else
        {
            snapshot.globalModOffsets[(size_t) route.destination] += globalAmount;
        }

        route.state->displayAmount.store (globalAmount, std::memory_order_relaxed);
    }

    // 3. Resolve + 4. feedback
    for (size_t d = 0; d < numDest; ++d)
    {
        const auto& dest = snapshot.destinations[d];
        auto& params = *dest.params;
        const auto base = params.getBaseNormalised (dest.paramIndex);

        if (dest.perVoice)
        {
            for (const auto v : active)
            {
                const auto offset = dest.modulatable ? snapshot.voiceModOffsets[(size_t) v * numDest + d] : 0.0f;
                snapshot.voiceResolved[(size_t) v * numDest + d] = params.toPlain (dest.paramIndex, base + offset);
            }

            const auto shownOffset = referenceIsActive && dest.modulatable
                                         ? snapshot.voiceModOffsets[(size_t) reference * numDest + d]
                                         : 0.0f;
            params.setDisplayNormalised (dest.paramIndex, juce::jlimit (0.0f, 1.0f, base + shownOffset));
        }
        else
        {
            const auto offset = dest.modulatable ? snapshot.globalModOffsets[d] : 0.0f;
            snapshot.globalResolved[d] = params.toPlain (dest.paramIndex, base + offset);
            params.setDisplayNormalised (dest.paramIndex, juce::jlimit (0.0f, 1.0f, base + offset));
        }
    }
}

void advance (EngineSnapshot& snapshot, std::span<const int> activeVoices, int numBaseSamples) noexcept
{
    for (auto& m : snapshot.modulators)
        m.module->advance (numBaseSamples, activeVoices);
}
} // namespace grim::ModulationEngine
