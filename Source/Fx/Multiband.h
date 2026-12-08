#pragma once

#include "Engine/Module.h"
#include <array>

namespace grim
{
/**
    3-band Linkwitz-Riley (24 dB/oct) crossover. The low band is passed
    through an all-pass at the upper crossover, so the three bands sum back
    to a flat, phase-coherent signal.
*/
class ThreeBandCrossover
{
public:
    void prepare (double sampleRate);
    void reset();
    void setFrequencies (float lowMid, float midHigh);

    /** Splits one sample of one channel into low, mid, high. */
    void process (int channel, float input, float& low, float& mid, float& high) noexcept;

private:
    using LR = juce::dsp::LinkwitzRileyFilter<float>;
    LR lowPass1, highPass1, lowPass2, highPass2, allPass2;
};

/** Splits the signal into Low / Mid / High branches, each with its own FX chain. */
class MultibandSplit final : public SplitModule
{
public:
    enum ParamIndex { pLowMid = 0, pMidHigh, pOutput, numParams };
    static const ModuleTypeInfo typeInfo;

    using SplitModule::SplitModule;

    void prepare (const EngineSpec& spec) override;
    int getRequiredBranchCount() const noexcept override { return 3; }

    void split (const FxRenderContext& ctx, juce::dsp::AudioBlock<const float> input,
                std::span<juce::dsp::AudioBlock<float>> branches) noexcept override;
    void merge (const FxRenderContext& ctx, std::span<const juce::dsp::AudioBlock<float>> branches,
                juce::dsp::AudioBlock<float> output) noexcept override;

private:
    ThreeBandCrossover crossover;
};

/**
    OTT-style 3-band upward + downward compressor.
    Each band is pushed down above its threshold and pulled up below it, the
    signature "everything loud" sound of riddim and tearout basses.
*/
class OttFx final : public EffectModule
{
public:
    enum ParamIndex { pDepth = 0, pTime, pUpward, pDownward, pLowGain, pMidGain, pHighGain, pOutput, numParams };
    static const ModuleTypeInfo typeInfo;

    using EffectModule::EffectModule;
    void prepare (const EngineSpec& spec) override;
    void process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept override;

    /** Current gain change per band in dB (for the editor's meters). */
    float getBandGainDb (int band) const noexcept { return displayGain[(size_t) band].load (std::memory_order_relaxed); }

private:
    ThreeBandCrossover crossover;
    std::array<float, 3> envelopeDb { -100.0f, -100.0f, -100.0f };
    std::array<std::atomic<float>, 3> displayGain {};
    double sampleRate = 44100.0;
};
} // namespace grim
