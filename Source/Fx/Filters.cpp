#include "Fx/Filters.h"

namespace grim
{
namespace
{
    const std::array<ParamSpec, FilterFx::numParams> filterParams { {
        { "mode",      "Mode",       0.0f,     6.0f,    0.0f, 0.0f, 7, false },
        { "cutoff",    "Cutoff",    20.0f, 20000.0f, 2000.0f, 1000.0f, 0, true, "Hz" },
        { "resonance", "Resonance",  0.0f,     1.0f,    0.2f },
        { "drive",     "Drive",      0.0f,     1.0f,    0.0f },
        { "mix",       "Mix",        0.0f,     1.0f,    1.0f },
    } };

    const std::array<ParamSpec, FormantFx::numParams> formantParams { {
        { "vowel",     "Vowel",      0.0f,  4.0f, 0.0f },
        { "shift",     "Shift",    -12.0f, 12.0f, 0.0f, 0.0f, 0, true, "st" },
        { "resonance", "Resonance",  0.0f,  1.0f, 0.6f },
        { "mix",       "Mix",        0.0f,  1.0f, 1.0f },
    } };

    const std::array<ParamSpec, CombFx::numParams> combParams { {
        { "mode",      "Mode",        0.0f,    2.0f,   0.0f, 0.0f, 3, false },
        { "frequency", "Frequency",  20.0f, 5000.0f, 220.0f, 300.0f, 0, true, "Hz" },
        { "feedback",  "Feedback",    0.0f,   0.99f,   0.85f },
        { "damping",   "Damping",     0.0f,    1.0f,   0.2f },
        { "stereo",    "Stereo",      0.0f,    1.0f,   0.1f },
        { "mix",       "Mix",         0.0f,    1.0f,   0.6f },
    } };

    template <typename T>
    std::unique_ptr<Module> create (const juce::String& instanceId, const ModuleTypeInfo& info)
    {
        return std::make_unique<T> (instanceId, info);
    }

    // Male vowel formants (Hz) and relative gains for A, E, I, O, U.
    constexpr std::array<std::array<float, 3>, 5> vowelFreqs { {
        { 800.0f, 1150.0f, 2900.0f },
        { 350.0f, 2000.0f, 2800.0f },
        { 270.0f, 2140.0f, 2950.0f },
        { 450.0f,  800.0f, 2830.0f },
        { 325.0f,  700.0f, 2700.0f },
    } };
    constexpr std::array<std::array<float, 3>, 5> vowelGains { {
        { 1.0f, 0.50f, 0.25f },
        { 1.0f, 0.20f, 0.25f },
        { 1.0f, 0.25f, 0.06f },
        { 1.0f, 0.30f, 0.10f },
        { 1.0f, 0.10f, 0.03f },
    } };
}

const ModuleTypeInfo FilterFx::typeInfo { "filter", "Filter", ModuleKind::effect, filterParams, &create<FilterFx> };
const ModuleTypeInfo FormantFx::typeInfo { "formant", "Formant", ModuleKind::effect, formantParams, &create<FormantFx> };
const ModuleTypeInfo CombFx::typeInfo { "comb", "Comb", ModuleKind::effect, combParams, &create<CombFx> };

const juce::StringArray& FilterFx::getModeNames()
{
    static const juce::StringArray names { "LP 12", "HP 12", "BP", "Notch", "Peak", "LP 24", "HP 24" };
    return names;
}

// =============================================================================
void FilterFx::prepare (const EngineSpec&)
{
    for (auto& stage : stages)
        for (auto& f : stage)
            f.reset();
    previousCutoff = -1.0f;
}

void FilterFx::process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept
{
    const auto mode = (Mode) juce::jlimit (0, 6, juce::roundToInt (ctx.params[pMode]));
    const auto targetCutoff = juce::jlimit (20.0f, 20000.0f, ctx.params[pCutoff]);
    const auto damping = ZdfSvf::dampingFromResonance (ctx.params[pResonance]);
    const auto driveAmount = ctx.params[pDrive];
    const auto drive = 1.0f + driveAmount * 9.0f;
    const auto driveComp = 1.0f / std::tanh (drive);
    const auto mix = ctx.params[pMix];
    const auto twoStage = mode == Mode::lp24 || mode == Mode::hp24;
    const auto damping24 = twoStage ? juce::jmax (0.4f, damping) : damping;   // tame the double peak

    if (previousCutoff < 0.0f)
        previousCutoff = targetCutoff;

    // Exponential cutoff glide across the block; coefficients per sample.
    const auto numSamples = (int) block.getNumSamples();
    const auto numChannels = juce::jmin (2, (int) block.getNumChannels());
    const auto ratio = std::pow (targetCutoff / previousCutoff, 1.0f / (float) juce::jmax (1, numSamples));
    auto cutoff = previousCutoff;

    for (int i = 0; i < numSamples; ++i)
    {
        cutoff *= ratio;
        const auto g = (float) std::tan (juce::MathConstants<double>::pi
                                         * juce::jmin ((double) cutoff, ctx.sampleRate * 0.49) / ctx.sampleRate);

        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto* data = block.getChannelPointer ((size_t) ch);
            const auto dry = data[i];
            auto x = driveAmount > 0.0f ? std::tanh (dry * drive) * driveComp : dry;

            auto& s1 = stages[0][(size_t) ch];
            s1.setG (g, twoStage ? damping24 : damping);
            auto o = s1.process (x);

            float y = 0.0f;
            switch (mode)
            {
                case Mode::lp12:  y = o.low; break;
                case Mode::hp12:  y = o.high; break;
                case Mode::bp:    y = o.band; break;
                case Mode::notch: y = o.low + o.high; break;
                case Mode::peak:  y = o.low - o.high; break;
                case Mode::lp24:
                case Mode::hp24:
                {
                    auto& s2 = stages[1][(size_t) ch];
                    s2.setG (g, damping24);
                    const auto o2 = s2.process (mode == Mode::lp24 ? o.low : o.high);
                    y = mode == Mode::lp24 ? o2.low : o2.high;
                    break;
                }
            }

            data[i] = dry + (y - dry) * mix;
        }
    }

    previousCutoff = targetCutoff;
}

// =============================================================================
void FormantFx::prepare (const EngineSpec&)
{
    for (auto& band : bands)
        for (auto& f : band)
            f.reset();
}

void FormantFx::process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept
{
    const auto vowel = juce::jlimit (0.0f, 4.0f, ctx.params[pVowel]);
    const auto lower = juce::jmin (3, (int) vowel);
    const auto frac = vowel - (float) lower;
    const auto shift = std::exp2 (ctx.params[pShift] / 12.0f);
    const auto q = 2.0f + 18.0f * ctx.params[pResonance];
    const auto mix = ctx.params[pMix];

    std::array<float, 3> gains {};
    for (size_t f = 0; f < 3; ++f)
    {
        const auto freq = (vowelFreqs[(size_t) lower][f] * (1.0f - frac) + vowelFreqs[(size_t) lower + 1][f] * frac) * shift;
        gains[f] = vowelGains[(size_t) lower][f] * (1.0f - frac) + vowelGains[(size_t) lower + 1][f] * frac;
        for (auto& filter : bands[f])
            filter.setCoefficients (freq, ctx.sampleRate, 1.0f / q);
    }

    const auto makeup = std::sqrt (q) * 0.7f;
    const auto numChannels = juce::jmin ((size_t) 2, block.getNumChannels());

    for (size_t ch = 0; ch < numChannels; ++ch)
    {
        auto* data = block.getChannelPointer (ch);
        for (size_t i = 0; i < block.getNumSamples(); ++i)
        {
            const auto dry = data[i];
            float wet = 0.0f;
            for (size_t f = 0; f < 3; ++f)
                wet += bands[f][ch].process (dry).band * gains[f];
            data[i] = dry + (wet * makeup - dry) * mix;
        }
    }
}

// =============================================================================
void CombFx::prepare (const EngineSpec& spec)
{
    size = (int) (spec.sampleRate / 20.0) + 8;   // longest period: 20 Hz
    for (auto& line : lines)
        line.assign ((size_t) size, 0.0f);
    writeIndex = 0;
    dampState = {};
    previousDelay = { -1.0f, -1.0f };
}

float CombFx::readDelay (int channel, float delay) const noexcept
{
    // 4-point cubic (Catmull-Rom) interpolation.
    const auto& line = lines[(size_t) channel];
    const auto readPos = (float) writeIndex - delay;
    auto base = (int) std::floor (readPos);
    const auto t = readPos - (float) base;

    auto at = [&] (int offset)
    {
        auto index = (base + offset) % size;
        if (index < 0) index += size;
        return line[(size_t) index];
    };

    const auto y0 = at (-1), y1 = at (0), y2 = at (1), y3 = at (2);
    return y1 + 0.5f * t * (y2 - y0 + t * (2.0f * y0 - 5.0f * y1 + 4.0f * y2 - y3 + t * (3.0f * (y1 - y2) + y3 - y0)));
}

void CombFx::process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept
{
    if (size == 0)
        return;

    const auto mode = (Mode) juce::jlimit (0, 2, juce::roundToInt (ctx.params[pMode]));
    const auto frequency = juce::jlimit (20.0f, 5000.0f, ctx.params[pFrequency]);
    const auto feedback = juce::jlimit (0.0f, 0.99f, ctx.params[pFeedback]) * (mode == Mode::feedbackNegative ? -1.0f : 1.0f);
    const auto damping = ctx.params[pDamping] * 0.95f;
    const auto stereo = ctx.params[pStereo];
    const auto mix = ctx.params[pMix];
    const auto numSamples = (int) block.getNumSamples();
    const auto numChannels = juce::jmin (2, (int) block.getNumChannels());

    std::array<float, 2> target {};
    for (int ch = 0; ch < 2; ++ch)
    {
        const auto detune = std::exp2 ((ch == 0 ? -1.0f : 1.0f) * stereo * 0.25f);   // up to +-3 st
        target[(size_t) ch] = juce::jlimit (2.0f, (float) size - 4.0f, (float) ctx.sampleRate / (frequency * detune));
        if (previousDelay[(size_t) ch] < 0.0f)
            previousDelay[(size_t) ch] = target[(size_t) ch];
    }

    const auto inv = 1.0f / (float) juce::jmax (1, numSamples);
    // Normalise loudness so high feedback does not explode the level.
    const auto normaliser = mode == Mode::feedForward ? 0.5f : (1.0f - std::abs (feedback)) * 0.5f + 0.5f * (1.0f - std::abs (feedback) * 0.9f);

    for (int i = 0; i < numSamples; ++i)
    {
        for (int ch = 0; ch < 2; ++ch)
        {
            const auto delay = previousDelay[(size_t) ch] + (target[(size_t) ch] - previousDelay[(size_t) ch]) * (float) (i + 1) * inv;
            const auto input = ch < numChannels ? block.getSample (ch, i) : 0.0f;
            const auto delayed = readDelay (ch, delay);

            auto& damp = dampState[(size_t) ch];
            damp = delayed + (damp - delayed) * damping;   // one-pole low-pass in the loop

            float wet;
            if (mode == Mode::feedForward)
            {
                lines[(size_t) ch][(size_t) writeIndex] = input;
                wet = input + damp;
            }
            else
            {
                const auto fed = input + feedback * damp;
                lines[(size_t) ch][(size_t) writeIndex] = std::isfinite (fed) ? juce::jlimit (-8.0f, 8.0f, fed) : 0.0f;
                wet = fed;
            }

            if (ch < numChannels)
                block.setSample (ch, i, input + (wet * normaliser - input) * mix);
        }

        writeIndex = (writeIndex + 1) % size;
    }

    previousDelay = target;
}
} // namespace grim
