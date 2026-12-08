#pragma once

#include "Engine/GraphCompiler.h"
#include "Engine/StateController.h"
#include "Engine/SynthEngine.h"
#include <juce_audio_processors/juce_audio_processors.h>

namespace grim
{
/**
    GRIM//AMP plug-in shell.

    Two kinds of state:
    - Host parameters (fixed set, automatable in Ableton): master, voicing,
      amp envelope, oversampling, 8 macros. Held by an APVTS.
    - The dynamic patch (generators, LFOs, routes, FX rack): a ValueTree owned
      by StateController. Its parameters reach automation through the macros,
      which can be routed to anything.

    Member order matters: engine (owns the SnapshotExchange) outlives the
    compiler, which outlives the state controller.
*/
class GrimAmpProcessor final : public juce::AudioProcessor,
                               private juce::Timer
{
public:
    GrimAmpProcessor();
    ~GrimAmpProcessor() override;

    // ---- AudioProcessor ------------------------------------------------------------
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "GRIM//AMP"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Init"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // ---- for the editor and tests -------------------------------------------------------
    StateController& getStateController() noexcept           { return *state; }
    GraphCompiler& getCompiler() noexcept                    { return compiler; }
    AnalysisBridge& getAnalysis() noexcept                   { return engine.getAnalysis(); }
    int getNumActiveVoices() const noexcept                  { return engine.getNumActiveVoices(); }
    juce::AudioProcessorValueTreeState& getHostParameters() noexcept { return hostParams; }

    /** The whole document (host params + patch), as saved by getStateInformation. */
    juce::ValueTree createStateSnapshot();
    bool restoreFromState (const juce::ValueTree& document);

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

private:
    void timerCallback() override;   // garbage collection of retired snapshots/modules
    EngineSettings readSettings() const noexcept;
    TransportInfo readTransport() const noexcept;

    juce::AudioProcessorValueTreeState hostParams;

    struct HostParamPointers
    {
        std::atomic<float>* masterGain = nullptr;
        std::atomic<float>* voiceMode = nullptr;
        std::atomic<float>* polyphony = nullptr;
        std::atomic<float>* glide = nullptr;
        std::atomic<float>* bendRange = nullptr;
        std::atomic<float>* attack = nullptr;
        std::atomic<float>* decay = nullptr;
        std::atomic<float>* sustain = nullptr;
        std::atomic<float>* release = nullptr;
        std::atomic<float>* velocity = nullptr;
        std::atomic<float>* oversampling = nullptr;
        std::array<std::atomic<float>*, kNumMacros> macros {};
    } p;

    SynthEngine engine;
    GraphCompiler compiler { engine.getExchange() };
    std::unique_ptr<StateController> state;

    JUCE_DECLARE_WEAK_REFERENCEABLE (GrimAmpProcessor)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GrimAmpProcessor)
};
} // namespace grim
