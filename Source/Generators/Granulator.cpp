#include "Generators/Granulator.h"
#include "Core/ResourceLibrary.h"

namespace grim
{
namespace
{
    const std::array<ParamSpec, Granulator::numParams> granularParams { {
        { "position",    "Position",     0.0f,    1.0f,   0.2f },
        { "scan",        "Scan",        -2.0f,    2.0f,   0.0f, 0.0f, 0, true, "x" },
        { "spray",       "Spray",        0.0f,    1.0f,   0.05f },
        { "size",        "Grain Size",   5.0f, 1000.0f,  80.0f, 80.0f, 0, true, "ms" },
        { "density",     "Density",      1.0f,  200.0f,  30.0f, 30.0f, 0, true, "/s" },
        { "pitch",       "Pitch",      -24.0f,   24.0f,   0.0f, 0.0f, 0, true, "st" },
        { "pitchRandom", "Pitch Rand",   0.0f,   12.0f,   0.0f, 0.0f, 0, true, "st" },
        { "window",      "Window",       0.0f,    2.0f,   0.0f, 0.0f, 3, false },
        { "spread",      "Stereo",       0.0f,    1.0f,   0.5f },
        { "keyTrack",    "Key Track",    0.0f,    1.0f,   1.0f, 0.0f, 2, false },
        { "level",       "Level",        0.0f,    1.0f,   0.8f },
        GRIM_CROSSMOD_PARAM_SPECS,
    } };

    std::unique_ptr<Module> createGranulator (const juce::String& instanceId, const ModuleTypeInfo& info)
    {
        return std::make_unique<Granulator> (instanceId, info);
    }
}

const ModuleTypeInfo Granulator::typeInfo { "granular", "Granulator", ModuleKind::generator, granularParams,
                                            &createGranulator, false, "builtin:Vox Growl" };

Granulator::Granulator (const juce::String& instanceId, const ModuleTypeInfo& typeInfoToUse)
    : GeneratorModule (instanceId, typeInfoToUse) {}

std::unique_ptr<Resource> Granulator::applyResource (const juce::String& key)
{
    if (key == sample.getKey() && sample.get() != nullptr)
        return nullptr;

    return sample.swap (ResourceLibrary::loadSample (key));
}

juce::StringArray Granulator::getBuiltInResourceNames() const
{
    return ResourceLibrary::getBuiltInSamples();
}

void Granulator::prepare (const EngineSpec&)
{
    for (size_t v = 0; v < voices.size(); ++v)
    {
        voices[v] = VoiceState {};
        voices[v].random.seed ((uint32_t) (getId().hashCode() + (int) v * 7919));
    }

    if (sample.get() == nullptr)
        sample.swap (ResourceLibrary::loadSample (typeInfo.defaultResource));
}

void Granulator::startVoice (int voiceIndex, int, float, bool legato) noexcept
{
    if (legato)
        return;

    auto& v = voices[(size_t) voiceIndex];
    for (auto& g : v.grains)
        g.active = false;

    v.playhead = 0.0;   // scan offset from the (modulatable) position
    v.untilNextGrain = 0.0;   // first grain immediately: tight transients
}

float Granulator::window (Window shape, float x) noexcept
{
    x = juce::jlimit (0.0f, 1.0f, x);
    switch (shape)
    {
        case Window::hann:
            return 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * x);

        case Window::tukey:
        {
            constexpr float alpha = 0.5f;   // 25 % cosine taper on each side
            if (x < alpha * 0.5f)
                return 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * x / alpha);
            if (x > 1.0f - alpha * 0.5f)
                return 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (1.0f - x) / alpha);
            return 1.0f;
        }

        case Window::gaussian:
        {
            const auto d = (x - 0.5f) / 0.16f;
            return std::exp (-0.5f * d * d);
        }
    }
    return 0.0f;
}

void Granulator::renderVoice (const VoiceRenderContext& ctx, float* left, float* right) noexcept
{
    juce::FloatVectorOperations::clear (left, ctx.numSamples);
    juce::FloatVectorOperations::clear (right, ctx.numSamples);

    const auto* src = sample.get();
    if (src == nullptr || src->audio.getNumSamples() < 2)
        return;

    auto& v = voices[(size_t) ctx.voiceIndex];
    const auto* params = ctx.params;
    const auto sourceLength = src->audio.getNumSamples();
    const auto sourceChannels = src->audio.getNumChannels();
    const auto* srcL = src->audio.getReadPointer (0);
    const auto* srcR = src->audio.getReadPointer (sourceChannels > 1 ? 1 : 0);

    const auto sizeSamples = juce::jmax (16, (int) (params[pSize] * 0.001f * (float) ctx.sampleRate));
    const auto density = juce::jmax (0.1f, params[pDensity]);
    const auto grainInterval = ctx.sampleRate / (double) density;
    const auto spray = params[pSpray];
    const auto shape = (Window) juce::jlimit (0, 2, juce::roundToInt (params[pWindow]));
    const auto spread = params[pSpread];
    const auto keyTrack = juce::roundToInt (params[pKeyTrack]) != 0;
    const auto baseSemitones = params[pPitch] + (keyTrack ? noteFromFrequency (ctx.frequencyHz) - 60.0f : 0.0f);
    const auto pitchRandom = params[pPitchRandom];
    const auto rateScale = src->sampleRate / ctx.sampleRate;
    const auto xmod = CrossMod::resolve (ctx, params[pXmodSource], params[pXmodType], params[pXmodAmount]);

    // Overlap compensation: keeps loudness steady as density x size changes.
    const auto overlap = juce::jmax (1.0f, density * (float) sizeSamples / (float) ctx.sampleRate);
    const auto gain = params[pLevel] / std::sqrt (overlap);

    // Scan moves the play position in "x realtime" while the note is held.
    const auto basePosition = (double) params[pPosition];
    const auto scanPerSample = (double) params[pScan] * rateScale / (double) sourceLength;

    for (int i = 0; i < ctx.numSamples; ++i)
    {
        // ---- schedule ---------------------------------------------------------
        v.untilNextGrain -= 1.0;
        if (v.untilNextGrain <= 0.0)
        {
            v.untilNextGrain += grainInterval * (1.0 + 0.3 * (double) v.random.nextBipolar() * spray);

            for (auto& g : v.grains)
            {
                if (g.active)
                    continue;

                const auto startNorm = wrapPhase (basePosition + v.playhead
                                                  + (double) (spray * v.random.nextBipolar() * 0.5f));
                const auto semis = baseSemitones + pitchRandom * v.random.nextBipolar();
                const auto pan = spread * v.random.nextBipolar();
                const auto [gl, gr] = panGains (pan);

                g.active = true;
                g.position = startNorm * (double) (sourceLength - 1);
                g.increment = rateScale * std::exp2 ((double) semis / 12.0);
                g.age = 0;
                g.length = sizeSamples;
                g.gainL = gl * juce::MathConstants<float>::sqrt2;
                g.gainR = gr * juce::MathConstants<float>::sqrt2;
                break;
            }
        }

        // ---- render grains --------------------------------------------------------
        const auto fm = xmod.isActive() ? (double) xmod.fmMultiplier (i) : 1.0;
        float outL = 0.0f, outR = 0.0f;

        for (auto& g : v.grains)
        {
            if (! g.active)
                continue;

            const auto w = window (shape, (float) g.age / (float) g.length);
            auto pos = g.position;
            pos -= std::floor (pos / (double) sourceLength) * (double) sourceLength;   // wrap, both directions
            const auto i0 = (int) pos;
            const auto i1 = (i0 + 1) % sourceLength;
            const auto frac = (float) (pos - (double) i0);

            const auto l = srcL[i0] + (srcL[i1] - srcL[i0]) * frac;
            const auto r = srcR[i0] + (srcR[i1] - srcR[i0]) * frac;
            outL += l * w * g.gainL;
            outR += r * w * g.gainR;

            g.position += g.increment * fm;
            if (++g.age >= g.length)
                g.active = false;
        }

        const auto am = xmod.isActive() ? xmod.amGain (i) : 1.0f;
        left[i] = outL * gain * am;
        right[i] = outR * gain * am;

        v.playhead = wrapPhase (v.playhead + scanPerSample);
    }

    displayPosition.store ((float) wrapPhase (basePosition + v.playhead), std::memory_order_relaxed);
}
} // namespace grim
