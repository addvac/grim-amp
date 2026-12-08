#include "Core/StateLayout.h"
#include "Core/ModuleRegistry.h"
#include "Modulation/BreakpointShape.h"
#include <set>

namespace grim::StateLayout
{
juce::String makeUniqueId()
{
    // Short, readable in preset files, unique enough for one document.
    return juce::Uuid().toDashedString().substring (0, 8);
}

juce::ValueTree createModule (const ModuleTypeInfo& type, const juce::String& displayName)
{
    juce::ValueTree module { ids::MODULE };
    module.setProperty (ids::id, makeUniqueId(), nullptr)
          .setProperty (ids::type, juce::String (type.typeId), nullptr)
          .setProperty (ids::name, displayName.isNotEmpty() ? displayName : juce::String (type.displayName), nullptr)
          .setProperty (ids::enabled, true, nullptr);

    if (type.defaultResource != nullptr)
        module.setProperty (ids::resource, juce::String (type.defaultResource), nullptr);

    for (const auto& spec : type.params)
    {
        juce::ValueTree param { ids::MPARAM };
        param.setProperty (ids::id, juce::String (spec.id), nullptr)
             .setProperty (ids::value, spec.defaultValue, nullptr);
        module.appendChild (param, nullptr);
    }

    if (type.hasShape)
    {
        juce::ValueTree shape { ids::SHAPE };
        shape.setProperty (ids::gridX, 16, nullptr).setProperty (ids::gridY, 8, nullptr);
        BreakpointShape::writeToValueTree (BreakpointShape::makeDefault(), shape, nullptr);
        module.appendChild (shape, nullptr);
    }

    return module;
}

juce::ValueTree createRoute (const juce::String& source, const juce::String& target, float depth, bool bipolar)
{
    juce::ValueTree route { ids::ROUTE };
    route.setProperty (ids::id, makeUniqueId(), nullptr)
         .setProperty (ids::source, source, nullptr)
         .setProperty (ids::target, target, nullptr)
         .setProperty (ids::depth, juce::jlimit (-1.0f, 1.0f, depth), nullptr)
         .setProperty (ids::bipolar, bipolar, nullptr)
         .setProperty (ids::enabled, true, nullptr);
    return route;
}

juce::ValueTree createBranch()
{
    juce::ValueTree branch { ids::BRANCH };
    branch.setProperty (ids::id, makeUniqueId(), nullptr);
    return branch;
}

juce::ValueTree createDefault()
{
    juce::ValueTree root { ids::GRIMAMP };
    root.setProperty (ids::schemaVersion, ids::currentSchemaVersion, nullptr);

    juce::ValueTree generators { ids::GENERATORS };
    generators.appendChild (createModule (*ModuleRegistry::findType ("primitive"), "OSC 1"), nullptr);

    juce::ValueTree modulators { ids::MODULATORS };
    modulators.appendChild (createModule (*ModuleRegistry::findType ("lfo"), "LFO 1"), nullptr);

    root.appendChild (generators, nullptr);
    root.appendChild (modulators, nullptr);
    root.appendChild (juce::ValueTree { ids::MOD_ROUTES }, nullptr);
    root.appendChild (juce::ValueTree { ids::FX_RACK }, nullptr);
    return root;
}

juce::ValueTree findParam (const juce::ValueTree& moduleNode, const juce::String& paramId)
{
    return moduleNode.getChildWithProperty (ids::id, paramId).hasType (ids::MPARAM)
               ? moduleNode.getChildWithProperty (ids::id, paramId)
               : juce::ValueTree {};
}

juce::ValueTree findModule (const juce::ValueTree& root, const juce::String& moduleId)
{
    for (const auto& child : root)
    {
        if (child.hasType (ids::MODULE) && child[ids::id].toString() == moduleId)
            return child;

        if (child.hasType (ids::GENERATORS) || child.hasType (ids::MODULATORS) || child.hasType (ids::FX_RACK)
            || child.hasType (ids::BRANCH) || child.hasType (ids::MODULE))
            if (auto found = findModule (child, moduleId); found.isValid())
                return found;
    }

    return {};
}

// =============================================================================
namespace
{
    void ensureSection (juce::ValueTree& root, const juce::Identifier& type)
    {
        if (! root.getChildWithName (type).isValid())
            root.appendChild (juce::ValueTree { type }, nullptr);
    }

    void repairModule (juce::ValueTree& module, std::set<juce::String>& seenIds)
    {
        auto moduleId = module[ids::id].toString();
        if (moduleId.isEmpty() || seenIds.count (moduleId) > 0)
        {
            moduleId = makeUniqueId();
            module.setProperty (ids::id, moduleId, nullptr);
        }
        seenIds.insert (moduleId);

        if (! module.hasProperty (ids::enabled))
            module.setProperty (ids::enabled, true, nullptr);

        const auto* type = ModuleRegistry::findType (module[ids::type].toString());
        if (type == nullptr)
            return;   // unknown type: keep verbatim, the compiler skips it

        if (! module.hasProperty (ids::name))
            module.setProperty (ids::name, juce::String (type->displayName), nullptr);

        for (const auto& spec : type->params)
        {
            auto param = findParam (module, spec.id);
            if (! param.isValid())
            {
                param = juce::ValueTree { ids::MPARAM };
                param.setProperty (ids::id, juce::String (spec.id), nullptr);
                module.appendChild (param, nullptr);
            }

            const auto range = spec.makeRange();
            const auto raw = param[ids::value];
            const auto value = raw.isVoid() ? spec.defaultValue : (float) raw;
            param.setProperty (ids::value, range.snapToLegalValue (juce::jlimit (range.start, range.end, value)), nullptr);
        }

        if (type->hasShape)
        {
            auto shape = module.getChildWithName (ids::SHAPE);
            if (! shape.isValid())
            {
                shape = juce::ValueTree { ids::SHAPE };
                shape.setProperty (ids::gridX, 16, nullptr).setProperty (ids::gridY, 8, nullptr);
                module.appendChild (shape, nullptr);
            }

            auto points = BreakpointShape::fromValueTree (shape);   // sanitised
            BreakpointShape::writeToValueTree (points, shape, nullptr);
        }
    }

    void repairRack (juce::ValueTree& container, std::set<juce::String>& seenIds)
    {
        for (int i = container.getNumChildren(); --i >= 0;)
        {
            auto child = container.getChild (i);

            if (! child.hasType (ids::MODULE))
            {
                container.removeChild (i, nullptr);
                continue;
            }

            repairModule (child, seenIds);

            const auto* type = ModuleRegistry::findType (child[ids::type].toString());
            if (type == nullptr)
                continue;

            if (type->kind != ModuleKind::effect && type->kind != ModuleKind::split)
            {
                container.removeChild (i, nullptr);
                continue;
            }

            for (int b = child.getNumChildren(); --b >= 0;)
            {
                auto branch = child.getChild (b);
                if (! branch.hasType (ids::BRANCH))
                    continue;

                if (type->kind != ModuleKind::split)
                {
                    child.removeChild (b, nullptr);
                    continue;
                }

                if (branch[ids::id].toString().isEmpty())
                    branch.setProperty (ids::id, makeUniqueId(), nullptr);

                repairRack (branch, seenIds);
            }
        }
    }

    void repairSection (juce::ValueTree& section, ModuleKind expectedKind, std::set<juce::String>& seenIds)
    {
        for (int i = section.getNumChildren(); --i >= 0;)
        {
            auto child = section.getChild (i);
            const auto* type = ModuleRegistry::findType (child[ids::type].toString());

            if (! child.hasType (ids::MODULE) || (type != nullptr && type->kind != expectedKind))
            {
                section.removeChild (i, nullptr);
                continue;
            }

            repairModule (child, seenIds);
        }
    }
}

bool migrateAndRepair (juce::ValueTree& root)
{
    if (! root.hasType (ids::GRIMAMP))
        return false;

    const auto version = (int) root.getProperty (ids::schemaVersion, 1);
    if (version > ids::currentSchemaVersion)
    {
        DBG ("GRIM//AMP: loading a preset from a newer schema (" << version << "), unknown data is kept");
    }

    // Schema steps go here, in order: if (version < 2) { ...; } and so on.
    root.setProperty (ids::schemaVersion, juce::jmax (version, ids::currentSchemaVersion), nullptr);

    ensureSection (root, ids::GENERATORS);
    ensureSection (root, ids::MODULATORS);
    ensureSection (root, ids::MOD_ROUTES);
    ensureSection (root, ids::FX_RACK);

    std::set<juce::String> seenIds;
    auto generators = root.getChildWithName (ids::GENERATORS);
    auto modulators = root.getChildWithName (ids::MODULATORS);
    auto rack = root.getChildWithName (ids::FX_RACK);
    auto routes = root.getChildWithName (ids::MOD_ROUTES);

    repairSection (generators, ModuleKind::generator, seenIds);
    repairSection (modulators, ModuleKind::modulator, seenIds);
    repairRack (rack, seenIds);

    for (int i = routes.getNumChildren(); --i >= 0;)
    {
        auto route = routes.getChild (i);
        if (! route.hasType (ids::ROUTE) || route[ids::source].toString().isEmpty()
            || ! route[ids::target].toString().containsChar ('/'))
        {
            routes.removeChild (i, nullptr);
            continue;
        }

        if (route[ids::id].toString().isEmpty() || seenIds.count (route[ids::id].toString()) > 0)
            route.setProperty (ids::id, makeUniqueId(), nullptr);
        seenIds.insert (route[ids::id].toString());

        route.setProperty (ids::depth, juce::jlimit (-1.0f, 1.0f, (float) route.getProperty (ids::depth, 0.0f)), nullptr);
        if (! route.hasProperty (ids::bipolar)) route.setProperty (ids::bipolar, false, nullptr);
        if (! route.hasProperty (ids::enabled)) route.setProperty (ids::enabled, true, nullptr);
    }

    return true;
}
} // namespace grim::StateLayout
