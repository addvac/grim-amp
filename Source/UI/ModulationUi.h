#pragma once

#include "UI/ModuleUi.h"
#include "Modulation/BreakpointShape.h"

namespace grim
{
/** A draggable modulation source label. Drop it on any knob to create a route. */
class SourceChip final : public juce::Component,
                         public juce::SettableTooltipClient
{
public:
    SourceChip (const juce::String& sourceId, const juce::String& label, juce::Colour colour);

    void paint (juce::Graphics&) override;
    void mouseDrag (const juce::MouseEvent&) override;

private:
    juce::String source, text;
    juce::Colour accent;
};

// =============================================================================
/**
    Drawable multi-breakpoint LFO editor.

    - Drag points (snapped to the grid; hold Alt for free placement).
    - Double-click empty space to add a point, double-click a point to delete it.
    - Drag the round handle in the middle of a segment up/down to bend it.
    - A playhead shows the live phase of the newest voice.
*/
class LfoEditor final : public juce::Component,
                        private juce::Timer,
                        private juce::ValueTree::Listener
{
public:
    LfoEditor (UiContext& context, juce::ValueTree lfoModule);
    ~LfoEditor() override;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    void timerCallback() override;
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override        { reload(); }
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override { reload(); }
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override { reload(); }

    void reload();
    void commit();
    juce::Rectangle<float> plotArea() const;
    juce::Point<float> toScreen (float x, float y) const;
    juce::Point<float> fromScreen (juce::Point<float> p) const;
    int hitPoint (juce::Point<float> p) const;
    int hitCurveHandle (juce::Point<float> p) const;

    UiContext& ctx;
    juce::ValueTree module, shape;
    std::vector<Breakpoint> points;
    int dragPoint = -1, dragCurve = -1;
    float dragStartCurve = 0.0f, dragStartY = 0.0f;
    float playhead = 0.0f;
    bool playheadVisible = false;
    bool committing = false;
};

// =============================================================================
/** LFO tabs + editor + LFO settings + the strip of draggable sources. */
class ModulationPanel final : public juce::Component
{
public:
    explicit ModulationPanel (UiContext& context);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void selectLfo (int index);

    UiContext& ctx;
    juce::OwnedArray<juce::TextButton> tabs;
    juce::TextButton addLfoButton { "+LFO" };
    juce::TextButton gridXButton, gridYButton;
    std::unique_ptr<LfoEditor> editor;
    std::unique_ptr<ModuleWindow> settings;
    std::unique_ptr<SourceChip> dragChip;    // "drag LFO n onto a knob", for the selected LFO
    juce::OwnedArray<SourceChip> chips;
    juce::Rectangle<int> chipCaption;
    int selected = 0;
};

// =============================================================================
/** The routing matrix: one row per route with depth, polarity and delete. */
class ModMatrixPanel final : public juce::Component
{
public:
    explicit ModMatrixPanel (UiContext& context);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct Row final : public juce::Component, private juce::Timer
    {
        Row (UiContext& c, juce::ValueTree routeNode);
        void paint (juce::Graphics&) override;
        void resized() override;
        void timerCallback() override;

        UiContext& ctx;
        juce::ValueTree route;
        juce::Slider depth { juce::Slider::LinearHorizontal, juce::Slider::NoTextBox };
        juce::ToggleButton bipolar { "BI" };
        juce::TextButton remove { "X" };
        float liveAmount = 0.0f;
    };

    UiContext& ctx;
    juce::Viewport viewport;
    juce::Component content;
    juce::OwnedArray<Row> rows;
};
} // namespace grim
