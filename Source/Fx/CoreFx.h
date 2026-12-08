#pragma once

#include "Engine/Module.h"

namespace grim
{
/**
    Parallel container: every BRANCH receives a copy of the input, the branch
    outputs are summed and blended with the dry signal. Nesting splits inside
    branches gives arbitrary serial/parallel topologies. Phase 3 adds the
    3-band Linkwitz-Riley splitter as a second SplitModule type.
*/
class ParallelSplit final : public SplitModule
{
public:
    enum ParamIndex { pMix = 0, pOutput, numParams };
    static const ModuleTypeInfo typeInfo;

    using SplitModule::SplitModule;

    void prepare (const EngineSpec&) override { previousGain = -1.0f; }

    void split (const FxRenderContext& ctx, juce::dsp::AudioBlock<const float> input,
                std::span<juce::dsp::AudioBlock<float>> branches) noexcept override;

    void merge (const FxRenderContext& ctx, std::span<const juce::dsp::AudioBlock<float>> branches,
                juce::dsp::AudioBlock<float> output) noexcept override;

private:
    float previousGain = -1.0f, previousMix = 0.0f;
};

/** Gain, stereo width and balance. The simplest effect, and the one branches
    use to set their level. */
class UtilityFx final : public EffectModule
{
public:
    enum ParamIndex { pGain = 0, pWidth, pBalance, numParams };
    static const ModuleTypeInfo typeInfo;

    using EffectModule::EffectModule;

    void prepare (const EngineSpec&) override { previous = {}; primed = false; }
    void process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept override;

private:
    struct Gains { float mid = 1.0f, side = 1.0f, left = 1.0f, right = 1.0f; };
    Gains previous;
    bool primed = false;
};
} // namespace grim
