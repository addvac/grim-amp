#pragma once

#include "Engine/Module.h"
#include "Modulation/ModSources.h"
#include <atomic>
#include <cstdint>
#include <vector>

namespace grim
{
// =============================================================================
/** Persistent per-route values the UI edits without a graph rebuild. */
struct RouteState
{
    std::atomic<float> depth { 0.0f };
    std::atomic<bool> bipolar { false };
    std::atomic<float> displayAmount { 0.0f };   // source * depth for the newest voice (UI feedback)
};

// =============================================================================
/** One modulation destination: a parameter slot of a module in the snapshot. */
struct DestinationInfo
{
    ParamBlock* params = nullptr;
    int paramIndex = 0;
    bool perVoice = false;      // generator params: per voice. Effect params: global.
    bool modulatable = false;
};

struct CompiledGenerator
{
    GeneratorModule* module = nullptr;
    int destOffset = 0;         // first destination index of this module's params
};

struct CompiledModulator
{
    ModulatorModule* module = nullptr;
    int sourceIndex = 0;
};

struct CompiledRoute
{
    int source = 0;
    int destination = 0;
    RouteState* state = nullptr;
    bool sourceIsBipolar = false;
    bool destinationIsPerVoice = false;
};

struct CompiledBranch;

struct CompiledFxNode
{
    Module* module = nullptr;            // always set
    EffectModule* effect = nullptr;      // set for effects
    SplitModule* split = nullptr;        // set for splits
    int destOffset = 0;
    std::vector<CompiledBranch> branches;
};

struct CompiledBranch
{
    std::vector<CompiledFxNode> nodes;
    juce::AudioBuffer<float> buffer;     // 2 x kControlBlockSize, allocated at compile time
};

// =============================================================================
/**
    An immutable, fully allocated description of the engine graph.

    Built on a non-real-time thread by GraphCompiler, handed to the audio thread
    through SnapshotExchange, and freed on the message thread once the audio
    thread has moved on. The audio thread may write into the scratch buffers it
    contains but never resizes anything.
*/
struct EngineSnapshot
{
    uint64_t generation = 0;

    std::vector<CompiledGenerator> generators;
    std::vector<CompiledModulator> modulators;
    std::vector<CompiledRoute> routes;
    std::vector<CompiledFxNode> rack;
    std::vector<DestinationInfo> destinations;

    int numSources = kNumFixedSources;
    std::vector<char> sourceIsBipolar;   // numSources
    std::vector<char> sourceIsPerVoice;  // numSources

    // ---- scratch, written by the audio thread ----------------------------------
    std::vector<float> voiceSourceValues;   // kMaxVoices * numSources
    std::vector<float> voiceModOffsets;     // kMaxVoices * numDestinations (normalised)
    std::vector<float> voiceResolved;       // kMaxVoices * numDestinations (plain)
    std::vector<float> globalSourceValues;  // numSources
    std::vector<float> globalModOffsets;    // numDestinations
    std::vector<float> globalResolved;      // numDestinations

    juce::AudioBuffer<float> generatorScratch;      // 2 channels per generator
    juce::AudioBuffer<float> voiceMix;              // 2 channels
    std::vector<GeneratorSignal> generatorSignals;  // one per generator

    int numDestinations() const noexcept { return (int) destinations.size(); }

    /** Sizes every scratch buffer. Non-real-time only. */
    void allocateScratch (const EngineSpec& spec)
    {
        const auto genBlock = spec.maxGeneratorBlockSize();
        const auto numDest = (size_t) numDestinations();

        voiceSourceValues.assign ((size_t) kMaxVoices * (size_t) numSources, 0.0f);
        voiceModOffsets.assign ((size_t) kMaxVoices * numDest, 0.0f);
        voiceResolved.assign ((size_t) kMaxVoices * numDest, 0.0f);
        globalSourceValues.assign ((size_t) numSources, 0.0f);
        globalModOffsets.assign (numDest, 0.0f);
        globalResolved.assign (numDest, 0.0f);

        generatorScratch.setSize (juce::jmax (2, 2 * (int) generators.size()), genBlock);
        voiceMix.setSize (2, genBlock);
        generatorSignals.assign (generators.size(), GeneratorSignal {});
    }
};

// =============================================================================
/**
    Wait-free hand-over of snapshots from the compiler to the audio thread.

    - The compiler post()s a new snapshot. If the audio thread had not yet picked
      up the previous pending one, that one is returned and may be freed at once.
    - The audio thread calls acquire() at the top of every block. It only ever
      swaps pointers and publishes the generation it is now using.
    - The compiler frees snapshot g once getActiveGeneration() > g.
*/
class SnapshotExchange
{
public:
    /** Compiler side. Returns the pending snapshot the audio thread never saw, or nullptr. */
    EngineSnapshot* post (EngineSnapshot* snapshot) noexcept
    {
        return pending.exchange (snapshot, std::memory_order_acq_rel);
    }

    /** Audio side. */
    EngineSnapshot* acquire() noexcept
    {
        if (auto* next = pending.exchange (nullptr, std::memory_order_acq_rel))
        {
            current = next;
            activeGeneration.store (next->generation, std::memory_order_release);
        }

        return current;
    }

    uint64_t getActiveGeneration() const noexcept { return activeGeneration.load (std::memory_order_acquire); }

private:
    std::atomic<EngineSnapshot*> pending { nullptr };
    std::atomic<uint64_t> activeGeneration { 0 };
    EngineSnapshot* current = nullptr;   // audio-thread owned

    static_assert (std::atomic<uint64_t>::is_always_lock_free);
};
} // namespace grim
