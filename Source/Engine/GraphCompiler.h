#pragma once

#include "Engine/EngineSnapshot.h"
#include "Engine/GraphDescription.h"
#include "Core/Resources.h"
#include <functional>
#include <map>
#include <memory>

namespace grim
{
/**
    Owns every Module and RouteState, compiles GraphDescriptions into
    EngineSnapshots and reclaims memory the audio thread no longer uses.

    Threading: every public method takes `lock`, so the message thread and the
    thread the host uses for prepareToPlay/releaseResources can both call in.
    The audio thread never calls the compiler; it only reads snapshots.
*/
class GraphCompiler
{
public:
    explicit GraphCompiler (SnapshotExchange& exchangeToUse);
    ~GraphCompiler();

    // ---- lifecycle (non-real-time, host thread) ---------------------------------
    /** Re-prepares every module for a new spec and installs a fresh snapshot
        directly, because the audio callback is guaranteed not to run here. */
    void prepare (const EngineSpec& spec);
    void release();

    // ---- structure (message thread) -------------------------------------------
    /** Builds and publishes a snapshot for `description` (kept for prepare()). */
    void compile (GraphDescription description);

    // ---- live, non-structural edits (message thread) ------------------------------
    void setParameter (const juce::String& moduleId, const juce::String& paramId, float plainValue);
    void setModuleEnabled (const juce::String& moduleId, bool enabled);
    void setShape (const juce::String& moduleId, const std::vector<Breakpoint>& sanitisedPoints);
    void setRouteParameters (const juce::String& routeId, float depth, bool bipolar);

    // ---- feedback for the editor (message thread, read-only) ----------------------
    /** Visit a live module, e.g. to read display values or the LFO playhead. */
    void visitModule (const juce::String& moduleId, const std::function<void (Module&)>& visitor);
    float getRouteDisplayAmount (const juce::String& routeId);

    /** Frees snapshots and modules the audio thread has left behind. */
    void collectGarbage();

    // ---- diagnostics / tests ----------------------------------------------------
    int getNumLiveModules();
    int getNumPendingFrees();
    uint64_t getLatestGeneration();

private:
    Module* getOrCreateModule (const ModuleDescription& desc, std::map<juce::String, Module*>& used);
    void compileRack (const std::vector<ModuleDescription>& descs, std::vector<CompiledFxNode>& out,
                      EngineSnapshot& snapshot, std::map<juce::String, Module*>& used,
                      std::map<juce::String, int>& offsets);
    void addDestinations (Module& module, EngineSnapshot& snapshot, bool perVoice,
                          std::map<juce::String, int>& offsets);
    std::unique_ptr<EngineSnapshot> buildSnapshot (const GraphDescription& description);
    void publish (std::unique_ptr<EngineSnapshot> snapshot);

    juce::CriticalSection lock;
    SnapshotExchange& exchange;
    EngineSpec spec;
    bool audioActive = false;   // between prepare() and release()
    uint64_t nextGeneration = 1;
    GraphDescription lastDescription;

    std::map<juce::String, std::unique_ptr<Module>> modules;
    std::map<juce::String, std::unique_ptr<RouteState>> routeStates;

    struct Retired
    {
        std::unique_ptr<Module> module;
        std::unique_ptr<RouteState> route;
        std::unique_ptr<Resource> resource;
        uint64_t freeWhenActiveAtLeast = 0;
    };

    std::vector<std::unique_ptr<EngineSnapshot>> publishedSnapshots;
    std::vector<Retired> retired;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GraphCompiler)
};
} // namespace grim
