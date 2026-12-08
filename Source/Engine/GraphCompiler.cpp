#include "Engine/GraphCompiler.h"
#include "Core/Ids.h"
#include "Core/ModuleRegistry.h"
#include "Core/StateLayout.h"
#include "Modulation/LfoModule.h"

namespace grim
{
// =============================================================================
//  GraphDescription
// =============================================================================
namespace
{
    ModuleDescription describeModule (const juce::ValueTree& node, const ModuleTypeInfo& type);

    void describeRack (const juce::ValueTree& container, std::vector<ModuleDescription>& out)
    {
        for (const auto& child : container)
        {
            if (! child.hasType (ids::MODULE))
                continue;

            const auto* type = ModuleRegistry::findType (child[ids::type].toString());
            if (type != nullptr && (type->kind == ModuleKind::effect || type->kind == ModuleKind::split))
                out.push_back (describeModule (child, *type));
        }
    }

    ModuleDescription describeModule (const juce::ValueTree& node, const ModuleTypeInfo& type)
    {
        ModuleDescription desc;
        desc.id = node[ids::id].toString();
        desc.type = &type;
        desc.enabled = (bool) node.getProperty (ids::enabled, true);
        desc.resource = node.getProperty (ids::resource, type.defaultResource != nullptr ? type.defaultResource : "").toString();

        desc.plainValues.reserve (type.params.size());
        for (const auto& spec : type.params)
        {
            const auto param = StateLayout::findParam (node, spec.id);
            desc.plainValues.push_back (param.isValid() ? (float) param[ids::value] : spec.defaultValue);
        }

        if (type.hasShape)
            desc.shape = BreakpointShape::fromValueTree (node.getChildWithName (ids::SHAPE));

        if (type.kind == ModuleKind::split)
        {
            for (const auto& branchNode : node)
            {
                if (! branchNode.hasType (ids::BRANCH))
                    continue;

                BranchDescription branch;
                branch.id = branchNode[ids::id].toString();
                describeRack (branchNode, branch.modules);
                desc.branches.push_back (std::move (branch));
            }
        }

        return desc;
    }

    void describeSection (const juce::ValueTree& section, ModuleKind kind, std::vector<ModuleDescription>& out)
    {
        for (const auto& child : section)
        {
            if (! child.hasType (ids::MODULE))
                continue;

            const auto* type = ModuleRegistry::findType (child[ids::type].toString());
            if (type != nullptr && type->kind == kind)
                out.push_back (describeModule (child, *type));
        }
    }
}

GraphDescription GraphDescription::fromValueTree (const juce::ValueTree& root)
{
    GraphDescription graph;
    describeSection (root.getChildWithName (ids::GENERATORS), ModuleKind::generator, graph.generators);
    describeSection (root.getChildWithName (ids::MODULATORS), ModuleKind::modulator, graph.modulators);
    describeRack (root.getChildWithName (ids::FX_RACK), graph.rack);

    for (const auto& route : root.getChildWithName (ids::MOD_ROUTES))
    {
        if (! route.hasType (ids::ROUTE))
            continue;

        graph.routes.push_back ({ route[ids::id].toString(),
                                  route[ids::source].toString(),
                                  route[ids::target].toString(),
                                  (float) route.getProperty (ids::depth, 0.0f),
                                  (bool) route.getProperty (ids::bipolar, false),
                                  (bool) route.getProperty (ids::enabled, true) });
    }

    return graph;
}

// =============================================================================
//  GraphCompiler
// =============================================================================
GraphCompiler::GraphCompiler (SnapshotExchange& exchangeToUse) : exchange (exchangeToUse) {}

GraphCompiler::~GraphCompiler()
{
    // The host has stopped the audio callback before the processor is deleted.
    const juce::ScopedLock sl (lock);
    retired.clear();
    publishedSnapshots.clear();
    modules.clear();
    routeStates.clear();
}

void GraphCompiler::prepare (const EngineSpec& newSpec)
{
    const juce::ScopedLock sl (lock);
    spec = newSpec;
    audioActive = false;   // the callback is stopped while the host prepares

    for (auto& [id, module] : modules)
        module->prepare (spec);

    publish (buildSnapshot (lastDescription));
    audioActive = true;
}

void GraphCompiler::release()
{
    const juce::ScopedLock sl (lock);
    audioActive = false;
    exchange.acquire();   // adopt anything pending so garbage can be reclaimed
    collectGarbage();
}

void GraphCompiler::compile (GraphDescription description)
{
    const juce::ScopedLock sl (lock);
    lastDescription = std::move (description);
    publish (buildSnapshot (lastDescription));
}

// -----------------------------------------------------------------------------
Module* GraphCompiler::getOrCreateModule (const ModuleDescription& desc, std::map<juce::String, Module*>& used)
{
    if (desc.id.isEmpty() || desc.type == nullptr || used.count (desc.id) > 0)
        return nullptr;   // duplicates are rejected: one module instance, one place in the graph

    auto it = modules.find (desc.id);

    if (it != modules.end() && &it->second->getTypeInfo() != desc.type)
    {
        retired.push_back ({ std::move (it->second), nullptr, nullptr, nextGeneration });
        modules.erase (it);
        it = modules.end();
    }

    if (it == modules.end())
    {
        auto created = desc.type->create (desc.id, *desc.type);
        created->prepare (spec);
        it = modules.emplace (desc.id, std::move (created)).first;
    }

    auto& module = *it->second;
    auto& params = module.getParams();

    for (int i = 0; i < juce::jmin (params.size(), (int) desc.plainValues.size()); ++i)
        params.setPlain (i, desc.plainValues[(size_t) i]);

    module.setEnabled (desc.enabled);

    if (auto* user = dynamic_cast<ResourceUser*> (&module); user != nullptr && desc.resource.isNotEmpty())
        if (auto previous = user->applyResource (desc.resource))
            retired.push_back ({ nullptr, nullptr, std::move (previous), nextGeneration });

    if (desc.type->hasShape)
        if (auto* lfo = dynamic_cast<LfoModule*> (&module))
            lfo->setShape (desc.shape.empty() ? BreakpointShape::makeDefault() : desc.shape);

    used[desc.id] = &module;
    return &module;
}

void GraphCompiler::addDestinations (Module& module, EngineSnapshot& snapshot, bool perVoice,
                                     std::map<juce::String, int>& offsets)
{
    offsets[module.getId()] = snapshot.numDestinations();
    auto& params = module.getParams();
    for (int i = 0; i < params.size(); ++i)
        snapshot.destinations.push_back ({ &params, i, perVoice, params.spec (i).modulatable });
}

void GraphCompiler::compileRack (const std::vector<ModuleDescription>& descs, std::vector<CompiledFxNode>& out,
                                 EngineSnapshot& snapshot, std::map<juce::String, Module*>& used,
                                 std::map<juce::String, int>& offsets)
{
    for (const auto& desc : descs)
    {
        auto* module = getOrCreateModule (desc, used);
        if (module == nullptr)
            continue;

        CompiledFxNode node;
        node.module = module;
        node.effect = dynamic_cast<EffectModule*> (module);
        node.split = dynamic_cast<SplitModule*> (module);
        node.destOffset = snapshot.numDestinations();
        addDestinations (*module, snapshot, false, offsets);

        if (node.split != nullptr)
        {
            for (const auto& branchDesc : desc.branches)
            {
                if (node.branches.size() >= kMaxSplitBranches)
                    break;

                CompiledBranch branch;
                branch.buffer.setSize (2, kControlBlockSize);
                compileRack (branchDesc.modules, branch.nodes, snapshot, used, offsets);
                node.branches.push_back (std::move (branch));
            }

            const auto required = node.split->getRequiredBranchCount();
            while (required > 0 && (int) node.branches.size() < required)
            {
                CompiledBranch branch;
                branch.buffer.setSize (2, kControlBlockSize);
                node.branches.push_back (std::move (branch));
            }
        }

        if (node.effect != nullptr || node.split != nullptr)
            out.push_back (std::move (node));
    }
}

std::unique_ptr<EngineSnapshot> GraphCompiler::buildSnapshot (const GraphDescription& description)
{
    auto snapshot = std::make_unique<EngineSnapshot>();
    snapshot->generation = nextGeneration;

    std::map<juce::String, Module*> used;
    std::map<juce::String, int> destOffsetById;
    std::map<juce::String, int> sourceIndexById;

    // Generators, in render order
    for (const auto& desc : description.generators)
        if (auto* gen = dynamic_cast<GeneratorModule*> (getOrCreateModule (desc, used)))
        {
            snapshot->generators.push_back ({ gen, snapshot->numDestinations() });
            addDestinations (*gen, *snapshot, true, destOffsetById);
        }

    // Sources: fixed ones first, then modulator modules
    for (const auto& info : fixedSourceInfo)
    {
        snapshot->sourceIsBipolar.push_back (info.bipolar ? 1 : 0);
        snapshot->sourceIsPerVoice.push_back (info.perVoice ? 1 : 0);
    }

    for (const auto& desc : description.modulators)
        if (auto* mod = dynamic_cast<ModulatorModule*> (getOrCreateModule (desc, used)))
        {
            const auto index = (int) snapshot->sourceIsBipolar.size();
            sourceIndexById[desc.id] = index;
            snapshot->modulators.push_back ({ mod, index });
            snapshot->sourceIsBipolar.push_back (mod->isBipolar() ? 1 : 0);
            snapshot->sourceIsPerVoice.push_back (1);
        }

    snapshot->numSources = (int) snapshot->sourceIsBipolar.size();

    // FX rack (recursive)
    compileRack (description.rack, snapshot->rack, *snapshot, used, destOffsetById);

    // Routes
    std::map<juce::String, RouteState*> usedRoutes;

    for (const auto& routeDesc : description.routes)
    {
        if (! routeDesc.enabled || routeDesc.id.isEmpty() || usedRoutes.count (routeDesc.id) > 0)
            continue;

        int sourceIndex = -1;
        if (auto fixed = ModAddress::parseFixed (routeDesc.source))
            sourceIndex = *fixed;
        else if (auto found = sourceIndexById.find (ModAddress::moduleIdFromSource (routeDesc.source));
                 found != sourceIndexById.end())
            sourceIndex = found->second;

        const auto [moduleId, paramId] = ModAddress::splitTarget (routeDesc.target);
        const auto moduleIt = used.find (moduleId);
        const auto offsetIt = destOffsetById.find (moduleId);

        if (sourceIndex < 0 || moduleIt == used.end() || offsetIt == destOffsetById.end())
            continue;

        const auto paramIndex = moduleIt->second->getParams().indexOf (paramId);
        if (paramIndex < 0 || ! moduleIt->second->getParams().spec (paramIndex).modulatable)
            continue;

        auto& state = routeStates[routeDesc.id];
        if (state == nullptr)
            state = std::make_unique<RouteState>();

        state->depth.store (juce::jlimit (-1.0f, 1.0f, routeDesc.depth), std::memory_order_relaxed);
        state->bipolar.store (routeDesc.bipolar, std::memory_order_relaxed);
        usedRoutes[routeDesc.id] = state.get();

        const auto destination = offsetIt->second + paramIndex;
        snapshot->routes.push_back ({ sourceIndex, destination, state.get(),
                                      snapshot->sourceIsBipolar[(size_t) sourceIndex] != 0,
                                      snapshot->destinations[(size_t) destination].perVoice });
    }

    // Retire whatever this snapshot no longer references. The audio thread may
    // still be using an older snapshot that does, so freeing is deferred.
    for (auto it = modules.begin(); it != modules.end();)
    {
        if (used.count (it->first) == 0)
        {
            retired.push_back ({ std::move (it->second), nullptr, nullptr, snapshot->generation });
            it = modules.erase (it);
        }
        else
            ++it;
    }

    for (auto it = routeStates.begin(); it != routeStates.end();)
    {
        if (usedRoutes.count (it->first) == 0)
        {
            retired.push_back ({ nullptr, std::move (it->second), nullptr, snapshot->generation });
            it = routeStates.erase (it);
        }
        else
            ++it;
    }

    snapshot->allocateScratch (spec);
    ++nextGeneration;
    return snapshot;
}

void GraphCompiler::publish (std::unique_ptr<EngineSnapshot> snapshot)
{
    auto* raw = snapshot.get();
    publishedSnapshots.push_back (std::move (snapshot));

    if (auto* neverSeen = exchange.post (raw))
        std::erase_if (publishedSnapshots, [neverSeen] (const auto& s) { return s.get() == neverSeen; });

    if (! audioActive)
        exchange.acquire();   // no callback is running: adopt it here so memory can be reclaimed

    collectGarbage();
}

void GraphCompiler::collectGarbage()
{
    const juce::ScopedLock sl (lock);
    const auto active = exchange.getActiveGeneration();

    std::erase_if (publishedSnapshots, [active] (const auto& s) { return s->generation < active; });
    std::erase_if (retired, [active] (const auto& r) { return active >= r.freeWhenActiveAtLeast; });
}

// -----------------------------------------------------------------------------
void GraphCompiler::setParameter (const juce::String& moduleId, const juce::String& paramId, float plainValue)
{
    const juce::ScopedLock sl (lock);
    if (auto it = modules.find (moduleId); it != modules.end())
        if (const auto index = it->second->getParams().indexOf (paramId); index >= 0)
            it->second->getParams().setPlain (index, plainValue);
}

void GraphCompiler::setModuleEnabled (const juce::String& moduleId, bool enabled)
{
    const juce::ScopedLock sl (lock);
    if (auto it = modules.find (moduleId); it != modules.end())
        it->second->setEnabled (enabled);
}

void GraphCompiler::setShape (const juce::String& moduleId, const std::vector<Breakpoint>& sanitisedPoints)
{
    const juce::ScopedLock sl (lock);
    if (auto it = modules.find (moduleId); it != modules.end())
        if (auto* lfo = dynamic_cast<LfoModule*> (it->second.get()))
            lfo->setShape (sanitisedPoints);
}

void GraphCompiler::setRouteParameters (const juce::String& routeId, float depth, bool bipolar)
{
    const juce::ScopedLock sl (lock);
    if (auto it = routeStates.find (routeId); it != routeStates.end())
    {
        it->second->depth.store (juce::jlimit (-1.0f, 1.0f, depth), std::memory_order_relaxed);
        it->second->bipolar.store (bipolar, std::memory_order_relaxed);
    }
}

void GraphCompiler::visitModule (const juce::String& moduleId, const std::function<void (Module&)>& visitor)
{
    const juce::ScopedLock sl (lock);
    if (auto it = modules.find (moduleId); it != modules.end())
        visitor (*it->second);
}

float GraphCompiler::getRouteDisplayAmount (const juce::String& routeId)
{
    const juce::ScopedLock sl (lock);
    if (auto it = routeStates.find (routeId); it != routeStates.end())
        return it->second->displayAmount.load (std::memory_order_relaxed);
    return 0.0f;
}

int GraphCompiler::getNumLiveModules()
{
    const juce::ScopedLock sl (lock);
    return (int) modules.size();
}

int GraphCompiler::getNumPendingFrees()
{
    const juce::ScopedLock sl (lock);
    return (int) retired.size() + juce::jmax (0, (int) publishedSnapshots.size() - 1);
}

uint64_t GraphCompiler::getLatestGeneration()
{
    const juce::ScopedLock sl (lock);
    return nextGeneration - 1;
}
} // namespace grim
