#include "Generators/PrimitiveOscillator.h"
#include <cmath>

namespace grim
{
namespace
{
    const std::array<ParamSpec, PrimitiveOscillator::numParams> primitiveParams { {
        { "wave",      "Wave",        0.0f,   3.0f,   1.0f, 0.0f, 4 },
        { "level",     "Level",       0.0f,   1.0f,   0.8f },
        { "pan",       "Pan",        -1.0f,   1.0f,   0.0f },
        { "coarse",    "Coarse",    -48.0f,  48.0f,   0.0f, 0.0f, 0, true, "st" },
        { "fine",      "Fine",     -100.0f, 100.0f,   0.0f, 0.0f, 0, true, "ct" },
        { "phase",     "Start Phase", 0.0f,   1.0f,   0.0f, 0.0f, 0, false },
        { "subLevel",  "Sub Level",   0.0f,   1.0f,   0.0f },
        { "subOctave", "Sub Octave",  0.0f,   1.0f,   0.0f, 0.0f, 2, false },   // -1 / -2 octaves
        { "subWave",   "Sub Wave",    0.0f,   1.0f,   0.0f, 0.0f, 2, false },   // sine / square
        GRIM_CROSSMOD_PARAM_SPECS,
    } };

    std::unique_ptr<Module> createPrimitive (const juce::String& instanceId, const ModuleTypeInfo& info)
    {
        return std::make_unique<PrimitiveOscillator> (instanceId, info);
    }
}

const ModuleTypeInfo PrimitiveOscillator::typeInfo { "primitive", "Primitive Osc", ModuleKind::generator,
                                                     primitiveParams, &createPrimitive };

PrimitiveOscillator::PrimitiveOscillator (const juce::String& instanceId, const ModuleTypeInfo& typeInfoToUse)
    : GeneratorModule (instanceId, typeInfoToUse) {}

void PrimitiveOscillator::prepare (const EngineSpec&)
{
    phase.fill (0.0);
    subPhase.fill (0.0);
    previousLevel.fill (-1.0f);
    previousSub.fill (-1.0f);
}

void PrimitiveOscillator::startVoice (int voiceIndex, int, float, bool legato) noexcept
{
    if (legato)
        return;

    const auto& p = getParams();
    const auto start = (double) p.toPlain (pStartPhase, p.getBaseNormalised (pStartPhase));
    phase[(size_t) voiceIndex] = start;
    subPhase[(size_t) voiceIndex] = start;
    previousLevel[(size_t) voiceIndex] = -1.0f;   // first block jumps instead of ramping
    previousSub[(size_t) voiceIndex] = -1.0f;
}

float PrimitiveOscillator::polyBlep (float t, float dt) noexcept
{
    if (t < dt)
    {
        t /= dt;
        return t + t - t * t - 1.0f;
    }

    if (t > 1.0f - dt)
    {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }

    return 0.0f;
}

float PrimitiveOscillator::waveSample (Wave wave, float t, float dt) noexcept
{
    switch (wave)
    {
        case Wave::sine:
            return std::sin (juce::MathConstants<float>::twoPi * t);

        case Wave::saw:
            return 2.0f * t - 1.0f - polyBlep (t, dt);

        case Wave::square:
        {
            const auto t2 = wrapPhase (t + 0.5f);
            return (t < 0.5f ? 1.0f : -1.0f) + polyBlep (t, dt) - polyBlep (t2, dt);
        }

        case Wave::triangle:
            // 12 dB/oct harmonic roll-off; the oversampled bus keeps residue inaudible.
            return 1.0f - 4.0f * std::abs (t - 0.5f);
    }

    return 0.0f;
}

void PrimitiveOscillator::renderVoice (const VoiceRenderContext& ctx, float* left, float* right) noexcept
{
    const auto v = (size_t) ctx.voiceIndex;
    const auto wave = (Wave) juce::jlimit (0, 3, juce::roundToInt (ctx.params[pWave]));
    const auto semitones = ctx.params[pCoarse] + ctx.params[pFine] * 0.01f;
    const auto frequency = juce::jmin ((double) ctx.frequencyHz * std::exp2 ((double) semitones / 12.0),
                                       ctx.sampleRate * 0.45);
    const auto increment = frequency / ctx.sampleRate;

    const auto subDivider = juce::roundToInt (ctx.params[pSubOctave]) == 0 ? 2.0 : 4.0;
    const auto subIncrement = increment / subDivider;
    const auto subWave = juce::roundToInt (ctx.params[pSubWave]) == 0 ? Wave::sine : Wave::square;

    const auto xmod = CrossMod::resolve (ctx, ctx.params[pXmodSource], ctx.params[pXmodType], ctx.params[pXmodAmount]);

    // Level / sub level ramp across the control block (no zipper noise).
    const auto targetLevel = juce::jlimit (0.0f, 1.0f, ctx.params[pLevel]);
    const auto targetSub = juce::jlimit (0.0f, 1.0f, ctx.params[pSubLevel]);
    auto& level = previousLevel[v];
    auto& sub = previousSub[v];
    if (level < 0.0f) level = targetLevel;
    if (sub < 0.0f)   sub = targetSub;

    const auto inv = 1.0f / (float) juce::jmax (1, ctx.numSamples);
    const auto levelStep = (targetLevel - level) * inv;
    const auto subStep = (targetSub - sub) * inv;
    const auto [gainL, gainR] = panGains (ctx.params[pPan]);

    auto ph = phase[v];
    auto sph = subPhase[v];

    for (int i = 0; i < ctx.numSamples; ++i)
    {
        auto inc = increment;
        auto readPhase = ph;

        if (xmod.isActive())
        {
            inc *= (double) xmod.fmMultiplier (i);
            readPhase = wrapPhase (ph + (double) xmod.pmOffset (i));
        }

        const auto dt = (float) juce::jlimit (1.0e-6, 0.5, std::abs (inc));
        auto sample = waveSample (wave, (float) readPhase, dt);

        level += levelStep;
        sub += subStep;

        if (sub > 0.0f)
            sample = sample * level + waveSample (subWave, (float) sph, (float) subIncrement) * sub;
        else
            sample *= level;

        if (xmod.isActive())
            sample *= xmod.amGain (i);

        left[i] = sample * gainL;
        right[i] = sample * gainR;

        ph = wrapPhase (ph + inc);
        sph = wrapPhase (sph + subIncrement);
    }

    level = targetLevel;
    sub = targetSub;
    phase[v] = ph;
    subPhase[v] = sph;
}
} // namespace grim
