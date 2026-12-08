#include "PluginEditor.h"
#include "Core/Ids.h"
#include "UI/PixelFont.h"

namespace grim
{
namespace
{
    constexpr int editorWidth = 1320;
    constexpr int editorHeight = 860;
    constexpr int mainWidth = 300;
    constexpr int bottomHeight = 250;
    constexpr int knobSize = 46;
}

GrimAmpEditor::GrimAmpEditor (GrimAmpProcessor& p)
    : AudioProcessorEditor (p), processor (p),
      ctx { p.getStateController(), p.getCompiler(), [&p] { return p.getNumActiveVoices(); } },
      feed (p.getAnalysis())
{
    setLookAndFeel (&lookAndFeel);

    for (auto* c : { (juce::Component*) &scope, (juce::Component*) &spectrum,
                     (juce::Component*) &meterL, (juce::Component*) &meterR })
        addAndMakeVisible (c);

    addHostKnob ("masterGain", "MASTER");
    addHostKnob ("polyphony", "VOICES");
    addHostKnob ("glide", "GLIDE");
    addHostKnob ("bendRange", "BEND");
    addHostKnob ("ampVelocity", "VEL");
    addHostKnob ("ampAttack", "ATK");
    addHostKnob ("ampDecay", "DEC");
    addHostKnob ("ampSustain", "SUS");
    addHostKnob ("ampRelease", "REL");
    addHostCombo ("voiceMode", "MODE");
    addHostCombo ("oversampling", "OSC OS");

    for (int i = 0; i < kNumMacros; ++i)
    {
        addHostKnob ("macro" + juce::String (i + 1), "");
        addAndMakeVisible (macroChips.add (new SourceChip ("macro:" + juce::String (i + 1), "M" + juce::String (i + 1), Skin::amber)));
    }

    auto& undo = ctx.state.getUndoManager();
    undoButton.onClick = [&undo] { undo.undo(); };
    redoButton.onClick = [&undo] { undo.redo(); };
    addAndMakeVisible (undoButton);
    addAndMakeVisible (redoButton);

    for (auto* tab : { &synthTab, &fxTab })
    {
        tab->setClickingTogglesState (true);
        tab->setRadioGroupId (0x6a11);
        addAndMakeVisible (*tab);
    }
    synthTab.setToggleState (true, juce::dontSendNotification);
    synthTab.onClick = [this] { if (synthTab.getToggleState()) showPage (0); };
    fxTab.onClick = [this] { if (fxTab.getToggleState()) showPage (1); };
    synthTab.setTooltip ("Oscillators and other sound generators");
    fxTab.setTooltip ("The effect chain: add any number of effects from the + menu");

    generatorView.setScrollBarsShown (true, false);
    fxView.setScrollBarsShown (true, false);
    addAndMakeVisible (generatorView);
    addAndMakeVisible (fxView);

    ctx.state.addChangeListener (this);
    rebuildRacks();

    marqueeText = "*** GRIM//AMP " GRIMAMP_VERSION_STRING " *** RIDDIM - TEAROUT - MINATORY *** ";
    setSize (editorWidth, editorHeight);
    startTimerHz (60);
}

GrimAmpEditor::~GrimAmpEditor()
{
    stopTimer();
    ctx.state.removeChangeListener (this);
    generatorView.setViewedComponent (nullptr, false);
    fxView.setViewedComponent (nullptr, false);
    setLookAndFeel (nullptr);
}

juce::Slider& GrimAmpEditor::addHostKnob (const juce::String& paramId, const juce::String& caption)
{
    auto* knob = hostKnobs.add (new juce::Slider (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::NoTextBox));
    knob->setPopupDisplayEnabled (true, true, this);
    hostCaptions.add (caption);
    sliderAttachments.add (new SliderAttachment (processor.getHostParameters(), paramId, *knob));
    addAndMakeVisible (knob);
    return *knob;
}

juce::ComboBox& GrimAmpEditor::addHostCombo (const juce::String& paramId, const juce::String& caption)
{
    auto* combo = hostCombos.add (new juce::ComboBox());
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (processor.getHostParameters().getParameter (paramId)))
        combo->addItemList (choice->choices, 1);
    comboCaptions.add (caption);
    comboAttachments.add (new ComboAttachment (processor.getHostParameters(), paramId, *combo));
    addAndMakeVisible (combo);
    return *combo;
}

void GrimAmpEditor::showPage (int newPage)
{
    page = newPage;
    synthTab.setToggleState (page == 0, juce::dontSendNotification);
    fxTab.setToggleState (page == 1, juce::dontSendNotification);
    generatorView.setVisible (page == 0);
    fxView.setVisible (page == 1);
    resized();
    repaint();
}

void GrimAmpEditor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    rebuildRacks();
}

void GrimAmpEditor::rebuildRacks()
{
    const auto genScroll = generatorView.getViewPosition();
    const auto fxScroll = fxView.getViewPosition();

    generatorView.setViewedComponent (nullptr, false);
    fxView.setViewedComponent (nullptr, false);

    auto& root = ctx.state.getRoot();
    generatorChain = std::make_unique<ChainView> (ctx, root.getChildWithName (ids::GENERATORS), true);
    fxChain = std::make_unique<ChainView> (ctx, root.getChildWithName (ids::FX_RACK), false);
    generatorView.setViewedComponent (generatorChain.get(), false);
    fxView.setViewedComponent (fxChain.get(), false);

    auto countModules = [] (const juce::ValueTree& node, auto& self) -> int
    {
        auto n = 0;
        for (const auto& child : node)
            n += (child.hasType (ids::MODULE) ? 1 : 0) + self (child, self);
        return n;
    };
    fxTab.setButtonText ("FX (" + juce::String (countModules (root.getChildWithName (ids::FX_RACK), countModules)) + ")");
    synthTab.setButtonText ("SYNTH (" + juce::String (countModules (root.getChildWithName (ids::GENERATORS), countModules)) + ")");
    generatorView.setVisible (page == 0);
    fxView.setVisible (page == 1);

    modulation = std::make_unique<ModulationPanel> (ctx);
    matrix = std::make_unique<ModMatrixPanel> (ctx);
    addAndMakeVisible (*modulation);
    addAndMakeVisible (*matrix);

    resized();
    generatorView.setViewPosition (genScroll);
    fxView.setViewPosition (fxScroll);
}

void GrimAmpEditor::timerCallback()
{
    feed.pull();

    // Visuals at 60 fps, meters and spectrum at 30.
    scope.refresh();
    static int frame = 0;
    if ((++frame & 1) == 0)
    {
        spectrum.refresh();
        meterL.setLevel (processor.getAnalysis().takePeak (0));
        meterR.setLevel (processor.getAnalysis().takePeak (1));
        marqueeOffset = (marqueeOffset + 1) % juce::jmax (1, PixelFont::getTextWidth (marqueeText, 2.0f));
        repaint (mainArea.getX(), mainArea.getY() + 18, mainArea.getWidth(), 34);
    }
}

void GrimAmpEditor::paint (juce::Graphics& g)
{
    g.fillAll (Skin::background);

    auto panel = [&g] (juce::Rectangle<int> area, const juce::String& title)
    {
        auto r = area.toFloat();
        Skin::fillBrushedSteel (g, r, true);
        Skin::drawBevel (g, r, true);
        Skin::drawTitleBar (g, r.removeFromTop (16.0f).reduced (1.0f), title, true);
    };

    panel (mainArea, "GRIM//AMP");
    panel (rackArea, page == 0 ? "SYNTH - GENERATORS" : "FX CHAIN - TOP TO BOTTOM, LEFT TO RIGHT");

    // Marquee LCD (scrolling song-title style).
    const auto marquee = juce::Rectangle<int> (mainArea.getX() + 6, mainArea.getY() + 20, mainArea.getWidth() - 12, 30).toFloat();
    Skin::drawLcdPanel (g, marquee);
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (marquee.reduced (2.0f).toNearestInt());
        const auto width = (float) PixelFont::getTextWidth (marqueeText, 2.0f) + 12.0f;
        for (auto x = marquee.getX() + 4.0f - (float) marqueeOffset; x < marquee.getRight(); x += width)
        {
            PixelFont::draw (g, marqueeText, x + 1.0f, marquee.getY() + 9.0f, 2.0f, Skin::green.withAlpha (0.25f));
            PixelFont::draw (g, marqueeText, x, marquee.getY() + 8.0f, 2.0f, Skin::green);
        }
    }

    // Captions under host knobs and combos.
    for (int i = 0; i < hostKnobs.size(); ++i)
        if (hostCaptions[i].isNotEmpty())
            PixelFont::drawFitted (g, hostCaptions[i], hostKnobs[i]->getBounds().toFloat().withY ((float) hostKnobs[i]->getBottom()).withHeight (10.0f),
                                   juce::Justification::centred, Skin::text, false);

    for (int i = 0; i < hostCombos.size(); ++i)
        PixelFont::drawFitted (g, comboCaptions[i], hostCombos[i]->getBounds().toFloat().translated (0.0f, -11.0f).withHeight (10.0f),
                               juce::Justification::centredLeft, Skin::text, false);

    const auto macroTitle = juce::Rectangle<float> ((float) mainArea.getX() + 8.0f, (float) macroChips[0]->getY() - 14.0f, 120.0f, 10.0f);
    PixelFont::drawFitted (g, "MACROS", macroTitle, juce::Justification::centredLeft, Skin::amber, false);
}

void GrimAmpEditor::resized()
{
    auto r = getLocalBounds().reduced (4);
    auto bottom = r.removeFromBottom (bottomHeight);
    r.removeFromBottom (4);

    mainArea = r.removeFromLeft (mainWidth);
    r.removeFromLeft (4);
    tabArea = r.removeFromTop (24);
    synthTab.setBounds (tabArea.removeFromLeft (130).reduced (0, 2));
    tabArea.removeFromLeft (4);
    fxTab.setBounds (tabArea.removeFromLeft (130).reduced (0, 2));
    r.removeFromTop (2);
    rackArea = r;

    // ---- MAIN window ------------------------------------------------------------------
    auto m = mainArea.reduced (6);
    m.removeFromTop (16 + 34);                       // title + marquee
    scope.setBounds (m.removeFromTop (150));
    m.removeFromTop (4);
    auto analyserRow = m.removeFromTop (54);
    meterR.setBounds (analyserRow.removeFromRight (12));
    analyserRow.removeFromRight (2);
    meterL.setBounds (analyserRow.removeFromRight (12));
    analyserRow.removeFromRight (4);
    spectrum.setBounds (analyserRow);
    m.removeFromTop (16);

    auto comboRow = m.removeFromTop (22);
    for (auto* combo : hostCombos)
        combo->setBounds (comboRow.removeFromLeft (90).reduced (2, 0));
    undoButton.setBounds (comboRow.removeFromRight (46).reduced (1, 0));
    redoButton.setBounds (comboRow.removeFromRight (46).reduced (1, 0));
    m.removeFromTop (4);

    const auto numHost = hostKnobs.size() - kNumMacros;
    const auto perRow = juce::jmax (1, m.getWidth() / (knobSize + 4));
    for (int i = 0; i < numHost; ++i)
        hostKnobs[i]->setBounds (m.getX() + (i % perRow) * (knobSize + 4), m.getY() + (i / perRow) * (knobSize + 14), knobSize, knobSize);
    m.removeFromTop (((numHost + perRow - 1) / perRow) * (knobSize + 14) + 18);

    // Macros: knob with a draggable chip underneath.
    const auto macroWidth = m.getWidth() / 4;
    for (int i = 0; i < kNumMacros; ++i)
    {
        const auto x = m.getX() + (i % 4) * macroWidth;
        const auto y = m.getY() + (i / 4) * (knobSize + 26);
        hostKnobs[numHost + i]->setBounds (x + (macroWidth - knobSize) / 2, y, knobSize, knobSize);
        macroChips[i]->setBounds (x + 6, y + knobSize + 1, macroWidth - 12, 18);
    }

    // ---- racks ----------------------------------------------------------------------------
    auto layoutRack = [] (juce::Viewport& view, ChainView* chain, juce::Rectangle<int> area)
    {
        view.setBounds (area.reduced (6).withTrimmedTop (18));
        if (chain != nullptr)
        {
            const auto width = view.getWidth() - view.getScrollBarThickness() - 2;
            chain->setSize (width, juce::jmax (view.getHeight(), chain->getIdealHeight (width)));
        }
    };
    layoutRack (generatorView, generatorChain.get(), rackArea);
    layoutRack (fxView, fxChain.get(), rackArea);

    // ---- bottom: modulation + matrix ---------------------------------------------------------------
    if (modulation != nullptr)
        modulation->setBounds (bottom.removeFromLeft ((int) ((float) bottom.getWidth() * 0.62f)));
    bottom.removeFromLeft (4);
    if (matrix != nullptr)
        matrix->setBounds (bottom);
}
} // namespace grim
