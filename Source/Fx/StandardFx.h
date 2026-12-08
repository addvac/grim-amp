#pragma once

#include "Engine/Module.h"
#include "Fx/ZdfSvf.h"
#include <array>
#include <vector>

namespace grim
{
/** Parametric EQ: low cut, low shelf, two bells, high shelf, high cut (ZDF/Simper). */
class EqFx final : public EffectModule
{
public:
    enum ParamIndex
    {
        pLowCut = 0, pLowShelfFreq, pLowShelfGain,
        pBell1Freq, pBell1Gain, pBell1Q,
        pBell2Freq, pBell2Gain, pBell2Q,
        pHighShelfFreq, pHighShelfGain, pHighCut,
        numParams
    };
    static const ModuleTypeInfo typeInfo;

    using EffectModule::EffectModule;
    void prepare (const EngineSpec& spec) override;
    void process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept override;

private:
    static constexpr int numBands = 6;
    std::array<std::array<ZdfEqBand, 2>, numBands> bands {};
};

/** Feed-forward compressor with soft knee, stereo-linked peak detection. */
class CompressorFx final : public EffectModule
{
public:
    enum ParamIndex { pThreshold = 0, pRatio, pAttack, pRelease, pKnee, pMakeup, pMix, numParams };
    static const ModuleTypeInfo typeInfo;

    using EffectModule::EffectModule;
    void prepare (const EngineSpec&) override { envelopeDb = -100.0f; }
    void process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept override;

    float getGainReductionDb() const noexcept { return displayReduction.load (std::memory_order_relaxed); }

    static float gainComputer (float levelDb, float threshold, float ratio, float knee) noexcept;

private:
    float envelopeDb = -100.0f;
    std::atomic<float> displayReduction { 0.0f };
};

/** Stereo delay: free time or tempo-synced, ping-pong, damping in the feedback path. */
class DelayFx final : public EffectModule
{
public:
    enum ParamIndex { pSync = 0, pTimeMs, pDivision, pFeedback, pPingPong, pDamping, pWidth, pMix, numParams };
    static const ModuleTypeInfo typeInfo;

    using EffectModule::EffectModule;
    void prepare (const EngineSpec& spec) override;
    void process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept override;

private:
    std::array<std::vector<float>, 2> lines;
    int size = 0, writeIndex = 0;
    float currentDelay = -1.0f;
    std::array<float, 2> damp {};
};

/**
    Algorithmic reverb: input diffusion (4 all-passes) into an 8-line feedback
    delay network with a Householder matrix, per-line damping and slow delay
    modulation against metallic ringing.
*/
class ReverbFx final : public EffectModule
{
public:
    enum ParamIndex { pSize = 0, pDecay, pDamping, pPredelay, pDiffusion, pWidth, pMix, numParams };
    static const ModuleTypeInfo typeInfo;

    using EffectModule::EffectModule;
    void prepare (const EngineSpec& spec) override;
    void process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept override;

private:
    static constexpr int numLines = 8;
    static constexpr int numDiffusers = 4;

    struct Line
    {
        std::vector<float> buffer;
        int write = 0;
        float damp = 0.0f;
    };

    std::array<Line, numLines> lines;
    std::array<Line, numDiffusers> diffusers;
    std::vector<float> predelay;
    int predelayWrite = 0;
    double sampleRate = 44100.0;
    double lfoPhase = 0.0;
};
} // namespace grim
