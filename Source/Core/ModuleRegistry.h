#pragma once

#include "Engine/Module.h"

namespace grim::ModuleRegistry
{
/** Every module type the engine can build. Adding a type = one line here. */
std::span<const ModuleTypeInfo* const> getAllTypes() noexcept;

/** nullptr when the type is unknown (e.g. a preset from a newer build). */
const ModuleTypeInfo* findType (juce::StringRef typeId) noexcept;
}
