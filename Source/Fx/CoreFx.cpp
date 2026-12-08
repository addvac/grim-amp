#include "Fx/CoreFx.h"

namespace grim
{
namespace
{
    const std::array<ParamSpec, ParallelSplit::numParams> splitParams { {
        { "mix",    "Mix",    0.0f,   1.0f, 1.0f },
        { "output", "Output", -24.0f, 12.0f, 0.0f, 0.0f, 0, true, "dB" },
    } };

    const std::array<ParamSpec, UtilityFx::numParams> utilityParams { {
        { "gain",    "Gain",    -60.0f, 24.0f, 0.0f, 0.0f, 0, true, "dB" },
        { "width",   "Width",     0.0f,  2.0f, 1.0f },
        { "balance", "Balance",  -1.0f,  1.0f, 0.0f },
    } };

    template <typename T>
    std::unique_ptr<Module> create (const juce::String& instanceId, const ModuleTypeInfo& info)
    {
        return std::make_unique<T> (instanceId, info);
    }
}

const ModuleTypeInfo ParallelSplit::typeInfo { "split", "Parallel Split", ModuleKind::split, splitParams,
                                               &create<ParallelSplit> };

const ModuleTypeInfo UtilityFx::typeInfo { "utility", "Utility", ModuleKind::effect, utilityParams,
                                           &create<UtilityFx> };

// =============================================================================
void ParallelSplit::split (const FxRenderContext&, juce::dsp::AudioBlock<const float> input,
                           std::span<juce::dsp::AudioBlock<float>> branches) noexcept
{
    for (auto& branch : branches)
        branch.copyFrom (input);
}

void ParallelSplit::merge (const FxRenderContext& ctx, std::span<const juce::dsp::AudioBlock<float>> branches,
                           juce::dsp::AudioBlock<float> output) noexcept
{
    const auto targetMix = juce::jlimit (0.0f, 1.0f, ctx.params[pMix]);
    const auto targetGain = juce::Decibels::decibelsToGain (ctx.params[pOutput]);

    if (previousGain < 0.0f)
    {
        previousGain = targetGain;
        previousMix = targetMix;
    }

    const auto numSamples = (int) output.getNumSamples();
    const auto numChannels = (int) output.getNumChannels();
    const auto inv = 1.0f / (float) juce::jmax (1, numSamples);

    for (int ch = 0; ch < numChannels; ++ch)
    {
        auto* out = output.getChannelPointer ((size_t) ch);

        for (int i = 0; i < numSamples; ++i)
        {
            const auto frac = (float) (i + 1) * inv;
            const auto mix = previousMix + (targetMix - previousMix) * frac;
            const auto gain = previousGain + (targetGain - previousGain) * frac;

            float wet = 0.0f;
            for (const auto& branch : branches)
                wet += branch.getSample (ch, i);

            out[i] = (out[i] * (1.0f - mix) + wet * mix) * gain;
        }
    }

    previousMix = targetMix;
    previousGain = targetGain;
}

// =============================================================================
void UtilityFx::process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept
{
    const auto gain = juce::Decibels::decibelsToGain (ctx.params[pGain], -60.0f);
    const auto width = juce::jlimit (0.0f, 2.0f, ctx.params[pWidth]);
    const auto balance = juce::jlimit (-1.0f, 1.0f, ctx.params[pBalance]);

    const Gains target { gain,
                         gain * width,
                         balance > 0.0f ? 1.0f - balance : 1.0f,
                         balance < 0.0f ? 1.0f + balance : 1.0f };

    if (! primed)
    {
        previous = target;
        primed = true;
    }

    const auto numSamples = (int) block.getNumSamples();
    const auto inv = 1.0f / (float) juce::jmax (1, numSamples);
    auto lerp = [inv] (float a, float b, int i) { return a + (b - a) * (float) (i + 1) * inv; };

    if (block.getNumChannels() < 2)
    {
        auto* mono = block.getChannelPointer (0);
        for (int i = 0; i < numSamples; ++i)
            mono[i] *= lerp (previous.mid, target.mid, i);
    }
    else
    {
        auto* l = block.getChannelPointer (0);
        auto* r = block.getChannelPointer (1);

        for (int i = 0; i < numSamples; ++i)
        {
            const auto mid = (l[i] + r[i]) * 0.5f * lerp (previous.mid, target.mid, i);
            const auto side = (l[i] - r[i]) * 0.5f * lerp (previous.side, target.side, i);
            l[i] = (mid + side) * lerp (previous.left, target.left, i);
            r[i] = (mid - side) * lerp (previous.right, target.right, i);
        }
    }

    previous = target;
}
} // namespace grim
