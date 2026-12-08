#pragma once

#include "Engine/Module.h"
#include <array>

namespace grim
{
/**
    Multi-mode waveshaper: Hard Clip, Soft Clip, Wavefolder, Bitcrusher and
    Tube (asymmetric, even harmonics), with selectable 1x/2x/4x/8x oversampling.
    All oversamplers are prepared up front so switching factor never allocates.
*/
class DistortionFx final : public EffectModule
{
public:
    enum class Mode { hardClip = 0, softClip, fold, crush, tube };
    enum ParamIndex { pMode = 0, pDrive, pBias, pBits, pRateReduce, pOversampling, pOutput, pMix, numParams };
    static const ModuleTypeInfo typeInfo;
    static const juce::StringArray& getModeNames();

    using EffectModule::EffectModule;
    void prepare (const EngineSpec& spec) override;
    void process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept override;

    /** The memoryless curves (public for the editor's transfer-curve display). */
    static float shape (Mode mode, float x, float bias) noexcept;

private:
    std::array<std::unique_ptr<juce::dsp::Oversampling<float>>, 3> oversamplers;
    juce::AudioBuffer<float> dry;
    int activeStages = -1;

    // Bitcrusher sample-and-hold, DC blocker
    std::array<float, 2> held {};
    int holdCounter = 0;
    std::array<float, 2> dcX {}, dcY {};
    float previousDrive = -1.0f;
};
} // namespace grim
