#include "Core/ModuleRegistry.h"
#include "Fx/CoreFx.h"
#include "Fx/Filters.h"
#include "Fx/Distortion.h"
#include "Fx/Multiband.h"
#include "Fx/Convolver.h"
#include "Fx/StandardFx.h"
#include "Generators/Granulator.h"
#include "Generators/NoiseFoley.h"
#include "Generators/WavetableOscillator.h"
#include "Generators/PrimitiveOscillator.h"
#include "Modulation/LfoModule.h"
#include <array>

namespace grim::ModuleRegistry
{
namespace
{
    const std::array<const ModuleTypeInfo*, 18> allTypes {
        // Generators
        &PrimitiveOscillator::typeInfo,
        &WavetableOscillator::typeInfo,
        &Granulator::typeInfo,
        &NoiseFoley::typeInfo,
        // Modulators
        &LfoModule::typeInfo,
        // Effects
        &FilterFx::typeInfo,
        &FormantFx::typeInfo,
        &CombFx::typeInfo,
        &DistortionFx::typeInfo,
        &OttFx::typeInfo,
        &ConvolverFx::typeInfo,
        &EqFx::typeInfo,
        &CompressorFx::typeInfo,
        &DelayFx::typeInfo,
        &ReverbFx::typeInfo,
        &UtilityFx::typeInfo,
        // Containers
        &ParallelSplit::typeInfo,
        &MultibandSplit::typeInfo,
    };
}

std::span<const ModuleTypeInfo* const> getAllTypes() noexcept
{
    return allTypes;
}

const ModuleTypeInfo* findType (juce::StringRef typeId) noexcept
{
    for (const auto* info : allTypes)
        if (typeId == juce::StringRef (info->typeId))
            return info;

    return nullptr;
}
} // namespace grim::ModuleRegistry
