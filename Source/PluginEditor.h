#pragma once

#include "PluginProcessor.h"
#include "UI/ModuleUi.h"
#include "UI/ModulationUi.h"
#include "UI/Visualisers.h"
#include "UI/WinampLookAndFeel.h"

namespace grim
{
/**
    GRIM//AMP editor, laid out like a stack of docked player windows:

      MAIN (marquee LCD, cycle-locked scope, spectrum, LED meters, voice and
      amp-envelope controls, 8 macros) | tabs: SYNTH (generators) / FX (chain)
      MODULATION (LFO tabs, breakpoint editor, source chips) | MOD MATRIX

    Racks are rebuilt whenever the patch structure changes; parameter edits
    flow through two-way ValueTree bindings, never through a rebuild.
*/
class GrimAmpEditor final : public juce::AudioProcessorEditor,
                            public juce::DragAndDropContainer,
                            private juce::ChangeListener,
                            private juce::Timer
{
public:
    explicit GrimAmpEditor (GrimAmpProcessor&);
    ~GrimAmpEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Switches between SYNTH (0) and FX (1), as the tab buttons do. */
    void showPageForTesting (int newPage) { showPage (newPage); }

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void dragOperationStarted (const juce::DragAndDropTarget::SourceDetails&) override { repaint(); }
    void dragOperationEnded (const juce::DragAndDropTarget::SourceDetails&) override   { repaint(); }
    void timerCallback() override;
    void rebuildRacks();
    void showPage (int newPage);
    juce::Slider& addHostKnob (const juce::String& paramId, const juce::String& caption);
    juce::ComboBox& addHostCombo (const juce::String& paramId, const juce::String& caption);

    GrimAmpProcessor& processor;
    WinampLookAndFeel lookAndFeel;
    juce::TooltipWindow tooltips { this, 600 };
    UiContext ctx;

    AnalysisFeed feed;
    Oscilloscope scope { feed };
    SpectrumAnalyser spectrum { feed };
    LedMeter meterL, meterR;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    juce::OwnedArray<juce::Slider> hostKnobs;
    juce::OwnedArray<juce::ComboBox> hostCombos;
    juce::StringArray hostCaptions, comboCaptions;
    juce::OwnedArray<SliderAttachment> sliderAttachments;
    juce::OwnedArray<ComboAttachment> comboAttachments;
    juce::OwnedArray<SourceChip> macroChips;
    juce::TextButton undoButton { "UNDO" }, redoButton { "REDO" };
    juce::TextButton synthTab { "SYNTH" }, fxTab { "FX" };
    int page = 0;   // 0 = SYNTH (generators), 1 = FX chain

    juce::Viewport generatorView, fxView;
    std::unique_ptr<ChainView> generatorChain, fxChain;
    std::unique_ptr<ModulationPanel> modulation;
    std::unique_ptr<ModMatrixPanel> matrix;

    juce::Rectangle<int> mainArea, rackArea, tabArea;
    int marqueeOffset = 0;
    juce::String marqueeText;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GrimAmpEditor)
};
} // namespace grim
