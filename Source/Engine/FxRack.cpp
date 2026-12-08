#include "Engine/FxRack.h"
#include "Modulation/ModulationEngine.h"
#include <array>

namespace grim::FxRack
{
void process (EngineSnapshot& snapshot, std::vector<CompiledFxNode>& chain,
              juce::dsp::AudioBlock<float> block, double sampleRate, double bpm) noexcept
{
    const auto numSamples = block.getNumSamples();
    const auto numChannels = juce::jmin ((size_t) 2, block.getNumChannels());

    for (auto& node : chain)
    {
        if (! node.module->isEnabled())
            continue;

        const FxRenderContext ctx { sampleRate, ModulationEngine::globalParams (snapshot, node.destOffset), bpm };

        if (node.effect != nullptr)
        {
            node.effect->process (ctx, block);
            continue;
        }

        if (node.split == nullptr || node.branches.empty())
            continue;

        std::array<juce::dsp::AudioBlock<float>, kMaxSplitBranches> branchBlocks;
        const auto numBranches = juce::jmin (node.branches.size(), branchBlocks.size());

        for (size_t b = 0; b < numBranches; ++b)
            branchBlocks[b] = juce::dsp::AudioBlock<float> (node.branches[b].buffer)
                                  .getSubsetChannelBlock (0, numChannels)
                                  .getSubBlock (0, numSamples);

        const std::span<juce::dsp::AudioBlock<float>> branches { branchBlocks.data(), numBranches };
        node.split->split (ctx, juce::dsp::AudioBlock<const float> (block), branches);

        for (size_t b = 0; b < numBranches; ++b)
            process (snapshot, node.branches[b].nodes, branchBlocks[b], sampleRate, bpm);

        node.split->merge (ctx, branches, block);
    }
}
} // namespace grim::FxRack
