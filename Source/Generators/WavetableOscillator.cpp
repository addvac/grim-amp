#include "Generators/WavetableOscillator.h"
#include "Core/ResourceLibrary.h"

namespace grim
{
namespace
{
    const std::array<ParamSpec, WavetableOscillator::numParams> wavetableParams { {
        { "position",    "Position",     0.0f,   1.0f,   0.0f },
        { "warpMode",    "Warp",         0.0f,   5.0f,   0.0f, 0.0f, 6, false },
        { "warpAmount",  "Warp Amount",  0.0f,   1.0f,   0.0f },
        { "level",       "Level",        0.0f,   1.0f,   0.8f },
        { "pan",         "Pan",         -1.0f,   1.0f,   0.0f },
        { "coarse",      "Coarse",     -48.0f,  48.0f,   0.0f, 0.0f, 0, true, "st" },
        { "fine",        "Fine",      -100.0f, 100.0f,   0.0f, 0.0f, 0, true, "ct" },
        { "unison",      "Unison",       0.0f,   7.0f,   0.0f, 0.0f, 8, false },   // 1..8 voices
        { "detune",      "Detune",       0.0f,   1.0f,   0.2f },
        { "spread",      "Stereo",       0.0f,   1.0f,   0.8f },
        { "phase",       "Phase",        0.0f,   1.0f,   0.0f, 0.0f, 0, false },
        { "phaseRandom", "Phase Rand",   0.0f,   1.0f,   0.0f, 0.0f, 0, false },
        GRIM_CROSSMOD_PARAM_SPECS,
    } };

    std::unique_ptr<Module> createWavetable (const juce::String& instanceId, const ModuleTypeInfo& info)
    {
        return std::make_unique<WavetableOscillator> (instanceId, info);
    }

    inline float readFrame (const float* frame, float phase) noexcept
    {
        const auto pos = phase * (float) WavetableData::frameSize;
        const auto i = juce::jmin ((int) pos, WavetableData::frameSize - 1);
        const auto frac = pos - (float) i;
        return frame[i] + (frame[i + 1] - frame[i]) * frac;
    }
}

const ModuleTypeInfo WavetableOscillator::typeInfo { "wavetable", "Wavetable Osc", ModuleKind::generator,
                                                     wavetableParams, &createWavetable, false,
                                                     "builtin:Basic Shapes" };

const juce::StringArray& WavetableOscillator::getWarpNames()
{
    static const juce::StringArray names { "None", "FM (Self)", "Phase Dist", "Bend", "Sync", "PWM" };
    return names;
}

WavetableOscillator::WavetableOscillator (const juce::String& instanceId, const ModuleTypeInfo& typeInfoToUse)
    : GeneratorModule (instanceId, typeInfoToUse)
{
    random.seed ((uint32_t) instanceId.hashCode());
}

std::unique_ptr<Resource> WavetableOscillator::applyResource (const juce::String& key)
{
    if (key == table.getKey() && table.get() != nullptr)
        return nullptr;

    return table.swap (ResourceLibrary::loadWavetable (key));
}

juce::StringArray WavetableOscillator::getBuiltInResourceNames() const
{
    return ResourceLibrary::getBuiltInWavetables();
}

void WavetableOscillator::prepare (const EngineSpec&)
{
    for (auto& v : voices)
        v = VoiceState {};

    if (table.get() == nullptr)
        table.swap (ResourceLibrary::loadWavetable (typeInfo.defaultResource));
}

void WavetableOscillator::startVoice (int voiceIndex, int, float, bool legato) noexcept
{
    if (legato)
        return;

    const auto& p = getParams();
    const auto start = p.toPlain (pPhase, p.getBaseNormalised (pPhase));
    const auto randomAmount = p.toPlain (pPhaseRandom, p.getBaseNormalised (pPhaseRandom));
    auto& v = voices[(size_t) voiceIndex];

    for (auto& ph : v.phase)
        ph = wrapPhase ((double) (start + randomAmount * random.nextFloat()));

    v.previousPosition = -1.0f;
    v.previousLevel = -1.0f;
}

float WavetableOscillator::warpPhase (Warp warp, float p, float a) noexcept
{
    switch (warp)
    {
        case Warp::none:
        case Warp::fm:
            return p;

        case Warp::phaseDistortion:
        {
            // Casio-style: the first half of the cycle is squeezed into [0, d).
            const auto d = 0.5f - 0.49f * a;
            return p < d ? 0.5f * p / d : 0.5f + 0.5f * (p - d) / (1.0f - d);
        }

        case Warp::bend:
        {
            // Symmetric bend around the cycle centre; amount 0.5 = neutral.
            const auto x = 2.0f * p - 1.0f;
            const auto exponent = std::exp ((a * 2.0f - 1.0f) * 2.0f);
            const auto bent = std::copysign (std::pow (std::abs (x), exponent), x);
            return 0.5f * (bent + 1.0f);
        }

        case Warp::sync:
            return wrapPhase (p * (1.0f + a * 7.0f));

        case Warp::pwm:
        {
            const auto w = 1.0f - 0.95f * a;
            return p < w ? p / w : -1.0f;
        }
    }

    return p;
}

float WavetableOscillator::warpBandwidth (Warp warp, float a) noexcept
{
    switch (warp)
    {
        case Warp::none:            return 1.0f;
        case Warp::fm:              return 1.0f + 4.0f * a;
        case Warp::phaseDistortion: return 0.5f / (0.5f - 0.49f * a);
        case Warp::bend:            return 1.0f + 2.0f * std::abs (a * 2.0f - 1.0f);
        case Warp::sync:            return 1.0f + 7.0f * a;
        case Warp::pwm:             return 1.0f / (1.0f - 0.95f * a);
    }
    return 1.0f;
}

void WavetableOscillator::renderVoice (const VoiceRenderContext& ctx, float* left, float* right) noexcept
{
    const auto* wt = table.get();
    if (wt == nullptr || wt->numFrames == 0)
    {
        juce::FloatVectorOperations::clear (left, ctx.numSamples);
        juce::FloatVectorOperations::clear (right, ctx.numSamples);
        return;
    }

    auto& v = voices[(size_t) ctx.voiceIndex];
    const auto* params = ctx.params;

    const auto warp = (Warp) juce::jlimit (0, 5, juce::roundToInt (params[pWarpMode]));
    const auto warpAmount = juce::jlimit (0.0f, 1.0f, params[pWarpAmount]);
    const auto unison = juce::jlimit (1, maxUnison, juce::roundToInt (params[pUnison]) + 1);
    const auto detune = params[pDetune];
    const auto spread = params[pSpread];
    const auto semitones = params[pCoarse] + params[pFine] * 0.01f;
    const auto baseFrequency = (double) ctx.frequencyHz * std::exp2 ((double) semitones / 12.0);
    const auto xmod = CrossMod::resolve (ctx, params[pXmodSource], params[pXmodType], params[pXmodAmount]);

    // Mip level from the widest unison voice and the warp's harmonic expansion.
    const auto maxDetuneRatio = std::exp2 ((double) detune * 0.5 / 12.0);
    const auto bandwidth = baseFrequency * maxDetuneRatio * (double) warpBandwidth (warp, warpAmount)
                         * (xmod.isActive() && xmod.type != CrossModType::am ? 1.0 + 4.0 * xmod.amount : 1.0);
    const auto mip = WavetableData::mipFor (bandwidth, ctx.sampleRate);

    // Frame morph, ramped across the block.
    const auto targetPosition = juce::jlimit (0.0f, 1.0f, params[pPosition]);
    if (v.previousPosition < 0.0f) v.previousPosition = targetPosition;
    const auto targetLevel = juce::jlimit (0.0f, 1.0f, params[pLevel]);
    if (v.previousLevel < 0.0f) v.previousLevel = targetLevel;

    const auto inv = 1.0f / (float) juce::jmax (1, ctx.numSamples);
    const auto positionStep = (targetPosition - v.previousPosition) * inv;
    const auto levelStep = (targetLevel - v.previousLevel) * inv;

    // Unison layout: symmetric detune and stereo spread, equal-power normalised.
    std::array<double, maxUnison> increments {};
    std::array<float, maxUnison> gainsL {}, gainsR {};
    const auto [panL, panR] = panGains (params[pPan]);
    const auto norm = 1.0f / std::sqrt ((float) unison);

    for (int u = 0; u < unison; ++u)
    {
        const auto offset = unison == 1 ? 0.0f : ((float) u / (float) (unison - 1)) * 2.0f - 1.0f;   // -1..1
        increments[(size_t) u] = juce::jmin (baseFrequency * std::exp2 ((double) (offset * detune * 0.5f) / 12.0),
                                             ctx.sampleRate * 0.45) / ctx.sampleRate;
        const auto [l, r] = panGains (offset * spread);
        gainsL[(size_t) u] = l * panL * norm * juce::MathConstants<float>::sqrt2;
        gainsR[(size_t) u] = r * panR * norm * juce::MathConstants<float>::sqrt2;
    }

    auto position = v.previousPosition;
    auto level = v.previousLevel;
    const auto lastFrame = wt->numFrames - 1;

    for (int i = 0; i < ctx.numSamples; ++i)
    {
        position += positionStep;
        level += levelStep;

        const auto framePos = position * (float) lastFrame;
        const auto frameA = juce::jlimit (0, lastFrame, (int) framePos);
        const auto frameB = juce::jmin (frameA + 1, lastFrame);
        const auto frameMix = framePos - (float) frameA;
        const auto* tableA = wt->get (frameA, mip);
        const auto* tableB = wt->get (frameB, mip);

        const auto fm = xmod.isActive() ? xmod.fmMultiplier (i) : 1.0f;
        const auto pm = xmod.isActive() ? xmod.pmOffset (i) : 0.0f;
        const auto am = xmod.isActive() ? xmod.amGain (i) : 1.0f;

        float outL = 0.0f, outR = 0.0f;

        for (int u = 0; u < unison; ++u)
        {
            auto& ph = v.phase[(size_t) u];
            auto readPhase = wrapPhase ((float) ph + pm);

            if (warp == Warp::fm)
                readPhase = wrapPhase (readPhase + warpAmount * 0.5f * std::sin (juce::MathConstants<float>::twoPi * readPhase));
            else
                readPhase = warpPhase (warp, readPhase, warpAmount);

            if (readPhase >= 0.0f)
            {
                const auto a = readFrame (tableA, readPhase);
                const auto b = readFrame (tableB, readPhase);
                const auto s = a + (b - a) * frameMix;
                outL += s * gainsL[(size_t) u];
                outR += s * gainsR[(size_t) u];
            }

            ph = wrapPhase (ph + increments[(size_t) u] * (double) fm);
        }

        left[i] = outL * level * am;
        right[i] = outR * level * am;
    }

    v.previousPosition = targetPosition;
    v.previousLevel = targetLevel;
}
} // namespace grim
