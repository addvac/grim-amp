#pragma once

#include "Core/Ids.h"
#include "Engine/Module.h"

namespace grim::StateLayout
{
/** A complete, playable init patch: one saw generator, one LFO, an empty rack. */
juce::ValueTree createDefault();

/** A MODULE node for `type` with every MPARAM at its default (and a SHAPE when the type has one). */
juce::ValueTree createModule (const ModuleTypeInfo& type, const juce::String& displayName = {});

juce::ValueTree createRoute (const juce::String& source, const juce::String& target, float depth, bool bipolar);

/** A BRANCH node for a split. */
juce::ValueTree createBranch();

/**
    Brings any loaded document to the current schema and repairs it:
    missing sections are added, missing MPARAMs get defaults, duplicate ids are
    re-issued, malformed nodes are dropped. Unknown module *types* are kept, so a
    preset made with a newer build round-trips without losing data.
    Returns false when the tree is not a GRIM//AMP document at all.
*/
bool migrateAndRepair (juce::ValueTree& root);

/** Depth-first search through generators, modulators and the FX rack. */
juce::ValueTree findModule (const juce::ValueTree& root, const juce::String& moduleId);

/** The MPARAM child of a MODULE node, or an invalid tree. */
juce::ValueTree findParam (const juce::ValueTree& moduleNode, const juce::String& paramId);

juce::String makeUniqueId();
} // namespace grim::StateLayout
