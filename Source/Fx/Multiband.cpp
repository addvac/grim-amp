#include "Fx/Multiband.h"

namespace grim
{
namespace
{
    const std::array<ParamSpec, MultibandSplit::numParams> multibandParams { {
        { "lowMid",  "Low/Mid",   40.0f,  1000.0f,  120.0f, 200.0f, 0, true, "Hz" },
        { "midHigh", "Mid/High", 800.0f, 12000.0f, 2500.0f, 3000.0f, 0, true, "Hz" },
        { "output",  "Output",   -24.0f,    12.0f,    0.0f, 0.0f, 0, true, "dB" },
    } };

    const std::array<ParamSpec, OttFx::numParams> ottParams { {
        { "depth",    "Depth",     0.0f,  1.0f, 1.0f },
        { "time",     "Time",      0.1f, 10.0f, 1.0f, 1.0f },
        { "upward",   "Upward",    0.0f,  1.0f, 1.0f },
        { "downward", "Downward",  0.0f,  1.0f, 1.0f },
        { "lowGain",  "Low",     -24.0f, 24.0f, 0.0f, 0.0f, 0, true, "dB" },
        { "midGain",  "Mid",     -24.0f, 24.0f, 0.0f, 0.0f, 0, true, "dB" },
        { "highGain", "High",    -24.0f, 24.0f, 0.0f, 0.0f, 0, true, "dB" },
        { "output",   "Output",  -24.0f, 12.0f, 0.0f, 0.0f, 0, true, "dB" },
    } };

    template <typename T>
    std::unique_ptr<Module> create (const juce::String& instanceId, const ModuleTypeInfo& info)
    {
        return std::make_unique<T> (instanceId, info);
    }
}

const ModuleTypeInfo MultibandSplit::typeInfo { "multiband", "Multiband Split", ModuleKind::split, multibandParams,
                                                &create<MultibandSplit> };
const ModuleTypeInfo OttFx::typeInfo { "ott", "OTT", ModuleKind::effect, ottParams, &create<OttFx> };

// =============================================================================
void ThreeBandCrossover::prepare (double sampleRate)
{
    const juce::dsp::ProcessSpec spec { sampleRate, (juce::uint32) kControlBlockSize, 2 };
    for (auto* f : { &lowPass1, &highPass1, &lowPass2, &highPass2, &allPass2 })
        f->prepare (spec);

    lowPass1.setType (juce::dsp::LinkwitzRileyFilterType::lowpass);
    highPass1.setType (juce::dsp::LinkwitzRileyFilterType::highpass);
    lowPass2.setType (juce::dsp::LinkwitzRileyFilterType::lowpass);
    highPass2.setType (juce::dsp::LinkwitzRileyFilterType::highpass);
    allPass2.setType (juce::dsp::LinkwitzRileyFilterType::allpass);
    setFrequencies (120.0f, 2500.0f);
}

void ThreeBandCrossover::reset()
{
    for (auto* f : { &lowPass1, &highPass1, &lowPass2, &highPass2, &allPass2 })
        f->reset();
}

void ThreeBandCrossover::setFrequencies (float lowMid, float midHigh)
{
    midHigh = juce::jmax (midHigh, lowMid * 1.5f);
    lowPass1.setCutoffFrequency (lowMid);
    highPass1.setCutoffFrequency (lowMid);
    lowPass2.setCutoffFrequency (midHigh);
    highPass2.setCutoffFrequency (midHigh);
    allPass2.setCutoffFrequency (midHigh);
}

void ThreeBandCrossover::process (int channel, float input, float& low, float& mid, float& high) noexcept
{
    low = allPass2.processSample (channel, lowPass1.processSample (channel, input));
    const auto upper = highPass1.processSample (channel, input);
    mid = lowPass2.processSample (channel, upper);
    high = highPass2.processSample (channel, upper);
}

// =============================================================================
void MultibandSplit::prepare (const EngineSpec& spec)
{
    crossover.prepare (spec.sampleRate);
}

void MultibandSplit::split (const FxRenderContext& ctx, juce::dsp::AudioBlock<const float> input,
                            std::span<juce::dsp::AudioBlock<float>> branches) noexcept
{
    crossover.setFrequencies (ctx.params[pLowMid], ctx.params[pMidHigh]);

    const auto numChannels = juce::jmin ((size_t) 2, input.getNumChannels());
    for (size_t ch = 0; ch < numChannels; ++ch)
        for (size_t i = 0; i < input.getNumSamples(); ++i)
        {
            float bands[3];
            crossover.process ((int) ch, input.getSample ((int) ch, (int) i), bands[0], bands[1], bands[2]);
            for (size_t b = 0; b < juce::jmin ((size_t) 3, branches.size()); ++b)
                branches[b].setSample ((int) ch, (int) i, bands[b]);
        }
}

void MultibandSplit::merge (const FxRenderContext& ctx, std::span<const juce::dsp::AudioBlock<float>> branches,
                            juce::dsp::AudioBlock<float> output) noexcept
{
    const auto gain = juce::Decibels::decibelsToGain (ctx.params[pOutput]);
    output.clear();
    for (const auto& branch : branches)
        output.add (branch);
    output.multiplyBy (gain);
}

// =============================================================================
void OttFx::prepare (const EngineSpec& spec)
{
    sampleRate = spec.sampleRate;
    crossover.prepare (spec.sampleRate);
    crossover.setFrequencies (88.3f, 2500.0f);   // the classic OTT split points
    envelopeDb.fill (-100.0f);
}

void OttFx::process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept
{
    const auto depth = ctx.params[pDepth];
    const auto time = juce::jmax (0.1f, ctx.params[pTime]);
    const auto upward = ctx.params[pUpward];
    const auto downward = ctx.params[pDownward];
    const std::array<float, 3> bandGain { juce::Decibels::decibelsToGain (ctx.params[pLowGain]),
                                          juce::Decibels::decibelsToGain (ctx.params[pMidGain]),
                                          juce::Decibels::decibelsToGain (ctx.params[pHighGain]) };
    const auto output = juce::Decibels::decibelsToGain (ctx.params[pOutput]);

    // Per-band thresholds and timing (lows slower, highs faster), like the original.
    constexpr std::array<float, 3> downThreshold { -33.8f, -30.2f, -35.5f };
    constexpr std::array<float, 3> upThreshold { -40.8f, -41.8f, -40.8f };
    constexpr std::array<float, 3> attackMs { 47.8f, 22.4f, 13.5f };
    constexpr std::array<float, 3> releaseMs { 282.0f, 282.0f, 132.0f };
    constexpr float downRatio = 66.7f, upRatio = 4.17f, maxUpwardDb = 36.0f;

    std::array<float, 3> attackCoeff {}, releaseCoeff {};
    for (size_t b = 0; b < 3; ++b)
    {
        attackCoeff[b] = (float) std::exp (-1.0 / (attackMs[b] * 0.001 * time * sampleRate));
        releaseCoeff[b] = (float) std::exp (-1.0 / (releaseMs[b] * 0.001 * time * sampleRate));
    }

    const auto numChannels = juce::jmin ((size_t) 2, block.getNumChannels());
    std::array<float, 3> lastGainDb {};

    for (size_t i = 0; i < block.getNumSamples(); ++i)
    {
        std::array<std::array<float, 3>, 2> bands {};
        std::array<float, 3> peak {};

        for (size_t ch = 0; ch < numChannels; ++ch)
        {
            crossover.process ((int) ch, block.getSample ((int) ch, (int) i), bands[ch][0], bands[ch][1], bands[ch][2]);
            for (size_t b = 0; b < 3; ++b)
                peak[b] = juce::jmax (peak[b], std::abs (bands[ch][b]));
        }

        std::array<float, 3> gains {};
        for (size_t b = 0; b < 3; ++b)
        {
            // Stereo-linked peak detector with attack/release in the dB domain.
            const auto levelDb = juce::Decibels::gainToDecibels (peak[b], -100.0f);
            const auto coeff = levelDb > envelopeDb[b] ? attackCoeff[b] : releaseCoeff[b];
            envelopeDb[b] = levelDb + (envelopeDb[b] - levelDb) * coeff;
            const auto e = envelopeDb[b];

            float gainDb = 0.0f;
            if (e > downThreshold[b])
                gainDb -= (e - downThreshold[b]) * (1.0f - 1.0f / downRatio) * downward;
            else if (e < upThreshold[b] && e > -90.0f)   // never lift the noise floor
                gainDb += juce::jmin (maxUpwardDb, (upThreshold[b] - e) * (1.0f - 1.0f / upRatio)) * upward;

            gainDb *= depth;
            lastGainDb[b] = gainDb;
            gains[b] = juce::Decibels::decibelsToGain (gainDb) * bandGain[b];
        }

        for (size_t ch = 0; ch < numChannels; ++ch)
            block.setSample ((int) ch, (int) i,
                             (bands[ch][0] * gains[0] + bands[ch][1] * gains[1] + bands[ch][2] * gains[2]) * output);
    }

    for (size_t b = 0; b < 3; ++b)
        displayGain[b].store (lastGainDb[b], std::memory_order_relaxed);
}
} // namespace grim
