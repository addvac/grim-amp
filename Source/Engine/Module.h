#pragma once

#include "Core/Parameters.h"
#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include <memory>
#include <span>

namespace grim
{
// =============================================================================
//  Engine-wide constants
// =============================================================================
inline constexpr int kMaxVoices = 16;                 // hard voice-pool size, allocated once
inline constexpr int kControlBlockSize = 32;          // modulation is evaluated every 32 base-rate samples
inline constexpr int kMaxOversamplingStages = 3;      // generator bus: 1x, 2x, 4x, 8x
inline constexpr int kMaxOversamplingFactor = 1 << kMaxOversamplingStages;
inline constexpr size_t kMaxSplitBranches = 8;      // parallel lanes per split container

enum class ModuleKind
{
    generator,   // per-voice sound source, lives in GENERATORS
    modulator,   // modulation source (LFO, ...), lives in MODULATORS
    effect,      // global processor, lives in FX_RACK
    split        // global container with BRANCH children, lives in FX_RACK
};

/** Everything a module needs to allocate its buffers. Generator modules are
    prepared at the highest oversampled rate they can be asked to run at. */
struct EngineSpec
{
    double sampleRate = 44100.0;     // host rate
    int maxBlockSize = 512;          // host block size
    int numOutputChannels = 2;

    int maxGeneratorBlockSize() const noexcept { return kControlBlockSize * kMaxOversamplingFactor; }
};

class Module;

/** Static, per-type description. One instance per module type lives in
    ModuleRegistry.cpp; ValueTree MODULE nodes name it by typeId. */
struct ModuleTypeInfo
{
    const char* typeId;
    const char* displayName;
    ModuleKind kind;
    std::span<const ParamSpec> params;
    std::unique_ptr<Module> (*create) (const juce::String& instanceId, const ModuleTypeInfo& info);
    bool hasShape = false;   // owns a SHAPE child (breakpoint curve)
    const char* defaultResource = nullptr;   // "builtin:..." for ResourceUser modules
};

// =============================================================================
/**
    Base class for every node in the engine graph.

    Ownership & threading
    - Created, prepared and destroyed on non-real-time threads only (the
      GraphCompiler, under its lock). The audio thread sees modules solely
      through raw pointers inside an immutable EngineSnapshot.
    - A module keeps its DSP state across graph rebuilds (reorder, add/remove
      of *other* modules) because it is keyed by its persistent instance id.
*/
class Module
{
public:
    Module (const juce::String& instanceId, const ModuleTypeInfo& typeInfo)
        : id (instanceId), info (typeInfo), parameters (typeInfo.params) {}

    virtual ~Module() = default;

    const juce::String& getId() const noexcept         { return id; }
    const ModuleTypeInfo& getTypeInfo() const noexcept { return info; }
    ModuleKind getKind() const noexcept                { return info.kind; }

    ParamBlock& getParams() noexcept                   { return parameters; }
    const ParamBlock& getParams() const noexcept       { return parameters; }

    /** Non-real-time. May allocate. Called before the module joins a snapshot
        and again whenever the host sample rate or block size changes. */
    virtual void prepare (const EngineSpec& spec) = 0;

    /** Bypass flag: toggled from the message thread, read by the audio thread. */
    void setEnabled (bool shouldBeEnabled) noexcept { enabled.store (shouldBeEnabled, std::memory_order_relaxed); }
    bool isEnabled() const noexcept                 { return enabled.load (std::memory_order_relaxed); }

private:
    const juce::String id;
    const ModuleTypeInfo& info;
    ParamBlock parameters;
    std::atomic<bool> enabled { true };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Module)
};

// =============================================================================
//  Generators
// =============================================================================
/** Output of a generator earlier in the render order, for this voice and this
    control block. Used as the carrier/modulator signal for FM, PM and AM. */
struct GeneratorSignal
{
    const float* left = nullptr;
    const float* right = nullptr;
};

struct VoiceRenderContext
{
    int voiceIndex = 0;
    double sampleRate = 44100.0;         // the *oversampled* rate the generator runs at
    int numSamples = 0;                  // oversampled sample count for this control block
    float frequencyHz = 440.0f;          // note pitch incl. glide and pitch bend
    float velocity = 1.0f;
    const float* params = nullptr;       // resolved plain values (base + modulation), one per ParamSpec
    std::span<const GeneratorSignal> earlierGenerators;  // index 0 = first generator in the list
};

class GeneratorModule : public Module
{
public:
    using Module::Module;

    /** Audio thread. `legato` is true when a mono/legato voice changes pitch
        without retriggering. */
    virtual void startVoice (int voiceIndex, int midiNote, float velocity, bool legato) noexcept = 0;

    /** Audio thread. Must overwrite left/right for ctx.numSamples samples. */
    virtual void renderVoice (const VoiceRenderContext& ctx, float* left, float* right) noexcept = 0;
};

// =============================================================================
//  Modulators
// =============================================================================
struct TransportInfo
{
    double sampleRate = 44100.0;
    double bpm = 120.0;
    double ppqAtBlockStart = 0.0;
    bool isPlaying = false;
};

class ModulatorModule : public Module
{
public:
    using Module::Module;

    /** Audio thread, once per host block, before any values are read. */
    virtual void beginBlock (const TransportInfo& transport) noexcept = 0;

    /** Audio thread: a voice (re)started its note. */
    virtual void startVoice (int voiceIndex) noexcept = 0;

    /** Audio thread: current output for a voice, in [0, 1] (unipolar) or [-1, 1]. */
    virtual float getValue (int voiceIndex) const noexcept = 0;

    /** Audio thread: move every voice listed (and the global phase) forward. */
    virtual void advance (int numSamples, std::span<const int> activeVoices) noexcept = 0;

    virtual bool isBipolar() const noexcept { return false; }
};

// =============================================================================
//  Effects and containers
// =============================================================================
struct FxRenderContext
{
    double sampleRate = 44100.0;
    const float* params = nullptr;       // resolved plain values (base + global modulation)
    double bpm = 120.0;                  // host tempo, for synced effects
};

class EffectModule : public Module
{
public:
    using Module::Module;

    /** Audio thread. In-place processing of a block of at most kControlBlockSize samples. */
    virtual void process (const FxRenderContext& ctx, juce::dsp::AudioBlock<float> block) noexcept = 0;

    virtual int getLatencySamples() const noexcept { return 0; }
};

class SplitModule : public Module
{
public:
    using Module::Module;

    /** Fixed branch count for band splitters, or -1 for "any number". */
    virtual int getRequiredBranchCount() const noexcept { return -1; }

    /** Audio thread: distribute `input` into every branch buffer. */
    virtual void split (const FxRenderContext& ctx,
                        juce::dsp::AudioBlock<const float> input,
                        std::span<juce::dsp::AudioBlock<float>> branches) noexcept = 0;

    /** Audio thread: `output` holds the split's input on entry (the dry signal). */
    virtual void merge (const FxRenderContext& ctx,
                        std::span<const juce::dsp::AudioBlock<float>> branches,
                        juce::dsp::AudioBlock<float> output) noexcept = 0;
};
} // namespace grim
