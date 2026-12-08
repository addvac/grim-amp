#include "Engine/StateController.h"
#include "Core/Ids.h"
#include "Core/ModuleRegistry.h"
#include "Core/StateLayout.h"
#include "Modulation/ModSources.h"

namespace grim
{
StateController::StateController (GraphCompiler& compilerToUse)
    : compiler (compilerToUse), root (StateLayout::createDefault())
{
    root.addListener (this);
    rebuildNow();
}

StateController::~StateController()
{
    cancelPendingUpdate();
    root.removeListener (this);
}

bool StateController::replaceState (const juce::ValueTree& newRoot)
{
    auto incoming = newRoot.createCopy();
    if (! StateLayout::migrateAndRepair (incoming))
        return false;

    {
        const juce::ScopedValueSetter<bool> svs (loading, true);
        root.copyPropertiesAndChildrenFrom (incoming, nullptr);
    }

    undoManager.clearUndoHistory();
    rebuildNow();
    return true;
}

void StateController::rebuildNow()
{
    cancelPendingUpdate();
    compiler.compile (GraphDescription::fromValueTree (root));
    sendChangeMessage();   // editors rebuild their module windows
}

void StateController::handleAsyncUpdate()
{
    compiler.compile (GraphDescription::fromValueTree (root));
    sendChangeMessage();
}

void StateController::structureChanged()
{
    if (! loading)
        triggerAsyncUpdate();
}

void StateController::pushShape (const juce::ValueTree& shapeNode)
{
    if (loading || ! shapeNode.hasType (ids::SHAPE))
        return;

    compiler.setShape (shapeNode.getParent()[ids::id].toString(), BreakpointShape::fromValueTree (shapeNode));
}

// -----------------------------------------------------------------------------
void StateController::valueTreePropertyChanged (juce::ValueTree& tree, const juce::Identifier& property)
{
    if (loading)
        return;

    if (tree.hasType (ids::MPARAM) && property == ids::value)
    {
        compiler.setParameter (tree.getParent()[ids::id].toString(), tree[ids::id].toString(), (float) tree[ids::value]);
    }
    else if (tree.hasType (ids::MODULE))
    {
        if (property == ids::enabled)
            compiler.setModuleEnabled (tree[ids::id].toString(), (bool) tree[ids::enabled]);
        else if (property == ids::type || property == ids::id || property == ids::resource)
            structureChanged();
    }
    else if (tree.hasType (ids::POINT))
    {
        pushShape (tree.getParent());
    }
    else if (tree.hasType (ids::ROUTE))
    {
        if (property == ids::depth || property == ids::bipolar)
            compiler.setRouteParameters (tree[ids::id].toString(), (float) tree[ids::depth], (bool) tree[ids::bipolar]);
        else
            structureChanged();
    }
}

void StateController::valueTreeChildAdded (juce::ValueTree& parent, juce::ValueTree&)
{
    if (parent.hasType (ids::SHAPE))
        pushShape (parent);
    else
        structureChanged();
}

void StateController::valueTreeChildRemoved (juce::ValueTree& parent, juce::ValueTree&, int)
{
    if (parent.hasType (ids::SHAPE))
        pushShape (parent);
    else
        structureChanged();
}

void StateController::valueTreeChildOrderChanged (juce::ValueTree& parent, int, int)
{
    if (parent.hasType (ids::SHAPE))
        pushShape (parent);
    else
        structureChanged();
}

void StateController::valueTreeRedirected (juce::ValueTree&)
{
    structureChanged();
}

// -----------------------------------------------------------------------------
juce::String StateController::addModule (juce::StringRef typeId, int index)
{
    const auto* type = ModuleRegistry::findType (typeId);
    if (type == nullptr)
        return {};

    const auto& section = type->kind == ModuleKind::generator ? ids::GENERATORS
                        : type->kind == ModuleKind::modulator ? ids::MODULATORS
                                                              : ids::FX_RACK;
    auto container = root.getChildWithName (section);

    // Number new modules per section: "OSC 2", "LFO 3", ...
    const auto prefix = type->kind == ModuleKind::generator ? juce::String ("OSC")
                      : type->kind == ModuleKind::modulator ? juce::String ("LFO")
                                                            : juce::String (type->displayName);
    auto module = StateLayout::createModule (*type, prefix + " " + juce::String (container.getNumChildren() + 1));
    container.addChild (module, index, &undoManager);
    return module[ids::id].toString();
}

juce::String StateController::addFxModule (juce::StringRef typeId, const juce::String& branchId, int index)
{
    const auto* type = ModuleRegistry::findType (typeId);
    if (type == nullptr || (type->kind != ModuleKind::effect && type->kind != ModuleKind::split))
        return {};

    juce::ValueTree container = root.getChildWithName (ids::FX_RACK);

    if (branchId.isNotEmpty())
    {
        std::function<juce::ValueTree (const juce::ValueTree&)> findBranch = [&] (const juce::ValueTree& node)
        {
            for (const auto& child : node)
            {
                if (child.hasType (ids::BRANCH) && child[ids::id].toString() == branchId)
                    return child;
                if (auto found = findBranch (child); found.isValid())
                    return found;
            }
            return juce::ValueTree {};
        };

        container = findBranch (container);
        if (! container.isValid())
            return {};
    }

    auto module = StateLayout::createModule (*type);
    if (type->kind == ModuleKind::split)
    {
        const auto numBranches = juce::String (type->typeId) == "multiband" ? 3 : 2;
        for (int b = 0; b < numBranches; ++b)
            module.appendChild (StateLayout::createBranch(), nullptr);
    }

    container.addChild (module, index, &undoManager);
    return module[ids::id].toString();
}

juce::String StateController::addBranch (const juce::String& splitId)
{
    auto split = StateLayout::findModule (root, splitId);
    const auto* type = ModuleRegistry::findType (split[ids::type].toString());

    if (type == nullptr || type->kind != ModuleKind::split)
        return {};

    int numBranches = 0;
    for (const auto& child : split)
        numBranches += child.hasType (ids::BRANCH) ? 1 : 0;

    if (numBranches >= (int) kMaxSplitBranches)
        return {};

    auto branch = StateLayout::createBranch();
    split.appendChild (branch, &undoManager);
    return branch[ids::id].toString();
}

bool StateController::removeModule (const juce::String& moduleId)
{
    auto module = StateLayout::findModule (root, moduleId);
    if (! module.isValid())
        return false;

    undoManager.beginNewTransaction ("Remove module");

    // Routes from or to the module (and to anything nested inside a split).
    std::vector<juce::String> removedIds { moduleId };
    std::function<void (const juce::ValueTree&)> collect = [&] (const juce::ValueTree& node)
    {
        for (const auto& child : node)
        {
            if (child.hasType (ids::MODULE))
                removedIds.push_back (child[ids::id].toString());
            collect (child);
        }
    };
    collect (module);

    auto routes = root.getChildWithName (ids::MOD_ROUTES);
    for (int i = routes.getNumChildren(); --i >= 0;)
    {
        const auto route = routes.getChild (i);
        const auto targetModule = ModAddress::splitTarget (route[ids::target].toString()).first;
        const auto sourceModule = ModAddress::moduleIdFromSource (route[ids::source].toString());

        for (const auto& id : removedIds)
            if (id == targetModule || id == sourceModule)
            {
                routes.removeChild (i, &undoManager);
                break;
            }
    }

    module.getParent().removeChild (module, &undoManager);
    return true;
}

bool StateController::moveModule (const juce::String& moduleId, int newIndex)
{
    auto module = StateLayout::findModule (root, moduleId);
    if (! module.isValid())
        return false;

    auto parent = module.getParent();
    newIndex = juce::jlimit (0, parent.getNumChildren() - 1, newIndex);
    parent.moveChild (parent.indexOf (module), newIndex, &undoManager);
    return true;
}

juce::ValueTree StateController::findRoute (const juce::String& routeId) const
{
    return root.getChildWithName (ids::MOD_ROUTES).getChildWithProperty (ids::id, routeId);
}

juce::String StateController::addRoute (const juce::String& source, const juce::String& target, float depth, bool bipolar)
{
    auto route = StateLayout::createRoute (source, target, depth, bipolar);
    root.getChildWithName (ids::MOD_ROUTES).appendChild (route, &undoManager);
    return route[ids::id].toString();
}

bool StateController::removeRoute (const juce::String& routeId)
{
    auto route = findRoute (routeId);
    if (! route.isValid())
        return false;

    route.getParent().removeChild (route, &undoManager);
    return true;
}

bool StateController::setRouteDepth (const juce::String& routeId, float depth)
{
    auto route = findRoute (routeId);
    if (! route.isValid())
        return false;

    route.setProperty (ids::depth, juce::jlimit (-1.0f, 1.0f, depth), &undoManager);
    return true;
}

bool StateController::setParameter (const juce::String& moduleId, const juce::String& paramId, float plainValue)
{
    auto param = StateLayout::findParam (StateLayout::findModule (root, moduleId), paramId);
    if (! param.isValid())
        return false;

    param.setProperty (ids::value, plainValue, &undoManager);
    return true;
}

bool StateController::setModuleEnabled (const juce::String& moduleId, bool enabled)
{
    auto module = StateLayout::findModule (root, moduleId);
    if (! module.isValid())
        return false;

    module.setProperty (ids::enabled, enabled, &undoManager);
    return true;
}

bool StateController::setShape (const juce::String& moduleId, std::vector<Breakpoint> points)
{
    auto shape = StateLayout::findModule (root, moduleId).getChildWithName (ids::SHAPE);
    if (! shape.isValid())
        return false;

    BreakpointShape::sanitise (points);

    {
        // One rebuild of the table for the whole point list, not one per POINT.
        const juce::ScopedValueSetter<bool> svs (loading, true);
        BreakpointShape::writeToValueTree (points, shape, &undoManager);
    }

    pushShape (shape);
    return true;
}
} // namespace grim
