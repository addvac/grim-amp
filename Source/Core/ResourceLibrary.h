#pragma once

#include "Core/Resources.h"

namespace grim::ResourceLibrary
{
/** Built-in content, synthesised at load time so the plug-in ships without
    sample files. Keys are "builtin:<name>"; any other key is a file path. */
juce::StringArray getBuiltInWavetables();
juce::StringArray getBuiltInSamples();
juce::StringArray getBuiltInImpulses();

/** Message thread. Never returns nullptr: unreadable keys fall back to the first built-in. */
std::unique_ptr<WavetableData> loadWavetable (const juce::String& key);
std::unique_ptr<SampleData> loadSample (const juce::String& key);
std::unique_ptr<SampleData> loadImpulse (const juce::String& key);

/** Builds all mip levels from single-cycle frames of WavetableData::frameSize samples. */
std::unique_ptr<WavetableData> makeWavetable (const std::vector<std::vector<float>>& frames, const juce::String& key);
}
