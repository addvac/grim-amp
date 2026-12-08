#pragma once

#include "Analysis/AnalysisBridge.h"
#include "Engine/EngineSnapshot.h"
#include "Engine/VoiceManager.h"
#include "Modulation/ModulationEngine.h"

namespace grim
{
/** Global, host-automatable settings, read once per block. */
struct EngineSettings
{
    float masterGainDb = 0.0f;
    VoiceManager::Settings voice;
    float velocityToAmp = 0.5f;          // 0 = velocity ignored, 1 = full velocity scaling
    int oversamplingStages = 1;          // generator bus: 0 = 1x, 1 = 2x, 2 = 4x, 3 = 8x
    std::array<float, kNumMacros> macros {};
};

/**
    The real-time heart of GRIM//AMP.

    Per host block:
      acquire the newest snapshot -> split at MIDI events -> for every
      kControlBlockSize slice: glide, modulation, render all active voices
      through all generators at the oversampled rate, amp envelope, decimate,
      FX rack, master gain, analysis -> copy to the host buffer.

    Everything process() touches was allocated in prepare() or by the
    GraphCompiler. No locks, no allocation, no system calls.
*/
class SynthEngine final : private VoiceManager::Listener
{
public:
    SynthEngine();
    ~SynthEngine() override;

    SnapshotExchange& getExchange() noexcept   { return exchange; }
    AnalysisBridge& getAnalysis() noexcept     { return analysis; }

    /** Non-real-time; the audio callback is not running. */
    void prepare (const EngineSpec& spec);
    void release();

    /** Audio thread. */
    void process (juce::AudioBuffer<float>& buffer, const juce::MidiBuffer& midi,
                  const EngineSettings& settings, const TransportInfo& transport) noexcept;

    /** Audio thread (or tests): the number of voices sounding right now. */
    int getNumActiveVoices() const noexcept { return (int) voices.getActiveVoices().size(); }

private:
    void voiceStarted (int voiceIndex, const Voice& voice, bool legato) noexcept override;
    void renderControlBlock (EngineSnapshot& snapshot, int numSamples) noexcept;
    void selectOversampling (int stages) noexcept;

    SnapshotExchange exchange;
    AnalysisBridge analysis;
    VoiceManager voices;

    EngineSpec spec;
    std::array<std::unique_ptr<juce::dsp::Oversampling<float>>, kMaxOversamplingStages> oversamplers;
    int activeStages = -1;
    int oversamplingFactor = 1;

    juce::AudioBuffer<float> controlBus;     // 2 x kControlBlockSize, base rate
    juce::AudioBuffer<float> silence;        // 2 x kControlBlockSize, zeros (oversampler input)
    juce::SmoothedValue<float> masterGain;
    bool masterGainPrimed = false;
    double currentBpm = 120.0;

    EngineSnapshot* activeSnapshot = nullptr;   // valid during process()
    const EngineSettings* activeSettings = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SynthEngine)
};
} // namespace grim
