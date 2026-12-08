#pragma once

#include "Engine/StateController.h"
#include "UI/WinampLookAndFeel.h"

namespace grim
{
/** Display names for choice parameters ("OFF", "OSC 1", "LP 24", ...). */
juce::StringArray getChoiceNames (const juce::String& typeId, const ParamSpec& spec);

/** Human-readable name of a modulation source string ("LFO 2", "VELOCITY"). */
juce::String describeSource (const juce::ValueTree& root, const juce::String& source);

/** "OSC 1 > LEVEL" for a route target string. */
juce::String describeTarget (const juce::ValueTree& root, const juce::String& target);

/** Shared context every panel needs. */
struct UiContext
{
    StateController& state;
    GraphCompiler& compiler;
    std::function<int()> activeVoices;   // notes sounding right now (for playheads)
};

// =============================================================================
/**
    One module parameter: a rotary knob (or an LCD combo for choices) bound
    two-way to its MPARAM node, a pixel-font caption, and a drop target for
    modulation sources (drag a source chip onto it to create a route).
*/
class ParamKnob final : public juce::Component,
                        public juce::SettableTooltipClient,
                        public juce::DragAndDropTarget,
                        private juce::ValueTree::Listener
{
public:
    ParamKnob (UiContext& context, juce::ValueTree moduleNode, const ModuleTypeInfo& type, int paramIndex);
    ~ParamKnob() override;

    void setModulationDisplay (float normalised);
    int getParamIndex() const noexcept { return index; }

    void paint (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override { dragHover = true; repaint(); }
    void itemDragExit (const SourceDetails&) override  { dragHover = false; repaint(); }
    void itemDropped (const SourceDetails&) override;

private:
    /** Invisible except for a small cyan handle at the end of the modulation range:
        drag it to set the depth of the knob's newest route, right-click for options.
        Clicks anywhere else fall through to the knob. */
    class DepthHandle final : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        explicit DepthHandle (ParamKnob& owner);
        bool hitTest (int x, int y) override;
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        juce::Point<float> handlePoint() const;
    private:
        ParamKnob& knob;
        float startDepth = 0.0f;
        bool dragging = false;
    };

    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override        { updateModulation(); }
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override { updateModulation(); }
    juce::ValueTree findRoute() const;   // newest enabled route targeting this parameter
    void updateModulation();

    UiContext& ctx;
    juce::ValueTree module, param, routes;
    std::unique_ptr<DepthHandle> depthHandle;
    juce::String targetAddress;
    const ParamSpec& spec;
    juce::String typeId;
    int index;
    std::unique_ptr<juce::Slider> slider;
    std::unique_ptr<juce::ComboBox> combo;
    bool dragHover = false;
};

// =============================================================================
class ChainView;
class ModuleVisual;

/**
    A Winamp-style sub-window for one module: striped title bar, power LED,
    move/remove buttons, an optional resource selector (wavetable, sample,
    IR) and a grid of ParamKnobs. Split modules show their branches as
    nested chains beneath.
*/
class ModuleWindow final : public juce::Component,
                           private juce::Timer
{
public:
    ModuleWindow (UiContext& context, juce::ValueTree moduleNode);
    ~ModuleWindow() override;

    /** Height needed at the given width (knob grid + nested branches). */
    int getIdealHeight (int width) const;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void showResourceMenu();
    int knobRows (int width) const;

    UiContext& ctx;
    juce::ValueTree module;
    const ModuleTypeInfo* type = nullptr;

    juce::ToggleButton power;
    juce::TextButton upButton { "<" }, downButton { ">" }, removeButton { "X" }, addBranchButton { "+LANE" };
    juce::TextButton resourceButton;
    juce::OwnedArray<ParamKnob> knobs;
    juce::OwnedArray<ChainView> branches;
    std::unique_ptr<ModuleVisual> visual;
    std::unique_ptr<juce::FileChooser> chooser;

    static constexpr int titleHeight = 16;
    static constexpr int toolbarHeight = 20;
    static constexpr int knobWidth = 58;
    static constexpr int knobHeight = 66;
    static constexpr int visualHeight = 112;
};

// =============================================================================
/**
    A vertical list of module windows for one container: the GENERATORS
    section, the FX_RACK, or a split's BRANCH. Ends with an "add" button
    offering the module types that fit the container.
*/
class ChainView final : public juce::Component
{
public:
    ChainView (UiContext& context, juce::ValueTree containerNode, bool isGeneratorSection);

    int getIdealHeight (int width) const;
    void resized() override;
    void paint (juce::Graphics&) override;

private:
    void showAddMenu();
    int layout (int width, bool apply);

    UiContext& ctx;
    juce::ValueTree container;
    bool generators;
    juce::OwnedArray<ModuleWindow> windows;
    juce::TextButton addButton;
};
} // namespace grim
