#pragma once

#include "Core/Resources.h"
#include "Engine/Module.h"
#include "Fx/ZdfSvf.h"
#include <array>
#include <vector>

namespace grim
{
/**
    Low-latency partitioned convolution (juce::dsp::Convolution in
    non-uniform mode: a short zero-latency head plus larger FFT partitions for
    the tail). Impulse responses are loaded and swapped in the background by
    JUCE without blocking the audio thread.

    Built-in IRs: Metal Plate, Spring Tank, Industrial Hall; any audio file works too.
*/
class ConvolverFx final : public EffectModule,
                          public ResourceUser
{
public:
    enum ParamIndex { pPredelay = 0, pLowCut, pHighCut, pOutput, pMix, numParams };
    static const ModuleTypeInfo typeInfo;

    ConvolverFx (const juce::String& instanceId, const ModuleTypeInfo& typeInfoToUse);

    std::unique_ptr<Resource> applyResource (const juce::String& key) override;
    juce::StringArray getBuiltInResourceNames() const override;

    void prepare (const EngineSpec& spec) override;
    void process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept override;

private:
    void loadCurrentImpulse();

    juce::dsp::Convolution convolution { juce::dsp::Convolution::NonUniform { 128 } };
    juce::String impulseKey;
    bool prepared = false;

    juce::AudioBuffer<float> wet;
    std::array<std::vector<float>, 2> predelayLine;
    int predelayWrite = 0;
    std::array<ZdfSvf, 2> lowCut {}, highCut {};
};
} // namespace grim
