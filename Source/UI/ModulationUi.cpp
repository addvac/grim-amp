#include "UI/ModulationUi.h"
#include "Core/Ids.h"
#include "Core/StateLayout.h"
#include "Modulation/LfoModule.h"
#include "Modulation/ModSources.h"
#include "UI/PixelFont.h"

namespace grim
{
// =============================================================================
SourceChip::SourceChip (const juce::String& sourceId, const juce::String& label, juce::Colour colour)
    : source (sourceId), text (label), accent (colour)
{
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    setTooltip ("Modulation source " + label + ": drag it onto a knob (click does nothing)");
}

void SourceChip::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    Skin::fillBrushedSteel (g, r);
    Skin::drawBevel (g, r, true);
    g.setColour (accent);
    g.fillRect (r.withWidth (3.0f).reduced (0.0f, 2.0f).translated (2.0f, 0.0f));
    PixelFont::drawFitted (g, text, r.reduced (7.0f, 3.0f), juce::Justification::centred, Skin::text, false);
}

void SourceChip::mouseDrag (const juce::MouseEvent&)
{
    if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this))
        if (! container->isDragAndDropActive())
            container->startDragging ("modsrc:" + source, this);
}

// =============================================================================
LfoEditor::LfoEditor (UiContext& context, juce::ValueTree lfoModule)
    : ctx (context), module (lfoModule), shape (lfoModule.getChildWithName (ids::SHAPE))
{
    shape.addListener (this);
    reload();
    startTimerHz (60);
}

LfoEditor::~LfoEditor()
{
    shape.removeListener (this);
}

void LfoEditor::reload()
{
    if (committing)
        return;
    points = BreakpointShape::fromValueTree (shape);
    repaint();
}

void LfoEditor::commit()
{
    const juce::ScopedValueSetter<bool> svs (committing, true);
    ctx.state.setShape (module[ids::id].toString(), points);
}

juce::Rectangle<float> LfoEditor::plotArea() const
{
    return getLocalBounds().toFloat().reduced (8.0f, 8.0f);
}

juce::Point<float> LfoEditor::toScreen (float x, float y) const
{
    const auto r = plotArea();
    return { r.getX() + x * r.getWidth(), r.getBottom() - y * r.getHeight() };
}

juce::Point<float> LfoEditor::fromScreen (juce::Point<float> p) const
{
    const auto r = plotArea();
    return { juce::jlimit (0.0f, 1.0f, (p.x - r.getX()) / r.getWidth()),
             juce::jlimit (0.0f, 1.0f, (r.getBottom() - p.y) / r.getHeight()) };
}

int LfoEditor::hitPoint (juce::Point<float> p) const
{
    for (int i = 0; i < (int) points.size(); ++i)
        if (toScreen (points[(size_t) i].x, points[(size_t) i].y).getDistanceFrom (p) < 7.0f)
            return i;
    return -1;
}

int LfoEditor::hitCurveHandle (juce::Point<float> p) const
{
    for (int i = 0; i + 1 < (int) points.size(); ++i)
    {
        const auto& a = points[(size_t) i];
        const auto& b = points[(size_t) i + 1];
        if (b.x - a.x < 0.01f)
            continue;
        const auto mx = (a.x + b.x) * 0.5f;
        if (toScreen (mx, BreakpointShape::evaluate (points, mx)).getDistanceFrom (p) < 7.0f)
            return i;
    }
    return -1;
}

void LfoEditor::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    Skin::drawLcdPanel (g, bounds);
    const auto r = plotArea();

    // Grid
    const auto gx = (int) shape.getProperty (ids::gridX, 16);
    const auto gy = (int) shape.getProperty (ids::gridY, 8);
    g.setColour (Skin::green.withAlpha (0.08f));
    for (int i = 1; i < gx; ++i)
        g.drawVerticalLine ((int) (r.getX() + r.getWidth() * (float) i / (float) gx), r.getY(), r.getBottom());
    for (int i = 1; i < gy; ++i)
        g.drawHorizontalLine ((int) (r.getY() + r.getHeight() * (float) i / (float) gy), r.getX(), r.getRight());

    // Curve, with a filled glow underneath.
    juce::Path curve, fill;
    const auto steps = juce::jmax (64, (int) r.getWidth());
    for (int i = 0; i <= steps; ++i)
    {
        const auto x = (float) i / (float) steps;
        const auto p = toScreen (x, BreakpointShape::evaluate (points, x));
        if (i == 0) { curve.startNewSubPath (p); fill.startNewSubPath (r.getX(), r.getBottom()); }
        curve.lineTo (p);
        fill.lineTo (p);
    }
    fill.lineTo (r.getRight(), r.getBottom());
    fill.closeSubPath();

    g.setColour (Skin::green.withAlpha (0.12f));
    g.fillPath (fill);
    g.setColour (Skin::green);
    g.strokePath (curve, juce::PathStrokeType (1.6f));

    // Curve handles and points.
    for (int i = 0; i + 1 < (int) points.size(); ++i)
    {
        const auto& a = points[(size_t) i];
        const auto& b = points[(size_t) i + 1];
        if (b.x - a.x < 0.01f) continue;
        const auto mx = (a.x + b.x) * 0.5f;
        const auto h = toScreen (mx, BreakpointShape::evaluate (points, mx));
        g.setColour (Skin::cyan.withAlpha (0.7f));
        g.drawEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (h), 1.0f);
    }

    for (const auto& pt : points)
    {
        const auto p = toScreen (pt.x, pt.y);
        g.setColour (Skin::amber);
        g.fillRect (juce::Rectangle<float> (7.0f, 7.0f).withCentre (p));
    }

    // Playhead
    if (! playheadVisible)
        return;
    const auto px = r.getX() + playhead * r.getWidth();
    g.setColour (Skin::text.withAlpha (0.6f));
    g.drawVerticalLine ((int) px, r.getY(), r.getBottom());
    g.setColour (Skin::cyan);
    g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre (toScreen (playhead, BreakpointShape::evaluate (points, playhead))));
}

void LfoEditor::mouseDown (const juce::MouseEvent& e)
{
    dragPoint = hitPoint (e.position);
    dragCurve = dragPoint < 0 ? hitCurveHandle (e.position) : -1;
    if (dragCurve >= 0)
    {
        dragStartCurve = points[(size_t) dragCurve].curve;
        dragStartY = e.position.y;
    }

    if (dragPoint >= 0 && e.mods.isPopupMenu() && points.size() > 2)
    {
        points.erase (points.begin() + dragPoint);
        dragPoint = -1;
        ctx.state.getUndoManager().beginNewTransaction ("Delete point");
        commit();
        repaint();
        return;
    }

    ctx.state.getUndoManager().beginNewTransaction ("Edit LFO");
}

void LfoEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (dragCurve >= 0)
    {
        const auto delta = (dragStartY - e.position.y) / 80.0f;
        const auto& a = points[(size_t) dragCurve];
        const auto& b = points[(size_t) dragCurve + 1];
        const auto direction = b.y >= a.y ? -1.0f : 1.0f;   // up always bulges the curve upward
        points[(size_t) dragCurve].curve = juce::jlimit (-1.0f, 1.0f, dragStartCurve + delta * direction);
        commit();
        repaint();
        return;
    }

    if (dragPoint < 0)
        return;

    auto pos = fromScreen (e.position);
    if (! e.mods.isAltDown())
    {
        pos.x = BreakpointShape::snap (pos.x, (int) shape.getProperty (ids::gridX, 16));
        pos.y = BreakpointShape::snap (pos.y, (int) shape.getProperty (ids::gridY, 8));
    }

    // End points stay pinned to x = 0 and x = 1; inner points stay between neighbours.
    const auto last = (int) points.size() - 1;
    auto& p = points[(size_t) dragPoint];
    if (dragPoint == 0)          p.x = 0.0f;
    else if (dragPoint == last)  p.x = 1.0f;
    else p.x = juce::jlimit (points[(size_t) dragPoint - 1].x, points[(size_t) dragPoint + 1].x, pos.x);
    p.y = pos.y;

    commit();
    repaint();
}

void LfoEditor::mouseUp (const juce::MouseEvent&)
{
    dragPoint = dragCurve = -1;
}

void LfoEditor::mouseDoubleClick (const juce::MouseEvent& e)
{
    const auto hit = hitPoint (e.position);
    ctx.state.getUndoManager().beginNewTransaction ("Edit LFO points");

    if (hit > 0 && hit < (int) points.size() - 1)
    {
        points.erase (points.begin() + hit);
    }
    else if (hit < 0)
    {
        auto pos = fromScreen (e.position);
        pos.x = BreakpointShape::snap (pos.x, (int) shape.getProperty (ids::gridX, 16));
        pos.y = BreakpointShape::snap (pos.y, (int) shape.getProperty (ids::gridY, 8));
        points.push_back ({ pos.x, pos.y, 0.0f });
        BreakpointShape::sanitise (points);
    }

    commit();
    repaint();
}

void LfoEditor::timerCallback()
{
    // Only show the playhead while this LFO modulates something and a note is sounding.
    auto used = false;
    const auto moduleId = module[ids::id].toString();
    for (const auto& route : ctx.state.getRoot().getChildWithName (ids::MOD_ROUTES))
        if ((! route.hasProperty (ids::enabled) || (bool) route[ids::enabled])
            && ModAddress::moduleIdFromSource (route[ids::source].toString()) == moduleId)
            used = true;

    const auto visible = used && ctx.activeVoices != nullptr && ctx.activeVoices() > 0;
    if (visible != playheadVisible)
    {
        playheadVisible = visible;
        repaint();
    }
    if (! visible)
        return;

    float phase = 0.0f;
    ctx.compiler.visitModule (module[ids::id].toString(), [&phase] (Module& m)
    {
        if (auto* lfo = dynamic_cast<LfoModule*> (&m))
            phase = lfo->getDisplayPhase();
    });

    if (std::abs (phase - playhead) > 0.001f)
    {
        playhead = phase;
        repaint();
    }
}

// =============================================================================
ModulationPanel::ModulationPanel (UiContext& context) : ctx (context)
{
    auto modulators = ctx.state.getRoot().getChildWithName (ids::MODULATORS);
    for (int i = 0; i < modulators.getNumChildren(); ++i)
    {
        auto* tab = tabs.add (new juce::TextButton (modulators.getChild (i)[ids::name].toString()));
        tab->setClickingTogglesState (false);
        tab->onClick = [this, i] { selectLfo (i); };
        addAndMakeVisible (tab);
    }

    addLfoButton.onClick = [this]
    {
        ctx.state.getUndoManager().beginNewTransaction ("Add LFO");
        ctx.state.addModule ("lfo");
    };
    addAndMakeVisible (addLfoButton);

    // Fixed sources
    for (int i = 0; i < kNumFixedSources; ++i)
    {
        const auto& info = fixedSourceInfo[(size_t) i];
        juce::String label (info.name);
        label = label.replace ("Macro ", "M").replace ("Amp Envelope", "AMP ENV").replace ("Note Random", "RAND")
                     .replace ("Pitch Bend", "BEND").replace ("Mod Wheel", "WHEEL").replace ("Aftertouch", "AT")
                     .replace ("Key Track", "KEY").replace ("Velocity", "VEL");
        addAndMakeVisible (chips.add (new SourceChip (info.id, label, i < kNumMacros ? Skin::amber : Skin::cyan)));
    }

    // LFO sources
    for (const auto& lfo : modulators)
        addAndMakeVisible (chips.add (new SourceChip (ModAddress::forModule (lfo[ids::id].toString()),
                                                       lfo[ids::name].toString(), Skin::green)));

    auto gridLabel = [] (const juce::String& axis, int value) { return axis + " " + (value > 0 ? juce::String (value) : juce::String ("OFF")); };
    auto cycle = [this, gridLabel] (juce::TextButton& button, const juce::Identifier& prop, const juce::String& axis,
                                    std::initializer_list<int> values)
    {
        button.onClick = [this, &button, prop, axis, gridLabel, options = std::vector<int> (values)]
        {
            auto modulatorsTree = ctx.state.getRoot().getChildWithName (ids::MODULATORS);
            auto shape = modulatorsTree.getChild (selected).getChildWithName (ids::SHAPE);
            if (! shape.isValid())
                return;
            const auto current = (int) shape.getProperty (prop, options.front());
            auto it = std::find (options.begin(), options.end(), current);
            const auto next = (it == options.end() || std::next (it) == options.end()) ? options.front() : *std::next (it);
            shape.setProperty (prop, next, nullptr);
            button.setButtonText (gridLabel (axis, next));
            if (editor != nullptr)
                editor->repaint();
        };
        addAndMakeVisible (button);
    };
    cycle (gridXButton, ids::gridX, "GRID X", { 0, 2, 4, 8, 16, 32 });
    cycle (gridYButton, ids::gridY, "GRID Y", { 0, 2, 4, 8, 16 });

    selectLfo (0);
}

void ModulationPanel::selectLfo (int index)
{
    auto modulators = ctx.state.getRoot().getChildWithName (ids::MODULATORS);
    if (modulators.getNumChildren() == 0)
    {
        editor.reset();
        settings.reset();
        return;
    }

    selected = juce::jlimit (0, modulators.getNumChildren() - 1, index);
    for (int i = 0; i < tabs.size(); ++i)
        tabs[i]->setToggleState (i == selected, juce::dontSendNotification);

    auto lfo = modulators.getChild (selected);
    editor = std::make_unique<LfoEditor> (ctx, lfo);
    settings = std::make_unique<ModuleWindow> (ctx, lfo);
    dragChip = std::make_unique<SourceChip> (ModAddress::forModule (lfo[ids::id].toString()),
                                             ">> DRAG " + lfo[ids::name].toString() + " ONTO A KNOB", Skin::green);
    addAndMakeVisible (*dragChip);
    addAndMakeVisible (*editor);
    addAndMakeVisible (*settings);

    const auto shape = lfo.getChildWithName (ids::SHAPE);
    const auto gx = (int) shape.getProperty (ids::gridX, 16), gy = (int) shape.getProperty (ids::gridY, 8);
    gridXButton.setButtonText ("GRID X " + (gx > 0 ? juce::String (gx) : juce::String ("OFF")));
    gridYButton.setButtonText ("GRID Y " + (gy > 0 ? juce::String (gy) : juce::String ("OFF")));
    resized();
}

void ModulationPanel::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    Skin::fillBrushedSteel (g, r, true);
    Skin::drawBevel (g, r, true);
    Skin::drawTitleBar (g, r.removeFromTop (16.0f).reduced (1.0f), "MODULATION", true);
    PixelFont::drawFitted (g, "MOD SOURCES: DRAG ONE ONTO ANY KNOB TO MODULATE IT (DEPTH IN THE MATRIX)",
                           chipCaption.toFloat().reduced (2.0f, 2.0f), juce::Justification::centredLeft, Skin::amber, false);
}

void ModulationPanel::resized()
{
    auto r = getLocalBounds().reduced (4);
    r.removeFromTop (16);

    auto tabRow = r.removeFromTop (20);
    for (auto* tab : tabs)
        tab->setBounds (tabRow.removeFromLeft (64).reduced (1, 0));
    addLfoButton.setBounds (tabRow.removeFromLeft (44).reduced (1, 0));
    gridYButton.setBounds (tabRow.removeFromRight (78).reduced (1, 0));
    gridXButton.setBounds (tabRow.removeFromRight (78).reduced (1, 0));
    if (dragChip != nullptr)
        dragChip->setBounds (tabRow.reduced (6, 0).withSizeKeepingCentre (juce::jmin (240, tabRow.getWidth() - 12), 20));

    auto chipArea = r.removeFromBottom (44);
    chipCaption = r.removeFromBottom (12);
    const auto chipWidth = juce::jmax (40, chipArea.getWidth() / juce::jmax (1, (chips.size() + 1) / 2));
    for (int i = 0; i < chips.size(); ++i)
        chips[i]->setBounds (chipArea.getX() + (i % ((chips.size() + 1) / 2)) * chipWidth,
                             chipArea.getY() + (i / ((chips.size() + 1) / 2)) * 22, chipWidth - 2, 20);

    if (settings != nullptr)
        settings->setBounds (r.removeFromRight (200).reduced (2));
    if (editor != nullptr)
        editor->setBounds (r.reduced (2));
}

// =============================================================================
ModMatrixPanel::Row::Row (UiContext& c, juce::ValueTree routeNode) : ctx (c), route (routeNode)
{
    auto* undo = &ctx.state.getUndoManager();
    depth.setRange (-1.0, 1.0);
    depth.setDoubleClickReturnValue (true, 0.0);
    depth.getValueObject().referTo (route.getPropertyAsValue (ids::depth, undo));
    depth.onDragStart = [undo] { undo->beginNewTransaction ("Mod depth"); };
    bipolar.getToggleStateValue().referTo (route.getPropertyAsValue (ids::bipolar, undo));
    remove.onClick = [this] { ctx.state.removeRoute (route[ids::id].toString()); };
    for (juce::Component* comp : { (juce::Component*) &depth, (juce::Component*) &bipolar, (juce::Component*) &remove })
        addAndMakeVisible (comp);
    startTimerHz (20);
}

void ModMatrixPanel::Row::timerCallback()
{
    const auto amount = ctx.compiler.getRouteDisplayAmount (route[ids::id].toString());
    if (std::abs (amount - liveAmount) > 0.005f)
    {
        liveAmount = amount;
        repaint();
    }
}

void ModMatrixPanel::Row::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (Skin::lcdGrid);
    g.fillRect (r.removeFromBottom (1.0f));

    const auto& root = ctx.state.getRoot();
    auto text = r.withWidth (r.getWidth() * 0.55f);
    PixelFont::drawFitted (g, describeSource (root, route[ids::source].toString()), text.removeFromLeft (text.getWidth() * 0.35f),
                           juce::Justification::centredLeft, Skin::amber, false);
    PixelFont::drawFitted (g, "> " + describeTarget (root, route[ids::target].toString()), text,
                           juce::Justification::centredLeft, Skin::green, false);

    // Live amount bar under the depth slider.
    const auto bar = depth.getBounds().toFloat().removeFromBottom (2.0f);
    g.setColour (Skin::cyan);
    const auto mid = bar.getCentreX();
    const auto w = juce::jlimit (-1.0f, 1.0f, liveAmount) * bar.getWidth() * 0.5f;
    g.fillRect (juce::Rectangle<float> (juce::jmin (mid, mid + w), bar.getY(), std::abs (w), bar.getHeight()));
}

void ModMatrixPanel::Row::resized()
{
    auto r = getLocalBounds().reduced (2, 1);
    r.removeFromLeft ((int) ((float) getWidth() * 0.55f));
    remove.setBounds (r.removeFromRight (18));
    bipolar.setBounds (r.removeFromRight (40));
    depth.setBounds (r.reduced (2, 0));
}

ModMatrixPanel::ModMatrixPanel (UiContext& context) : ctx (context)
{
    for (const auto& route : ctx.state.getRoot().getChildWithName (ids::MOD_ROUTES))
        content.addAndMakeVisible (rows.add (new Row (ctx, route)));

    viewport.setViewedComponent (&content, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);
}

void ModMatrixPanel::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    Skin::fillBrushedSteel (g, r, true);
    Skin::drawBevel (g, r, true);
    Skin::drawTitleBar (g, r.removeFromTop (16.0f).reduced (1.0f), "MOD MATRIX", true);

    if (rows.isEmpty())
        PixelFont::drawFitted (g, "DRAG A SOURCE ONTO A KNOB", r.reduced (8.0f).removeFromTop (20.0f),
                               juce::Justification::centred, Skin::text.withAlpha (0.5f), false);
}

void ModMatrixPanel::resized()
{
    auto r = getLocalBounds().reduced (4);
    r.removeFromTop (16);
    viewport.setBounds (r);

    const auto width = r.getWidth() - viewport.getScrollBarThickness();
    content.setSize (width, rows.size() * 22);
    for (int i = 0; i < rows.size(); ++i)
        rows[i]->setBounds (0, i * 22, width, 22);
}
} // namespace grim
