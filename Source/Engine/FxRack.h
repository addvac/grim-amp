#pragma once

#include "Engine/EngineSnapshot.h"

namespace grim::FxRack
{
/**
    Runs a compiled serial chain in place. Splits fan the signal out into their
    preallocated branch buffers, run each branch's own chain (recursively), and
    merge back. Disabled modules are bypassed without losing their state.
    Real-time safe: no allocation, recursion depth bounded by the document.
*/
void process (EngineSnapshot& snapshot, std::vector<CompiledFxNode>& chain,
              juce::dsp::AudioBlock<float> block, double sampleRate, double bpm) noexcept;
}
