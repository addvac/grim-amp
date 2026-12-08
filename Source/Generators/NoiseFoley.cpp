#include "Generators/NoiseFoley.h"
#include "Core/ResourceLibrary.h"

namespace grim
{
namespace
{
    const std::array<ParamSpec, NoiseFoley::numParams> noiseParams { {
        { "type",     "Type",        0.0f,    5.0f,   0.0f, 0.0f, 6, false },
        { "level",    "Level",       0.0f,    1.0f,   0.5f },
        { "pan",      "Pan",        -1.0f,    1.0f,   0.0f },
        { "tone",     "Tone",       -1.0f,    1.0f,   0.0f },
        { "decay",    "Decay",       0.0f, 2000.0f,   0.0f, 150.0f, 0, true, "ms" },
        { "start",    "Start",       0.0f,    1.0f,   0.0f },
        { "keyTrack", "Key Track",   0.0f,    1.0f,   0.0f, 0.0f, 2, false },
        { "pitch",    "Pitch",     -24.0f,   24.0f,   0.0f, 0.0f, 0, true, "st" },
        { "width",    "Width",       0.0f,    1.0f,   1.0f },
        GRIM_CROSSMOD_PARAM_SPECS,
    } };

    // TR-808 cymbal oscillator frequencies (Hz), scaled by key tracking.
    constexpr std::array<double, 6> metalFrequencies { 205.3, 304.4, 369.6, 522.7, 540.0, 800.0 };

    std::unique_ptr<Module> createNoise (const juce::String& instanceId, const ModuleTypeInfo& info)
    {
        return std::make_unique<NoiseFoley> (instanceId, info);
    }
}

const ModuleTypeInfo NoiseFoley::typeInfo { "noise", "Noise / Foley", ModuleKind::generator, noiseParams,
                                            &createNoise, false, "builtin:Metal Foley" };

const juce::StringArray& NoiseFoley::getTypeNames()
{
    static const juce::StringArray names { "White", "Pink", "Brown", "Metallic", "Crackle", "Sample" };
    return names;
}

NoiseFoley::NoiseFoley (const juce::String& instanceId, const ModuleTypeInfo& typeInfoToUse)
    : GeneratorModule (instanceId, typeInfoToUse) {}

std::unique_ptr<Resource> NoiseFoley::applyResource (const juce::String& key)
{
    if (key == sample.getKey() && sample.get() != nullptr)
        return nullptr;

    return sample.swap (ResourceLibrary::loadSample (key));
}

juce::StringArray NoiseFoley::getBuiltInResourceNames() const
{
    return ResourceLibrary::getBuiltInSamples();
}

void NoiseFoley::prepare (const EngineSpec&)
{
    for (size_t v = 0; v < voices.size(); ++v)
    {
        voices[v] = VoiceState {};
        voices[v].random.seed ((uint32_t) (getId().hashCode() * 31 + (int) v + 1));
    }

    if (sample.get() == nullptr)
        sample.swap (ResourceLibrary::loadSample (typeInfo.defaultResource));
}

void NoiseFoley::startVoice (int voiceIndex, int, float, bool legato) noexcept
{
    if (legato)
        return;

    auto& v = voices[(size_t) voiceIndex];
    const auto& p = getParams();
    v.envelope = 1.0f;
    v.metalPhase.fill (0.0);

    if (const auto* src = sample.get())
        v.samplePosition = (double) p.toPlain (pStart, p.getBaseNormalised (pStart)) * (double) (src->audio.getNumSamples() - 1);
}

float NoiseFoley::noiseSample (Type type, VoiceState& v, Channel& c, int, float metal) noexcept
{
    const auto white = v.random.nextBipolar();

    switch (type)
    {
        case Type::white:
            return white;

        case Type::pink:
        {
            auto& b = c.pink;
            b[0] = 0.99886f * b[0] + white * 0.0555179f;
            b[1] = 0.99332f * b[1] + white * 0.0750759f;
            b[2] = 0.96900f * b[2] + white * 0.1538520f;
            b[3] = 0.86650f * b[3] + white * 0.3104856f;
            b[4] = 0.55000f * b[4] + white * 0.5329522f;
            b[5] = -0.7616f * b[5] - white * 0.0168980f;
            const auto pink = b[0] + b[1] + b[2] + b[3] + b[4] + b[5] + b[6] + white * 0.5362f;
            b[6] = white * 0.115926f;
            return pink * 0.11f;
        }

        case Type::brown:
            c.brown = (c.brown + 0.02f * white) * 0.998f;
            return c.brown * 3.5f;

        case Type::metallic:
            return metal;

        case Type::crackle:
        {
            // Sparse impulses (~2 % of samples) with random sign and height.
            const auto r = v.random.nextFloat();
            return r < 0.02f ? white * (0.5f + 0.5f * v.random.nextFloat()) * 2.0f : 0.0f;
        }

        case Type::sample:
            return 0.0f;
    }

    return 0.0f;
}

void NoiseFoley::renderVoice (const VoiceRenderContext& ctx, float* left, float* right) noexcept
{
    auto& v = voices[(size_t) ctx.voiceIndex];
    const auto* params = ctx.params;
    const auto type = (Type) juce::jlimit (0, 5, juce::roundToInt (params[pType]));
    const auto level = params[pLevel];
    const auto tone = juce::jlimit (-1.0f, 1.0f, params[pTone]);
    const auto decayMs = params[pDecay];
    const auto width = params[pWidth];
    const auto keyTrack = juce::roundToInt (params[pKeyTrack]) != 0;
    const auto semis = params[pPitch] + (keyTrack ? noteFromFrequency (ctx.frequencyHz) - 60.0f : 0.0f);
    const auto pitchRatio = std::exp2 ((double) semis / 12.0);
    const auto [panL, panR] = panGains (params[pPan]);
    const auto xmod = CrossMod::resolve (ctx, params[pXmodSource], params[pXmodType], params[pXmodAmount]);

    // Transient envelope: exponential decay to -60 dB in `decay` ms.
    const auto envCoeff = decayMs > 0.5f ? (float) std::exp (std::log (0.001) / (decayMs * 0.001 * ctx.sampleRate)) : 1.0f;

    // Tilt: one-pole split at ~1 kHz; negative = darker, positive = brighter.
    const auto tiltCoeff = (float) (1.0 - std::exp (-juce::MathConstants<double>::twoPi * 1000.0 / ctx.sampleRate));
    const auto lowGain = 1.0f - juce::jmax (0.0f, tone);
    const auto highGain = 1.0f + juce::jmin (0.0f, tone);

    const auto* src = sample.get();
    const auto haveSample = type == Type::sample && src != nullptr && src->audio.getNumSamples() > 1;
    const auto sampleIncrement = haveSample ? pitchRatio * src->sampleRate / ctx.sampleRate : 0.0;

    for (int i = 0; i < ctx.numSamples; ++i)
    {
        float metal = 0.0f;
        if (type == Type::metallic)
        {
            std::array<float, 6> sq {};
            for (size_t k = 0; k < 6; ++k)
            {
                sq[k] = v.metalPhase[k] < 0.5 ? 1.0f : -1.0f;
                v.metalPhase[k] = wrapPhase (v.metalPhase[k] + metalFrequencies[k] * pitchRatio * 4.0 / ctx.sampleRate);
            }
            metal = (sq[0] * sq[1] + sq[2] * sq[3] + sq[4] * sq[5]) * 0.3f;
        }

        float raw[2] {};
        if (haveSample)
        {
            const auto length = src->audio.getNumSamples();
            if (v.samplePosition < (double) (length - 1))
            {
                const auto i0 = (int) v.samplePosition;
                const auto frac = (float) (v.samplePosition - (double) i0);
                for (int ch = 0; ch < 2; ++ch)
                {
                    const auto* d = src->audio.getReadPointer (juce::jmin (ch, src->audio.getNumChannels() - 1));
                    raw[ch] = d[i0] + (d[i0 + 1] - d[i0]) * frac;
                }
                v.samplePosition += sampleIncrement * (xmod.isActive() ? (double) xmod.fmMultiplier (i) : 1.0);
            }
        }
        else
        {
            raw[0] = noiseSample (type, v, v.ch[0], 0, metal);
            raw[1] = type == Type::metallic ? metal : noiseSample (type, v, v.ch[1], 1, metal);
        }

        // Stereo width: blend each side toward the mid signal.
        const auto mid = 0.5f * (raw[0] + raw[1]);
        float out[2] { mid + (raw[0] - mid) * width, mid + (raw[1] - mid) * width };

        for (int ch = 0; ch < 2; ++ch)
        {
            auto& low = v.ch[(size_t) ch].tiltLow;
            low += tiltCoeff * (out[ch] - low);
            out[ch] = low * lowGain + (out[ch] - low) * highGain;
        }

        const auto gain = level * v.envelope * (xmod.isActive() ? xmod.amGain (i) : 1.0f);
        v.envelope *= envCoeff;

        left[i] = out[0] * gain * panL * juce::MathConstants<float>::sqrt2;
        right[i] = out[1] * gain * panR * juce::MathConstants<float>::sqrt2;
    }
}
} // namespace grim
