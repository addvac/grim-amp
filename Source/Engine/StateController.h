#pragma once

#include "Engine/GraphCompiler.h"
#include "Modulation/BreakpointShape.h"

namespace grim
{
/**
    Message-thread owner of the GRIM//AMP ValueTree document.

    - Listens to the tree. Value edits (parameters, bypass, route depth,
      breakpoints) go straight to the live modules through the compiler.
      Structural edits (add / remove / reorder / retarget) are coalesced with an
      AsyncUpdater into one graph rebuild per message-loop turn.
    - Offers the editing API the Phase 4 UI calls. Every edit goes through the
      UndoManager, so undo/redo of structural changes works for free.
*/
class StateController final : public juce::ChangeBroadcaster,
                              private juce::ValueTree::Listener,
                              private juce::AsyncUpdater
{
public:
    explicit StateController (GraphCompiler& compilerToUse);
    ~StateController() override;

    juce::ValueTree& getRoot() noexcept            { return root; }
    juce::UndoManager& getUndoManager() noexcept   { return undoManager; }

    /** Loads a document (preset or host state): migrates, repairs, rebuilds now. */
    bool replaceState (const juce::ValueTree& newRoot);

    /** Synchronous rebuild (also used by prepareToPlay and the tests). */
    void rebuildNow();

    // ---- editing API ---------------------------------------------------------------
    /** Adds a generator or modulator at `index` (-1 = end). Returns its id, or {} on failure. */
    juce::String addModule (juce::StringRef typeId, int index = -1);

    /** Adds an effect or split to the rack, or into a split's branch when branchId is given. */
    juce::String addFxModule (juce::StringRef typeId, const juce::String& branchId = {}, int index = -1);

    /** Adds a parallel lane to a split. */
    juce::String addBranch (const juce::String& splitId);

    /** Removes a module and every route that refers to it. */
    bool removeModule (const juce::String& moduleId);

    /** Reorders a module inside its own container. */
    bool moveModule (const juce::String& moduleId, int newIndex);

    juce::String addRoute (const juce::String& source, const juce::String& target, float depth, bool bipolar);
    bool removeRoute (const juce::String& routeId);
    bool setRouteDepth (const juce::String& routeId, float depth);

    bool setParameter (const juce::String& moduleId, const juce::String& paramId, float plainValue);
    bool setModuleEnabled (const juce::String& moduleId, bool enabled);
    bool setShape (const juce::String& moduleId, std::vector<Breakpoint> points);

private:
    void valueTreePropertyChanged (juce::ValueTree& tree, const juce::Identifier& property) override;
    void valueTreeChildAdded (juce::ValueTree& parent, juce::ValueTree& child) override;
    void valueTreeChildRemoved (juce::ValueTree& parent, juce::ValueTree& child, int index) override;
    void valueTreeChildOrderChanged (juce::ValueTree& parent, int oldIndex, int newIndex) override;
    void valueTreeRedirected (juce::ValueTree& tree) override;
    void handleAsyncUpdate() override;

    void structureChanged();
    void pushShape (const juce::ValueTree& shapeNode);
    juce::ValueTree findRoute (const juce::String& routeId) const;

    GraphCompiler& compiler;
    juce::ValueTree root;
    juce::UndoManager undoManager;
    bool loading = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StateController)
};
} // namespace grim
