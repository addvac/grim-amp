#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Core/Ids.h"

namespace grim
{
namespace pid
{
    inline constexpr const char* masterGain = "masterGain";
    inline constexpr const char* voiceMode = "voiceMode";
    inline constexpr const char* polyphony = "polyphony";
    inline constexpr const char* glide = "glide";
    inline constexpr const char* bendRange = "bendRange";
    inline constexpr const char* attack = "ampAttack";
    inline constexpr const char* decay = "ampDecay";
    inline constexpr const char* sustain = "ampSustain";
    inline constexpr const char* release = "ampRelease";
    inline constexpr const char* velocity = "ampVelocity";
    inline constexpr const char* oversampling = "oversampling";

    inline juce::String macro (int index) { return "macro" + juce::String (index + 1); }
}

juce::AudioProcessorValueTreeState::ParameterLayout GrimAmpProcessor::createParameterLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;
    constexpr int version = 1;

    auto timeRange = [] (float minMs, float maxMs, float centreMs)
    {
        NormalisableRange<float> r { minMs, maxMs };
        r.setSkewForCentre (centreMs);
        return r;
    };

    auto group = std::make_unique<AudioProcessorParameterGroup> ("engine", "Engine", "|");
    group->addChild (
        std::make_unique<AudioParameterFloat> (ParameterID { pid::masterGain, version }, "Master",
                                               NormalisableRange<float> { -48.0f, 6.0f, 0.01f }, -6.0f,
                                               AudioParameterFloatAttributes().withLabel ("dB")),
        std::make_unique<AudioParameterChoice> (ParameterID { pid::voiceMode, version }, "Voice Mode",
                                                StringArray { "Poly", "Mono", "Legato" }, 0),
        std::make_unique<AudioParameterInt> (ParameterID { pid::polyphony, version }, "Polyphony", 1, kMaxVoices, 8),
        std::make_unique<AudioParameterFloat> (ParameterID { pid::glide, version }, "Glide",
                                               timeRange (0.0f, 2000.0f, 150.0f), 0.0f,
                                               AudioParameterFloatAttributes().withLabel ("ms")),
        std::make_unique<AudioParameterInt> (ParameterID { pid::bendRange, version }, "Bend Range", 0, 24, 2),
        std::make_unique<AudioParameterChoice> (ParameterID { pid::oversampling, version }, "Osc Oversampling",
                                                StringArray { "1x", "2x", "4x", "8x" }, 1));

    auto amp = std::make_unique<AudioProcessorParameterGroup> ("amp", "Amp Envelope", "|");
    amp->addChild (
        std::make_unique<AudioParameterFloat> (ParameterID { pid::attack, version }, "Attack",
                                               timeRange (0.0f, 5000.0f, 100.0f), 2.0f,
                                               AudioParameterFloatAttributes().withLabel ("ms")),
        std::make_unique<AudioParameterFloat> (ParameterID { pid::decay, version }, "Decay",
                                               timeRange (1.0f, 10000.0f, 400.0f), 300.0f,
                                               AudioParameterFloatAttributes().withLabel ("ms")),
        std::make_unique<AudioParameterFloat> (ParameterID { pid::sustain, version }, "Sustain",
                                               NormalisableRange<float> { 0.0f, 1.0f }, 1.0f),
        std::make_unique<AudioParameterFloat> (ParameterID { pid::release, version }, "Release",
                                               timeRange (1.0f, 10000.0f, 400.0f), 80.0f,
                                               AudioParameterFloatAttributes().withLabel ("ms")),
        std::make_unique<AudioParameterFloat> (ParameterID { pid::velocity, version }, "Velocity",
                                               NormalisableRange<float> { 0.0f, 1.0f }, 0.5f));

    auto macros = std::make_unique<AudioProcessorParameterGroup> ("macros", "Macros", "|");
    for (int i = 0; i < kNumMacros; ++i)
        macros->addChild (std::make_unique<AudioParameterFloat> (ParameterID { pid::macro (i), version },
                                                                 "Macro " + String (i + 1),
                                                                 NormalisableRange<float> { 0.0f, 1.0f }, 0.0f));

    layout.add (std::move (group), std::move (amp), std::move (macros));
    return layout;
}

// =============================================================================
GrimAmpProcessor::GrimAmpProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      hostParams (*this, nullptr, ids::HOST_PARAMS, createParameterLayout())
{
    p.masterGain = hostParams.getRawParameterValue (pid::masterGain);
    p.voiceMode = hostParams.getRawParameterValue (pid::voiceMode);
    p.polyphony = hostParams.getRawParameterValue (pid::polyphony);
    p.glide = hostParams.getRawParameterValue (pid::glide);
    p.bendRange = hostParams.getRawParameterValue (pid::bendRange);
    p.attack = hostParams.getRawParameterValue (pid::attack);
    p.decay = hostParams.getRawParameterValue (pid::decay);
    p.sustain = hostParams.getRawParameterValue (pid::sustain);
    p.release = hostParams.getRawParameterValue (pid::release);
    p.velocity = hostParams.getRawParameterValue (pid::velocity);
    p.oversampling = hostParams.getRawParameterValue (pid::oversampling);
    for (int i = 0; i < kNumMacros; ++i)
        p.macros[(size_t) i] = hostParams.getRawParameterValue (pid::macro (i));

    state = std::make_unique<StateController> (compiler);
    startTimerHz (10);
}

GrimAmpProcessor::~GrimAmpProcessor()
{
    stopTimer();
    state.reset();
}

// -----------------------------------------------------------------------------
void GrimAmpProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    EngineSpec spec;
    spec.sampleRate = sampleRate;
    spec.maxBlockSize = samplesPerBlock;
    spec.numOutputChannels = getTotalNumOutputChannels();

    engine.prepare (spec);
    compiler.prepare (spec);
    setLatencySamples (0);
}

void GrimAmpProcessor::releaseResources()
{
    compiler.release();
    engine.release();
}

bool GrimAmpProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    return layouts.getMainInputChannelSet().isDisabled()
        && (out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono());
}

EngineSettings GrimAmpProcessor::readSettings() const noexcept
{
    auto load = [] (const std::atomic<float>* a) { return a->load (std::memory_order_relaxed); };

    EngineSettings s;
    s.masterGainDb = load (p.masterGain);
    s.voice.mode = (VoiceMode) juce::jlimit (0, 2, juce::roundToInt (load (p.voiceMode)));
    s.voice.polyphony = juce::roundToInt (load (p.polyphony));
    s.voice.glideSeconds = load (p.glide) * 0.001f;
    s.voice.pitchBendRange = load (p.bendRange);
    s.voice.amp.attack = load (p.attack) * 0.001f;
    s.voice.amp.decay = load (p.decay) * 0.001f;
    s.voice.amp.sustain = load (p.sustain);
    s.voice.amp.release = load (p.release) * 0.001f;
    s.velocityToAmp = load (p.velocity);
    s.oversamplingStages = juce::roundToInt (load (p.oversampling));

    for (size_t i = 0; i < s.macros.size(); ++i)
        s.macros[i] = load (p.macros[i]);

    return s;
}

TransportInfo GrimAmpProcessor::readTransport() const noexcept
{
    TransportInfo t;
    t.sampleRate = getSampleRate() > 0.0 ? getSampleRate() : 44100.0;

    if (auto* head = getPlayHead())
        if (const auto position = head->getPosition())
        {
            t.bpm = position->getBpm().orFallback (120.0);
            t.ppqAtBlockStart = position->getPpqPosition().orFallback (0.0);
            t.isPlaying = position->getIsPlaying();
        }

    return t;
}

void GrimAmpProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    const auto settings = readSettings();
    engine.process (buffer, midi, settings, readTransport());
}

void GrimAmpProcessor::timerCallback()
{
    compiler.collectGarbage();
}

// -----------------------------------------------------------------------------
juce::ValueTree GrimAmpProcessor::createStateSnapshot()
{
    auto document = state->getRoot().createCopy();
    document.removeChild (document.getChildWithName (ids::HOST_PARAMS), nullptr);
    document.appendChild (hostParams.copyState(), nullptr);
    return document;
}

bool GrimAmpProcessor::restoreFromState (const juce::ValueTree& document)
{
    if (! document.hasType (ids::GRIMAMP))
        return false;

    auto patch = document.createCopy();
    const auto hostState = patch.getChildWithName (ids::HOST_PARAMS);

    if (hostState.isValid())
    {
        hostParams.replaceState (hostState.createCopy());
        patch.removeChild (hostState, nullptr);
    }

    return state->replaceState (patch);
}

void GrimAmpProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = createStateSnapshot().createXml())
        copyXmlToBinary (*xml, destData);
}

void GrimAmpProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr)
        return;

    auto document = juce::ValueTree::fromXml (*xml);
    if (! document.isValid())
        return;

    // The ValueTree and its listeners belong to the message thread.
    if (juce::MessageManager::getInstanceWithoutCreating() == nullptr
        || juce::MessageManager::getInstance()->isThisTheMessageThread())
    {
        restoreFromState (document);
        return;
    }

    juce::MessageManager::callAsync ([safeThis = juce::WeakReference<GrimAmpProcessor> (this), document]
    {
        if (auto* self = safeThis.get())
            self->restoreFromState (document);
    });
}

juce::AudioProcessorEditor* GrimAmpProcessor::createEditor()
{
    return new GrimAmpEditor (*this);
}
} // namespace grim
