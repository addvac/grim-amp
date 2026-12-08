#include "Fx/Distortion.h"

namespace grim
{
namespace
{
    const std::array<ParamSpec, DistortionFx::numParams> distortionParams { {
        { "mode",         "Mode",        0.0f,  4.0f,  1.0f, 0.0f, 5, false },
        { "drive",        "Drive",       0.0f, 48.0f, 12.0f, 0.0f, 0, true, "dB" },
        { "bias",         "Bias",       -1.0f,  1.0f,  0.0f },
        { "bits",         "Bits",        1.0f, 16.0f,  8.0f },
        { "rateReduce",   "Downsample",  1.0f, 64.0f,  1.0f, 8.0f },
        { "oversampling", "Oversample",  0.0f,  3.0f,  1.0f, 0.0f, 4, false },
        { "output",       "Output",    -24.0f, 12.0f, -6.0f, 0.0f, 0, true, "dB" },
        { "mix",          "Mix",         0.0f,  1.0f,  1.0f },
    } };

    std::unique_ptr<Module> createDistortion (const juce::String& instanceId, const ModuleTypeInfo& info)
    {
        return std::make_unique<DistortionFx> (instanceId, info);
    }
}

const ModuleTypeInfo DistortionFx::typeInfo { "distortion", "Distortion", ModuleKind::effect, distortionParams,
                                              &createDistortion };

const juce::StringArray& DistortionFx::getModeNames()
{
    static const juce::StringArray names { "Hard Clip", "Soft Clip", "Wavefolder", "Bitcrush", "Tube" };
    return names;
}

void DistortionFx::prepare (const EngineSpec&)
{
    for (size_t i = 0; i < oversamplers.size(); ++i)
    {
        oversamplers[i] = std::make_unique<juce::dsp::Oversampling<float>> (
            2, i + 1, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, false);
        oversamplers[i]->initProcessing ((size_t) kControlBlockSize);
    }

    dry.setSize (2, kControlBlockSize);
    activeStages = -1;
    held = {};
    holdCounter = 0;
    dcX = {};
    dcY = {};
    previousDrive = -1.0f;
}

float DistortionFx::shape (Mode mode, float x, float bias) noexcept
{
    switch (mode)
    {
        case Mode::hardClip:
            return juce::jlimit (-1.0f, 1.0f, x + bias * 0.5f);

        case Mode::softClip:
            return std::tanh (x + bias * 0.5f);

        case Mode::fold:
        {
            // Triangle wavefolder: reflects the signal back between -1 and 1 forever.
            const auto t = 0.25f * (x + bias + 1.0f);
            return 4.0f * std::abs (t - std::floor (t + 0.5f)) - 1.0f;
        }

        case Mode::crush:
            return x;   // quantisation happens in process(), it is stateful

        case Mode::tube:
        {
            // Asymmetric exponential: positive half saturates harder (even harmonics).
            const auto y = x + 0.3f * bias;
            return y >= 0.0f ? 1.0f - std::exp (-y) : -0.8f * (1.0f - std::exp (y / 0.8f));
        }
    }
    return x;
}

void DistortionFx::process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept
{
    const auto mode = (Mode) juce::jlimit (0, 4, juce::roundToInt (ctx.params[pMode]));
    const auto stages = juce::jlimit (0, 3, juce::roundToInt (ctx.params[pOversampling]));
    const auto targetDrive = juce::Decibels::decibelsToGain (ctx.params[pDrive]);
    const auto bias = ctx.params[pBias];
    const auto output = juce::Decibels::decibelsToGain (ctx.params[pOutput]);
    const auto mix = ctx.params[pMix];
    const auto numChannels = juce::jmin ((size_t) 2, block.getNumChannels());
    const auto numSamples = block.getNumSamples();

    if (stages != activeStages)
    {
        activeStages = stages;
        if (stages > 0)
            oversamplers[(size_t) stages - 1]->reset();
    }

    if (previousDrive < 0.0f)
        previousDrive = targetDrive;

    juce::dsp::AudioBlock<float> dryBlock (dry);
    dryBlock = dryBlock.getSubsetChannelBlock (0, numChannels).getSubBlock (0, numSamples);
    dryBlock.copyFrom (block.getSubsetChannelBlock (0, numChannels));

    if (mode == Mode::crush)
    {
        // Bit depth and sample-rate reduction at the base rate: the aliasing is the sound.
        const auto levels = std::exp2 (juce::jlimit (1.0f, 16.0f, ctx.params[pBits]) - 1.0f);
        const auto holdLength = juce::jmax (1, juce::roundToInt (ctx.params[pRateReduce]));

        for (size_t i = 0; i < numSamples; ++i)
        {
            if (holdCounter <= 0)
            {
                for (size_t ch = 0; ch < numChannels; ++ch)
                {
                    const auto x = juce::jlimit (-1.0f, 1.0f, block.getSample ((int) ch, (int) i) * targetDrive);
                    held[ch] = std::round (x * levels) / levels;
                }
                holdCounter = holdLength;
            }
            --holdCounter;

            for (size_t ch = 0; ch < numChannels; ++ch)
                block.setSample ((int) ch, (int) i, held[ch]);
        }
    }
    else
    {
        auto work = block.getSubsetChannelBlock (0, numChannels);
        if (stages > 0)
            work = oversamplers[(size_t) stages - 1]->processSamplesUp (juce::dsp::AudioBlock<const float> (work));

        const auto n = work.getNumSamples();
        const auto driveStep = (targetDrive - previousDrive) / (float) juce::jmax ((size_t) 1, n);

        for (size_t ch = 0; ch < work.getNumChannels(); ++ch)
        {
            auto* d = work.getChannelPointer (ch);
            auto drive = previousDrive;
            for (size_t i = 0; i < n; ++i)
            {
                drive += driveStep;
                d[i] = shape (mode, d[i] * drive, bias);
            }
        }

        if (stages > 0)
        {
            auto out = block.getSubsetChannelBlock (0, numChannels);
            oversamplers[(size_t) stages - 1]->processSamplesDown (out);
        }
    }

    previousDrive = targetDrive;

    // DC blocker (bias and tube create offset), output gain, dry/wet.
    constexpr float r = 0.995f;
    for (size_t ch = 0; ch < numChannels; ++ch)
    {
        auto* d = block.getChannelPointer (ch);
        const auto* dr = dryBlock.getChannelPointer (ch);
        for (size_t i = 0; i < numSamples; ++i)
        {
            const auto y = d[i] - dcX[ch] + r * dcY[ch];
            dcX[ch] = d[i];
            dcY[ch] = y;
            d[i] = dr[i] + (y * output - dr[i]) * mix;
        }
    }
}
} // namespace grim
