// Renders the editor (SYNTH and FX tabs) to PNG files, for checking the layout
// without a DAW. Usage: GrimAmpSnapshot <output-folder>  (needs a display, e.g. xvfb-run)
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Core/Ids.h"
#include "Modulation/ModSources.h"

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juce;
    const juce::File out (argc > 1 ? juce::String (argv[1]) : juce::File::getCurrentWorkingDirectory().getFullPathName());

    grim::GrimAmpProcessor proc;
    proc.setPlayConfigDetails (0, 2, 48000.0, 512);
    proc.prepareToPlay (48000.0, 512);

    auto& state = proc.getStateController();
    state.addModule ("wavetable");
    state.addModule ("granular");
    state.addModule ("noise");
    const auto filterId = state.addFxModule ("filter");
    const auto lfoId = state.getRoot().getChildWithName (grim::ids::MODULATORS).getChild (0)[grim::ids::id].toString();
    state.addRoute (grim::ModAddress::forModule (lfoId), grim::ModAddress::target (filterId, "cutoff"), 0.3f, false);
    state.addRoute (grim::ModAddress::forModule (lfoId), grim::ModAddress::target (filterId, "resonance"), 0.2f, true);
    for (auto* fx : { "distortion", "comb", "formant", "eq", "ott", "compressor", "delay", "reverb", "convolver", "utility", "multiband" })
        state.addFxModule (fx);
    state.rebuildNow();

    std::unique_ptr<juce::AudioProcessorEditor> editor (proc.createEditor());
    editor->setVisible (true);
    for (int i = 0; i < 20; ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);

    auto* tabs = dynamic_cast<grim::GrimAmpEditor*> (editor.get());
    auto shoot = [&] (const juce::String& name)
    {
        for (int i = 0; i < 20; ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (40);
        auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);
        juce::FileOutputStream stream (out.getChildFile (name));
        stream.setPosition (0);
        stream.truncate();
        juce::PNGImageFormat().writeImageToStream (image, stream);
        std::printf ("wrote %s\n", out.getChildFile (name).getFullPathName().toRawUTF8());

        // The whole visible rack, beyond the scroll area.
        for (auto* child : editor->getChildren())
            if (auto* view = dynamic_cast<juce::Viewport*> (child); view != nullptr && view->isVisible() && view->getViewedComponent() != nullptr)
            {
                auto* rack = view->getViewedComponent();
                auto full = rack->createComponentSnapshot (rack->getLocalBounds(), true, 1.0f);
                juce::FileOutputStream rs (out.getChildFile ("rack-" + name));
                rs.setPosition (0);
                rs.truncate();
                juce::PNGImageFormat().writeImageToStream (full, rs);
            }
    };

    shoot ("synth.png");
    if (tabs != nullptr)
        tabs->showPageForTesting (1);
    shoot ("fx.png");
    editor = nullptr;
    proc.releaseResources();
    return 0;
}
