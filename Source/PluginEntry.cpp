#include "PluginProcessor.h"

// The one symbol the JUCE plug-in wrappers need. Kept out of the shared code
// so the headless test runner can link everything else.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new grim::GrimAmpProcessor();
}
