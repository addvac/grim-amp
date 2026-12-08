#pragma once

#include "Engine/Module.h"
#include "Fx/ZdfSvf.h"
#include <array>
#include <vector>

namespace grim
{
/** Stereo ZDF state-variable filter: LP/HP/BP/Notch/Peak at 12 dB, LP/HP at 24 dB, with drive. */
class FilterFx final : public EffectModule
{
public:
    enum class Mode { lp12 = 0, hp12, bp, notch, peak, lp24, hp24 };
    enum ParamIndex { pMode = 0, pCutoff, pResonance, pDrive, pMix, numParams };
    static const ModuleTypeInfo typeInfo;
    static const juce::StringArray& getModeNames();

    using EffectModule::EffectModule;
    void prepare (const EngineSpec& spec) override;
    void process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept override;

private:
    std::array<std::array<ZdfSvf, 2>, 2> stages {};   // [stage][channel]
    float previousCutoff = -1.0f;
};

/** Vowel/formant filter: three parallel band-passes morphing A-E-I-O-U. */
class FormantFx final : public EffectModule
{
public:
    enum ParamIndex { pVowel = 0, pShift, pResonance, pMix, numParams };
    static const ModuleTypeInfo typeInfo;

    using EffectModule::EffectModule;
    void prepare (const EngineSpec& spec) override;
    void process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept override;

private:
    std::array<std::array<ZdfSvf, 2>, 3> bands {};    // [formant][channel]
};

/**
    High-feedback comb filter for metallic riddim/tearout resonances.
    Feedback (+ or -) or feed-forward, damping inside the loop, fractional
    (cubic) delay so the pitch can be modulated smoothly, stereo offset.
*/
class CombFx final : public EffectModule
{
public:
    enum class Mode { feedbackPositive = 0, feedbackNegative, feedForward };
    enum ParamIndex { pMode = 0, pFrequency, pFeedback, pDamping, pStereo, pMix, numParams };
    static const ModuleTypeInfo typeInfo;

    using EffectModule::EffectModule;
    void prepare (const EngineSpec& spec) override;
    void process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept override;

private:
    float readDelay (int channel, float delaySamples) const noexcept;

    std::array<std::vector<float>, 2> lines;
    int writeIndex = 0;
    int size = 0;
    std::array<float, 2> dampState {};
    std::array<float, 2> previousDelay { -1.0f, -1.0f };
};
} // namespace grim
