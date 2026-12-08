#include "Engine/SynthEngine.h"
#include "Engine/FxRack.h"

namespace grim
{
SynthEngine::SynthEngine()
{
    voices.setListener (this);
}

SynthEngine::~SynthEngine() = default;

void SynthEngine::prepare (const EngineSpec& newSpec)
{
    spec = newSpec;

    for (size_t i = 0; i < oversamplers.size(); ++i)
    {
        // Polyphase IIR half-band: minimum-phase, very low latency, steep. The
        // generator bus is the sound source itself, so no latency is reported.
        oversamplers[i] = std::make_unique<juce::dsp::Oversampling<float>> (
            2, i + 1, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, false);
        oversamplers[i]->initProcessing ((size_t) kControlBlockSize);
    }

    activeStages = -1;
    oversamplingFactor = 1;

    controlBus.setSize (2, kControlBlockSize);
    silence.setSize (2, kControlBlockSize);
    silence.clear();

    voices.prepare (spec.sampleRate);
    masterGain.reset (spec.sampleRate, 0.02);
    masterGainPrimed = false;
    analysis.setSampleRate (spec.sampleRate);
}

void SynthEngine::release()
{
    voices.allNotesOff (true);
}

void SynthEngine::selectOversampling (int stages) noexcept
{
    stages = juce::jlimit (0, kMaxOversamplingStages, stages);
    if (stages == activeStages)
        return;

    activeStages = stages;
    oversamplingFactor = 1 << stages;

    if (stages > 0)
        oversamplers[(size_t) stages - 1]->reset();
}

void SynthEngine::voiceStarted (int voiceIndex, const Voice& voice, bool legato) noexcept
{
    if (activeSnapshot == nullptr)
        return;

    for (auto& g : activeSnapshot->generators)
        g.module->startVoice (voiceIndex, voice.note, voice.velocity, legato);

    if (! legato)
        ModulationEngine::voiceStarted (*activeSnapshot, voiceIndex);
}

void SynthEngine::process (juce::AudioBuffer<float>& buffer, const juce::MidiBuffer& midi,
                           const EngineSettings& settings, const TransportInfo& transport) noexcept
{
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();
    buffer.clear();

    auto* snapshot = exchange.acquire();
    if (snapshot == nullptr || numChannels == 0)
        return;

    activeSnapshot = snapshot;
    activeSettings = &settings;

    selectOversampling (settings.oversamplingStages);
    voices.setSettings (settings.voice, spec.sampleRate * oversamplingFactor);
    const auto targetGain = juce::Decibels::decibelsToGain (settings.masterGainDb, -100.0f);
    if (masterGainPrimed)
        masterGain.setTargetValue (targetGain);
    else
        masterGain.setCurrentAndTargetValue (targetGain);   // no fade-in from a stale value after prepare
    masterGainPrimed = true;

    currentBpm = transport.bpm;
    ModulationEngine::beginBlock (*snapshot, transport);

    auto position = 0;
    auto renderUpTo = [&] (int end)
    {
        while (position < end)
        {
            const auto n = juce::jmin (kControlBlockSize, end - position);
            renderControlBlock (*snapshot, n);

            // Copy the control bus into the host buffer (mono hosts get the sum).
            if (numChannels == 1)
            {
                buffer.copyFrom (0, position, controlBus, 0, 0, n);
                buffer.addFrom (0, position, controlBus, 1, 0, n);
                buffer.applyGain (0, position, n, 0.5f);
            }
            else
            {
                buffer.copyFrom (0, position, controlBus, 0, 0, n);
                buffer.copyFrom (1, position, controlBus, 1, 0, n);
            }

            position += n;
        }
    };

    for (const auto metadata : midi)
    {
        renderUpTo (juce::jlimit (0, numSamples, metadata.samplePosition));
        voices.handleMidi (metadata.getMessage());
    }

    renderUpTo (numSamples);

    activeSnapshot = nullptr;
    activeSettings = nullptr;
}

void SynthEngine::renderControlBlock (EngineSnapshot& snapshot, int numSamples) noexcept
{
    const auto& settings = *activeSettings;

    // ---- modulation -----------------------------------------------------------
    voices.advanceGlide (numSamples);

    ModulationEngine::GlobalInputs inputs;
    inputs.macros = settings.macros;
    inputs.modWheel = voices.getModWheel();
    inputs.pitchBend = voices.getPitchBend();
    inputs.aftertouch = voices.getAftertouch();
    ModulationEngine::evaluate (snapshot, voices, inputs);

    // ---- generators, at the oversampled rate -------------------------------------
    juce::dsp::AudioBlock<float> base (controlBus);
    base = base.getSubBlock (0, (size_t) numSamples);

    juce::dsp::AudioBlock<float> target = base;
    if (oversamplingFactor > 1)
    {
        juce::dsp::AudioBlock<const float> zeros (silence);
        target = oversamplers[(size_t) activeStages - 1]->processSamplesUp (zeros.getSubBlock (0, (size_t) numSamples));
    }
    target.clear();

    const auto osSamples = (int) target.getNumSamples();
    const auto osRate = spec.sampleRate * oversamplingFactor;
    const auto velocityAmount = juce::jlimit (0.0f, 1.0f, settings.velocityToAmp);
    const auto active = voices.getActiveVoices();

    auto* mixL = snapshot.voiceMix.getWritePointer (0);
    auto* mixR = snapshot.voiceMix.getWritePointer (1);
    auto* outL = target.getChannelPointer (0);
    auto* outR = target.getChannelPointer (1);

    for (const auto v : active)
    {
        auto& voice = voices.getVoice (v);

        VoiceRenderContext ctx;
        ctx.voiceIndex = v;
        ctx.sampleRate = osRate;
        ctx.numSamples = osSamples;
        ctx.frequencyHz = voices.frequencyFor (voice);
        ctx.velocity = voice.velocity;

        juce::FloatVectorOperations::clear (mixL, osSamples);
        juce::FloatVectorOperations::clear (mixR, osSamples);

        for (size_t g = 0; g < snapshot.generators.size(); ++g)
        {
            auto& gen = snapshot.generators[g];
            auto* l = snapshot.generatorScratch.getWritePointer ((int) (2 * g));
            auto* r = snapshot.generatorScratch.getWritePointer ((int) (2 * g + 1));

            if (gen.module->isEnabled())
            {
                ctx.params = ModulationEngine::voiceParams (snapshot, v, gen.destOffset);
                ctx.earlierGenerators = { snapshot.generatorSignals.data(), g };
                gen.module->renderVoice (ctx, l, r);
                juce::FloatVectorOperations::add (mixL, l, osSamples);
                juce::FloatVectorOperations::add (mixR, r, osSamples);
            }
            else
            {
                juce::FloatVectorOperations::clear (l, osSamples);
                juce::FloatVectorOperations::clear (r, osSamples);
            }

            snapshot.generatorSignals[g] = { l, r };
        }

        // Amp envelope at the oversampled rate (sharp riddim attacks stay sharp).
        const auto velocityGain = 1.0f - velocityAmount * (1.0f - voice.velocity);
        auto envelope = 0.0f;

        for (int i = 0; i < osSamples; ++i)
        {
            envelope = voice.amp.getNextSample();
            const auto gain = envelope * velocityGain;
            outL[i] += mixL[i] * gain;
            outR[i] += mixR[i] * gain;
        }

        voice.lastEnvelope = envelope;
    }

    const auto referenceVoice = voices.getReferenceVoice();
    const auto scopeHz = (! active.empty() && referenceVoice >= 0) ? voices.frequencyFor (voices.getVoice (referenceVoice))
                                                                   : 0.0f;

    ModulationEngine::advance (snapshot, active, numSamples);
    voices.reapFinishedVoices();

    if (oversamplingFactor > 1)
        oversamplers[(size_t) activeStages - 1]->processSamplesDown (base);

    // ---- global effects -------------------------------------------------------------
    FxRack::process (snapshot, snapshot.rack, base, spec.sampleRate, currentBpm);

    // ---- master ---------------------------------------------------------------------
    auto* l = controlBus.getWritePointer (0);
    auto* r = controlBus.getWritePointer (1);

    for (int i = 0; i < numSamples; ++i)
    {
        const auto g = masterGain.getNextValue();
        l[i] = std::isfinite (l[i]) ? l[i] * g : 0.0f;
        r[i] = std::isfinite (r[i]) ? r[i] * g : 0.0f;
    }

    analysis.pushBlock (l, r, numSamples, scopeHz);
}
} // namespace grim
