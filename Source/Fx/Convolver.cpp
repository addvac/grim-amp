#include "Fx/Convolver.h"
#include "Core/ResourceLibrary.h"

namespace grim
{
namespace
{
    const std::array<ParamSpec, ConvolverFx::numParams> convolverParams { {
        { "predelay", "Pre-Delay",   0.0f,   250.0f,     0.0f, 40.0f, 0, true, "ms" },
        { "lowCut",   "Low Cut",    20.0f,  2000.0f,    20.0f, 200.0f, 0, true, "Hz" },
        { "highCut",  "High Cut", 1000.0f, 20000.0f, 20000.0f, 6000.0f, 0, true, "Hz" },
        { "output",   "Output",    -24.0f,    12.0f,     0.0f, 0.0f, 0, true, "dB" },
        { "mix",      "Mix",         0.0f,     1.0f,     0.35f },
    } };

    std::unique_ptr<Module> createConvolver (const juce::String& instanceId, const ModuleTypeInfo& info)
    {
        return std::make_unique<ConvolverFx> (instanceId, info);
    }
}

const ModuleTypeInfo ConvolverFx::typeInfo { "convolver", "Convolver", ModuleKind::effect, convolverParams,
                                             &createConvolver, false, "builtin:Metal Plate" };

ConvolverFx::ConvolverFx (const juce::String& instanceId, const ModuleTypeInfo& typeInfoToUse)
    : EffectModule (instanceId, typeInfoToUse) {}

void ConvolverFx::loadCurrentImpulse()
{
    auto ir = ResourceLibrary::loadImpulse (impulseKey);
    const auto stereo = ir->audio.getNumChannels() > 1;
    // Convolution copies the buffer and swaps it in on its own background thread.
    convolution.loadImpulseResponse (std::move (ir->audio), ir->sampleRate,
                                     stereo ? juce::dsp::Convolution::Stereo::yes : juce::dsp::Convolution::Stereo::no,
                                     juce::dsp::Convolution::Trim::yes, juce::dsp::Convolution::Normalise::yes);
}

std::unique_ptr<Resource> ConvolverFx::applyResource (const juce::String& key)
{
    if (key == impulseKey)
        return nullptr;

    impulseKey = key;
    if (prepared)
        loadCurrentImpulse();
    return nullptr;   // Convolution owns its copy; nothing to retire
}

juce::StringArray ConvolverFx::getBuiltInResourceNames() const
{
    return ResourceLibrary::getBuiltInImpulses();
}

void ConvolverFx::prepare (const EngineSpec& spec)
{
    convolution.prepare ({ spec.sampleRate, (juce::uint32) kControlBlockSize, 2 });
    prepared = true;
    if (impulseKey.isEmpty())
        impulseKey = typeInfo.defaultResource;
    loadCurrentImpulse();

    wet.setSize (2, kControlBlockSize);
    for (auto& line : predelayLine)
        line.assign ((size_t) (spec.sampleRate * 0.26) + 1, 0.0f);
    predelayWrite = 0;
    for (auto* f : { &lowCut[0], &lowCut[1], &highCut[0], &highCut[1] })
        f->reset();
}

void ConvolverFx::process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept
{
    const auto numSamples = block.getNumSamples();
    const auto numChannels = juce::jmin ((size_t) 2, block.getNumChannels());
    const auto lineSize = (int) predelayLine[0].size();
    const auto delay = juce::jlimit (0, lineSize - 1, (int) (ctx.params[pPredelay] * 0.001f * (float) ctx.sampleRate));

    // Pre-delayed copy of the input into the wet buffer.
    juce::dsp::AudioBlock<float> wetBlock (wet);
    wetBlock = wetBlock.getSubBlock (0, numSamples);

    for (size_t i = 0; i < numSamples; ++i)
    {
        auto read = predelayWrite - delay;
        if (read < 0) read += lineSize;
        for (size_t ch = 0; ch < 2; ++ch)
        {
            const auto in = block.getSample ((int) juce::jmin (ch, numChannels - 1), (int) i);
            predelayLine[ch][(size_t) predelayWrite] = in;
            wetBlock.setSample ((int) ch, (int) i, predelayLine[ch][(size_t) read]);
        }
        predelayWrite = (predelayWrite + 1) % lineSize;
    }

    convolution.process (juce::dsp::ProcessContextReplacing<float> (wetBlock));

    for (size_t ch = 0; ch < 2; ++ch)
    {
        lowCut[ch].setCoefficients (ctx.params[pLowCut], ctx.sampleRate, 1.414f);
        highCut[ch].setCoefficients (ctx.params[pHighCut], ctx.sampleRate, 1.414f);
    }

    const auto output = juce::Decibels::decibelsToGain (ctx.params[pOutput]);
    const auto mix = ctx.params[pMix];

    for (size_t ch = 0; ch < numChannels; ++ch)
    {
        auto* d = block.getChannelPointer (ch);
        const auto* w = wetBlock.getChannelPointer (ch);
        for (size_t i = 0; i < numSamples; ++i)
        {
            auto y = lowCut[ch].process (w[i]).high;
            y = highCut[ch].process (y).low;
            d[i] = d[i] * (1.0f - mix) + y * output * mix;
        }
    }
}
} // namespace grim
