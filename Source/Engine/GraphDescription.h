#pragma once

#include "Engine/Module.h"
#include "Modulation/BreakpointShape.h"
#include <vector>

namespace grim
{
/**
    Plain-data copy of the structural part of the ValueTree.

    The message thread extracts it (ValueTree is not thread-safe); the compiler
    turns it into an EngineSnapshot, possibly later on another thread (e.g. in
    prepareToPlay), without touching the ValueTree again.
*/
struct BranchDescription;

struct ModuleDescription
{
    juce::String id;
    const ModuleTypeInfo* type = nullptr;
    bool enabled = true;
    juce::String resource;                   // for ResourceUser modules
    std::vector<float> plainValues;          // one per ParamSpec, in spec order
    std::vector<Breakpoint> shape;           // when type->hasShape
    std::vector<BranchDescription> branches; // when type->kind == split
};

struct BranchDescription
{
    juce::String id;
    std::vector<ModuleDescription> modules;
};

struct RouteDescription
{
    juce::String id;
    juce::String source;
    juce::String target;
    float depth = 0.0f;
    bool bipolar = false;
    bool enabled = true;
};

struct GraphDescription
{
    std::vector<ModuleDescription> generators;
    std::vector<ModuleDescription> modulators;
    std::vector<ModuleDescription> rack;
    std::vector<RouteDescription> routes;

    /** Message thread only. Unknown module types are left out. */
    static GraphDescription fromValueTree (const juce::ValueTree& root);
};
} // namespace grim
