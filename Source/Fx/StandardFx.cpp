#include "Fx/StandardFx.h"
#include "Modulation/LfoModule.h"

namespace grim
{
namespace
{
    const std::array<ParamSpec, EqFx::numParams> eqParams { {
        { "lowCut",         "Low Cut",      20.0f,  1000.0f,    20.0f, 100.0f, 0, true, "Hz" },
        { "lowShelfFreq",   "Low Freq",     30.0f,  1000.0f,   120.0f, 150.0f, 0, true, "Hz" },
        { "lowShelfGain",   "Low Gain",    -18.0f,    18.0f,     0.0f, 0.0f, 0, true, "dB" },
        { "bell1Freq",      "Bell 1 Freq", 40.0f, 18000.0f,   400.0f, 1000.0f, 0, true, "Hz" },
        { "bell1Gain",      "Bell 1 Gain", -18.0f,    18.0f,     0.0f, 0.0f, 0, true, "dB" },
        { "bell1Q",         "Bell 1 Q",      0.2f,    12.0f,     0.8f, 1.5f },
        { "bell2Freq",      "Bell 2 Freq", 40.0f, 18000.0f,  2500.0f, 1000.0f, 0, true, "Hz" },
        { "bell2Gain",      "Bell 2 Gain", -18.0f,    18.0f,     0.0f, 0.0f, 0, true, "dB" },
        { "bell2Q",         "Bell 2 Q",      0.2f,    12.0f,     0.8f, 1.5f },
        { "highShelfFreq",  "High Freq",  1000.0f, 18000.0f,  8000.0f, 5000.0f, 0, true, "Hz" },
        { "highShelfGain",  "High Gain",   -18.0f,    18.0f,     0.0f, 0.0f, 0, true, "dB" },
        { "highCut",        "High Cut",   1000.0f, 20000.0f, 20000.0f, 6000.0f, 0, true, "Hz" },
    } };

    const std::array<ParamSpec, CompressorFx::numParams> compParams { {
        { "threshold", "Threshold", -60.0f,    0.0f, -18.0f, 0.0f, 0, true, "dB" },
        { "ratio",     "Ratio",       1.0f,   20.0f,   4.0f, 4.0f },
        { "attack",    "Attack",      0.1f,  100.0f,   5.0f, 10.0f, 0, true, "ms" },
        { "release",   "Release",     5.0f, 1000.0f,  80.0f, 100.0f, 0, true, "ms" },
        { "knee",      "Knee",        0.0f,   24.0f,   6.0f, 0.0f, 0, true, "dB" },
        { "makeup",    "Makeup",      0.0f,   24.0f,   0.0f, 0.0f, 0, true, "dB" },
        { "mix",       "Mix",         0.0f,    1.0f,   1.0f },
    } };

    const std::array<ParamSpec, DelayFx::numParams> delayParams { {
        { "sync",     "Sync",       0.0f,    1.0f,   1.0f, 0.0f, 2, false },
        { "timeMs",   "Time",       1.0f, 2000.0f, 375.0f, 300.0f, 0, true, "ms" },
        { "division", "Division",   0.0f,   18.0f,  11.0f, 0.0f, 19, false },   // LFO division list; 11 = 1/8
        { "feedback", "Feedback",   0.0f,   0.95f,  0.4f },
        { "pingPong", "Ping-Pong",  0.0f,    1.0f,   1.0f, 0.0f, 2, false },
        { "damping",  "Damping",    0.0f,    1.0f,   0.3f },
        { "width",    "Width",      0.0f,    1.0f,   1.0f },
        { "mix",      "Mix",        0.0f,    1.0f,   0.25f },
    } };

    const std::array<ParamSpec, ReverbFx::numParams> reverbParams { {
        { "size",      "Size",       0.0f,   1.0f,  0.6f },
        { "decay",     "Decay",      0.2f,  20.0f,  2.5f, 3.0f, 0, true, "s" },
        { "damping",   "Damping",    0.0f,   1.0f,  0.4f },
        { "predelay",  "Pre-Delay",  0.0f, 200.0f, 10.0f, 40.0f, 0, true, "ms" },
        { "diffusion", "Diffusion",  0.0f,   1.0f,  0.7f },
        { "width",     "Width",      0.0f,   1.0f,  1.0f },
        { "mix",       "Mix",        0.0f,   1.0f,  0.25f },
    } };

    template <typename T>
    std::unique_ptr<Module> create (const juce::String& instanceId, const ModuleTypeInfo& info)
    {
        return std::make_unique<T> (instanceId, info);
    }

    // Mutually prime-ish line lengths (ms at size 1) for the FDN and diffusers.
    constexpr std::array<float, 8> lineMs { 29.7f, 37.1f, 41.1f, 43.7f, 53.3f, 59.9f, 67.7f, 73.1f };
    constexpr std::array<float, 4> diffuserMs { 4.77f, 3.59f, 12.73f, 9.31f };
}

const ModuleTypeInfo EqFx::typeInfo { "eq", "Parametric EQ", ModuleKind::effect, eqParams, &create<EqFx> };
const ModuleTypeInfo CompressorFx::typeInfo { "compressor", "Compressor", ModuleKind::effect, compParams, &create<CompressorFx> };
const ModuleTypeInfo DelayFx::typeInfo { "delay", "Stereo Delay", ModuleKind::effect, delayParams, &create<DelayFx> };
const ModuleTypeInfo ReverbFx::typeInfo { "reverb", "Reverb", ModuleKind::effect, reverbParams, &create<ReverbFx> };

// =============================================================================
void EqFx::prepare (const EngineSpec&)
{
    for (auto& band : bands)
        for (auto& b : band)
            b.svf.reset();
}

void EqFx::process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept
{
    const auto* p = ctx.params;
    const auto sr = ctx.sampleRate;
    std::array<bool, numBands> active {
        p[pLowCut] > 21.0f, std::abs (p[pLowShelfGain]) > 0.01f, std::abs (p[pBell1Gain]) > 0.01f,
        std::abs (p[pBell2Gain]) > 0.01f, std::abs (p[pHighShelfGain]) > 0.01f, p[pHighCut] < 19900.0f
    };

    for (auto& b : bands[0]) b.setup (ZdfEqBand::Shape::lowCut, p[pLowCut], sr, 0.0f, 0.707f);
    for (auto& b : bands[1]) b.setup (ZdfEqBand::Shape::lowShelf, p[pLowShelfFreq], sr, p[pLowShelfGain], 0.707f);
    for (auto& b : bands[2]) b.setup (ZdfEqBand::Shape::bell, p[pBell1Freq], sr, p[pBell1Gain], p[pBell1Q]);
    for (auto& b : bands[3]) b.setup (ZdfEqBand::Shape::bell, p[pBell2Freq], sr, p[pBell2Gain], p[pBell2Q]);
    for (auto& b : bands[4]) b.setup (ZdfEqBand::Shape::highShelf, p[pHighShelfFreq], sr, p[pHighShelfGain], 0.707f);
    for (auto& b : bands[5]) b.setup (ZdfEqBand::Shape::highCut, p[pHighCut], sr, 0.0f, 0.707f);

    const auto numChannels = juce::jmin ((size_t) 2, block.getNumChannels());
    for (size_t ch = 0; ch < numChannels; ++ch)
    {
        auto* d = block.getChannelPointer (ch);
        for (size_t i = 0; i < block.getNumSamples(); ++i)
        {
            auto x = d[i];
            for (size_t b = 0; b < (size_t) numBands; ++b)
                if (active[b])
                    x = bands[b][ch].process (x);
            d[i] = x;
        }
    }
}

// =============================================================================
float CompressorFx::gainComputer (float levelDb, float threshold, float ratio, float knee) noexcept
{
    const auto over = levelDb - threshold;
    const auto slope = 1.0f - 1.0f / juce::jmax (1.0f, ratio);

    if (knee > 0.0f && std::abs (over) <= knee * 0.5f)
    {
        const auto x = over + knee * 0.5f;
        return -slope * x * x / (2.0f * knee);
    }

    return over > 0.0f ? -slope * over : 0.0f;
}

void CompressorFx::process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept
{
    const auto threshold = ctx.params[pThreshold];
    const auto ratio = ctx.params[pRatio];
    const auto knee = ctx.params[pKnee];
    const auto makeup = juce::Decibels::decibelsToGain (ctx.params[pMakeup]);
    const auto mix = ctx.params[pMix];
    const auto attack = (float) std::exp (-1.0 / (ctx.params[pAttack] * 0.001 * ctx.sampleRate));
    const auto release = (float) std::exp (-1.0 / (ctx.params[pRelease] * 0.001 * ctx.sampleRate));
    const auto numChannels = juce::jmin ((size_t) 2, block.getNumChannels());
    float reduction = 0.0f;

    for (size_t i = 0; i < block.getNumSamples(); ++i)
    {
        float peak = 0.0f;
        for (size_t ch = 0; ch < numChannels; ++ch)
            peak = juce::jmax (peak, std::abs (block.getSample ((int) ch, (int) i)));

        const auto levelDb = juce::Decibels::gainToDecibels (peak, -100.0f);
        const auto coeff = levelDb > envelopeDb ? attack : release;
        envelopeDb = levelDb + (envelopeDb - levelDb) * coeff;

        reduction = gainComputer (envelopeDb, threshold, ratio, knee);
        const auto gain = juce::Decibels::decibelsToGain (reduction) * makeup;

        for (size_t ch = 0; ch < numChannels; ++ch)
        {
            const auto x = block.getSample ((int) ch, (int) i);
            block.setSample ((int) ch, (int) i, x * (1.0f - mix) + x * gain * mix);
        }
    }

    displayReduction.store (reduction, std::memory_order_relaxed);
}

// =============================================================================
void DelayFx::prepare (const EngineSpec& spec)
{
    size = (int) (spec.sampleRate * 4.5) + 4;   // 1/1 at 60 BPM fits
    for (auto& line : lines)
        line.assign ((size_t) size, 0.0f);
    writeIndex = 0;
    currentDelay = -1.0f;
    damp = {};
}

void DelayFx::process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept
{
    if (size == 0)
        return;

    const auto* p = ctx.params;
    const auto synced = juce::roundToInt (p[pSync]) != 0;
    const auto seconds = synced ? LfoModule::getSyncDivisionBeats (juce::roundToInt (p[pDivision])) * 60.0 / juce::jmax (20.0, ctx.bpm)
                                : (double) p[pTimeMs] * 0.001;
    const auto target = juce::jlimit (1.0f, (float) size - 4.0f, (float) (seconds * ctx.sampleRate));
    const auto feedback = juce::jlimit (0.0f, 0.95f, p[pFeedback]);
    const auto pingPong = juce::roundToInt (p[pPingPong]) != 0;
    const auto dampCoeff = p[pDamping] * 0.9f;
    const auto width = p[pWidth];
    const auto mix = p[pMix];
    const auto numChannels = juce::jmin ((size_t) 2, block.getNumChannels());

    if (currentDelay < 0.0f)
        currentDelay = target;

    for (size_t i = 0; i < block.getNumSamples(); ++i)
    {
        // Slew the delay time (tape-style glide instead of clicks).
        currentDelay += (target - currentDelay) * 0.0015f;

        auto readPos = (float) writeIndex - currentDelay;
        if (readPos < 0.0f) readPos += (float) size;
        const auto i0 = (int) readPos;
        const auto i1 = (i0 + 1) % size;
        const auto frac = readPos - (float) i0;

        std::array<float, 2> delayed {};
        for (size_t ch = 0; ch < 2; ++ch)
        {
            const auto& line = lines[ch];
            const auto raw = line[(size_t) i0] + (line[(size_t) i1] - line[(size_t) i0]) * frac;
            damp[ch] = raw + (damp[ch] - raw) * dampCoeff;
            delayed[ch] = damp[ch];
        }

        const auto inL = block.getSample (0, (int) i);
        const auto inR = numChannels > 1 ? block.getSample (1, (int) i) : inL;

        if (pingPong)
        {
            // Mono input enters the left line; the lines feed each other.
            lines[0][(size_t) writeIndex] = 0.5f * (inL + inR) + delayed[1] * feedback;
            lines[1][(size_t) writeIndex] = delayed[0] * feedback;
        }
        else
        {
            lines[0][(size_t) writeIndex] = inL + delayed[0] * feedback;
            lines[1][(size_t) writeIndex] = inR + delayed[1] * feedback;
        }

        const auto mid = 0.5f * (delayed[0] + delayed[1]);
        const auto wetL = mid + (delayed[0] - mid) * width;
        const auto wetR = mid + (delayed[1] - mid) * width;

        block.setSample (0, (int) i, inL + wetL * mix);
        if (numChannels > 1)
            block.setSample (1, (int) i, inR + wetR * mix);

        writeIndex = (writeIndex + 1) % size;
    }
}

// =============================================================================
void ReverbFx::prepare (const EngineSpec& spec)
{
    sampleRate = spec.sampleRate;
    for (size_t l = 0; l < lines.size(); ++l)
    {
        lines[l].buffer.assign ((size_t) (lineMs[l] * 0.001 * 2.0 * sampleRate) + 64, 0.0f);   // size up to 2x
        lines[l].write = 0;
        lines[l].damp = 0.0f;
    }
    for (size_t d = 0; d < diffusers.size(); ++d)
    {
        diffusers[d].buffer.assign ((size_t) (diffuserMs[d] * 0.001 * 2.0 * sampleRate) + 4, 0.0f);
        diffusers[d].write = 0;
    }
    predelay.assign ((size_t) (0.21 * sampleRate) + 1, 0.0f);
    predelayWrite = 0;
    lfoPhase = 0.0;
}

void ReverbFx::process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept
{
    const auto* p = ctx.params;
    const auto sizeScale = 0.5f + 1.5f * juce::jlimit (0.0f, 1.0f, p[pSize]);
    const auto decay = juce::jmax (0.1f, p[pDecay]);
    const auto dampCoeff = p[pDamping] * 0.85f;
    const auto diffusion = 0.5f * p[pDiffusion] + 0.1f;
    const auto width = p[pWidth];
    const auto mix = p[pMix];
    const auto preSize = (int) predelay.size();
    const auto preDelay = juce::jlimit (0, preSize - 1, (int) (p[pPredelay] * 0.001f * (float) sampleRate));
    const auto numChannels = juce::jmin ((size_t) 2, block.getNumChannels());

    std::array<float, numLines> lengths {}, gains {};
    for (size_t l = 0; l < (size_t) numLines; ++l)
    {
        lengths[l] = juce::jmin ((float) lines[l].buffer.size() - 8.0f, lineMs[l] * 0.001f * sizeScale * (float) sampleRate);
        // RT60: each pass through a line of length L must lose L / (decay * sr) * 60 dB.
        gains[l] = std::pow (10.0f, -3.0f * lengths[l] / (decay * (float) sampleRate));
    }

    std::array<int, numDiffusers> diffLengths {};
    for (size_t d = 0; d < (size_t) numDiffusers; ++d)
        diffLengths[d] = juce::jmax (1, (int) (diffuserMs[d] * 0.001f * sizeScale * (float) sampleRate));

    const auto lfoIncrement = 0.37 / sampleRate;

    for (size_t i = 0; i < block.getNumSamples(); ++i)
    {
        const auto inL = block.getSample (0, (int) i);
        const auto inR = numChannels > 1 ? block.getSample (1, (int) i) : inL;

        // Pre-delay (mono sum into the tank).
        predelay[(size_t) predelayWrite] = 0.5f * (inL + inR);
        auto read = predelayWrite - preDelay;
        if (read < 0) read += preSize;
        auto x = predelay[(size_t) read];
        predelayWrite = (predelayWrite + 1) % preSize;

        // Input diffusion: Schroeder all-passes.
        for (size_t d = 0; d < (size_t) numDiffusers; ++d)
        {
            auto& ap = diffusers[d];
            const auto apSize = (int) ap.buffer.size();
            auto r = ap.write - diffLengths[d];
            if (r < 0) r += apSize;
            const auto delayed = ap.buffer[(size_t) r];
            const auto v = x + diffusion * delayed;
            ap.buffer[(size_t) ap.write] = v;
            x = delayed - diffusion * v;
            ap.write = (ap.write + 1) % apSize;
        }

        // FDN read with gentle modulation of two lines.
        lfoPhase += lfoIncrement;
        if (lfoPhase >= 1.0) lfoPhase -= 1.0;
        const auto mod = (float) std::sin (juce::MathConstants<double>::twoPi * lfoPhase) * 0.0007f * (float) sampleRate;

        std::array<float, numLines> outs {};
        float sum = 0.0f;
        for (size_t l = 0; l < (size_t) numLines; ++l)
        {
            auto& line = lines[l];
            const auto lineSize = (int) line.buffer.size();
            const auto len = lengths[l] + (l == 1 ? mod : (l == 5 ? -mod : 0.0f));
            auto readPos = (float) line.write - len;
            if (readPos < 0.0f) readPos += (float) lineSize;
            const auto i0 = (int) readPos;
            const auto i1 = (i0 + 1) % lineSize;
            const auto frac = readPos - (float) i0;
            auto y = line.buffer[(size_t) i0] + (line.buffer[(size_t) i1] - line.buffer[(size_t) i0]) * frac;
            line.damp = y + (line.damp - y) * dampCoeff;
            outs[l] = line.damp * gains[l];
            sum += outs[l];
        }

        // Householder feedback: y = x - (2/N) * sum(x).
        const auto householder = sum * (2.0f / (float) numLines);
        for (size_t l = 0; l < (size_t) numLines; ++l)
        {
            auto& line = lines[l];
            const auto fed = outs[l] - householder + x * (l % 2 == 0 ? 1.0f : -1.0f) * 0.35f;
            line.buffer[(size_t) line.write] = std::isfinite (fed) ? fed : 0.0f;
            line.write = (line.write + 1) % (int) line.buffer.size();
        }

        const auto wetL = outs[0] + outs[2] + outs[4] + outs[6];
        const auto wetR = outs[1] + outs[3] + outs[5] + outs[7];
        const auto mid = 0.5f * (wetL + wetR);
        const auto outL = (mid + (wetL - mid) * width) * 0.5f;
        const auto outR = (mid + (wetR - mid) * width) * 0.5f;

        block.setSample (0, (int) i, inL * (1.0f - mix) + outL * mix);
        if (numChannels > 1)
            block.setSample (1, (int) i, inR * (1.0f - mix) + outR * mix);
    }
}
} // namespace grim
