#pragma once

#include <juce_data_structures/juce_data_structures.h>

// =============================================================================
//  ValueTree vocabulary for the GRIM//AMP state document.
//
//  GRIMAMP  schemaVersion
//  ├─ HOST_PARAMS                      (AudioProcessorValueTreeState state)
//  ├─ GENERATORS                       ordered: order == render order
//  │   └─ MODULE id type name enabled [resource]
//  │       └─ MPARAM id value          (plain, human readable values)
//  ├─ MODULATORS
//  │   └─ MODULE id type="lfo" name enabled
//  │       ├─ MPARAM ...
//  │       └─ SHAPE gridX gridY
//  │           └─ POINT x y curve
//  ├─ MOD_ROUTES
//  │   └─ ROUTE id source target depth bipolar enabled
//  └─ FX_RACK                          ordered: order == processing order
//      ├─ MODULE id type name enabled  (an effect)
//      │   └─ MPARAM ...
//      └─ MODULE id type="split" ...   (a parallel container)
//          ├─ MPARAM ...
//          └─ BRANCH id
//              └─ MODULE ...           (nested effects or splits)
// =============================================================================
namespace grim::ids
{
#define GRIM_DECLARE_ID(name) inline const juce::Identifier name { #name };

    // Node types
    GRIM_DECLARE_ID (GRIMAMP)
    GRIM_DECLARE_ID (HOST_PARAMS)
    GRIM_DECLARE_ID (GENERATORS)
    GRIM_DECLARE_ID (MODULATORS)
    GRIM_DECLARE_ID (MOD_ROUTES)
    GRIM_DECLARE_ID (FX_RACK)
    GRIM_DECLARE_ID (MODULE)
    GRIM_DECLARE_ID (MPARAM)
    GRIM_DECLARE_ID (SHAPE)
    GRIM_DECLARE_ID (POINT)
    GRIM_DECLARE_ID (ROUTE)
    GRIM_DECLARE_ID (BRANCH)

    // Properties
    GRIM_DECLARE_ID (schemaVersion)
    GRIM_DECLARE_ID (id)
    GRIM_DECLARE_ID (type)
    GRIM_DECLARE_ID (name)
    GRIM_DECLARE_ID (enabled)
    GRIM_DECLARE_ID (value)
    GRIM_DECLARE_ID (x)
    GRIM_DECLARE_ID (y)
    GRIM_DECLARE_ID (curve)
    GRIM_DECLARE_ID (gridX)
    GRIM_DECLARE_ID (gridY)
    GRIM_DECLARE_ID (source)
    GRIM_DECLARE_ID (target)
    GRIM_DECLARE_ID (depth)
    GRIM_DECLARE_ID (bipolar)
    GRIM_DECLARE_ID (resource)

#undef GRIM_DECLARE_ID

    /** Current document schema. Bump it and add a step to StateLayout::migrate
        whenever the layout above changes incompatibly. */
    inline constexpr int currentSchemaVersion = 1;
}
