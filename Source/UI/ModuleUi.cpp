#include "UI/ModuleUi.h"
#include "Core/Ids.h"
#include "Core/ModuleRegistry.h"
#include "Core/Resources.h"
#include "Core/StateLayout.h"
#include "Modulation/LfoModule.h"
#include "Modulation/ModSources.h"
#include "UI/PixelFont.h"
#include "UI/ModuleVisuals.h"

namespace grim
{
// =============================================================================
juce::StringArray getChoiceNames (const juce::String& typeId, const ParamSpec& spec)
{
    const juce::String id (spec.id);

    if (id == "xmodSource")
    {
        juce::StringArray names { "OFF" };
        for (int i = 1; i <= spec.numChoices - 1; ++i)
            names.add ("OSC " + juce::String (i));
        return names;
    }
    if (id == "xmodType")   return { "FM", "PM", "AM" };
    if (id == "keyTrack" || id == "sync" || id == "pingPong") return { "OFF", "ON" };
    if (id == "oversampling") return { "1X", "2X", "4X", "8X" };
    if (id == "division")   return LfoModule::getSyncDivisionNames();

    if (typeId == "primitive")
    {
        if (id == "wave")      return { "SINE", "SAW", "SQUARE", "TRI" };
        if (id == "subOctave") return { "-1 OCT", "-2 OCT" };
        if (id == "subWave")   return { "SINE", "SQUARE" };
    }
    if (typeId == "wavetable")
    {
        if (id == "warpMode") return { "NONE", "FM SELF", "PHASE DIST", "BEND", "SYNC", "PWM" };
        if (id == "unison")   return { "1", "2", "3", "4", "5", "6", "7", "8" };
    }
    if (typeId == "granular" && id == "window") return { "HANN", "TUKEY", "GAUSS" };
    if (typeId == "noise" && id == "type")      return { "WHITE", "PINK", "BROWN", "METAL", "CRACKLE", "SAMPLE" };
    if (typeId == "lfo")
    {
        if (id == "mode")     return { "FREE", "TRIGGER", "ENVELOPE", "LOOP" };
        if (id == "rateMode") return { "HZ", "SYNC" };
    }
    if (typeId == "filter" && id == "mode")     return { "LP 12", "HP 12", "BP", "NOTCH", "PEAK", "LP 24", "HP 24" };
    if (typeId == "comb" && id == "mode")       return { "FB +", "FB -", "FF" };
    if (typeId == "distortion" && id == "mode") return { "HARD", "SOFT", "FOLD", "CRUSH", "TUBE" };

    juce::StringArray names;
    for (int i = 0; i < spec.numChoices; ++i)
        names.add (juce::String (i + 1));
    return names;
}

juce::String describeSource (const juce::ValueTree& root, const juce::String& source)
{
    if (const auto fixed = ModAddress::parseFixed (source))
        return juce::String (fixedSourceInfo[(size_t) *fixed].name).toUpperCase();

    const auto module = StateLayout::findModule (root, ModAddress::moduleIdFromSource (source));
    return module.isValid() ? module[ids::name].toString().toUpperCase() : juce::String ("?");
}

juce::String describeTarget (const juce::ValueTree& root, const juce::String& target)
{
    const auto [moduleId, paramId] = ModAddress::splitTarget (target);
    const auto module = StateLayout::findModule (root, moduleId);
    if (! module.isValid())
        return "?";

    juce::String paramName = paramId;
    if (const auto* type = ModuleRegistry::findType (module[ids::type].toString()))
        for (const auto& spec : type->params)
            if (paramId == spec.id)
                paramName = spec.name;

    return (module[ids::name].toString() + " > " + paramName).toUpperCase();
}

// =============================================================================
ParamKnob::ParamKnob (UiContext& context, juce::ValueTree moduleNode, const ModuleTypeInfo& type, int paramIndex)
    : ctx (context), module (moduleNode), spec (type.params[(size_t) paramIndex]), typeId (type.typeId), index (paramIndex)
{
    param = StateLayout::findParam (module, spec.id);
    auto* undo = &ctx.state.getUndoManager();

    if (spec.numChoices > 0)
    {
        combo = std::make_unique<juce::ComboBox>();
        combo->addItemList (getChoiceNames (typeId, spec), 1);
        combo->setSelectedItemIndex (juce::roundToInt ((float) param[ids::value]), juce::dontSendNotification);
        combo->onChange = [this, undo]
        {
            param.setProperty (ids::value, (float) combo->getSelectedItemIndex(), undo);
        };
        addAndMakeVisible (*combo);
        param.addListener (this);
    }
    else
    {
        slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::NoTextBox);
        const auto range = spec.makeRange();
        slider->setNormalisableRange ({ (double) range.start, (double) range.end, (double) range.interval, (double) range.skew });
        slider->setDoubleClickReturnValue (true, spec.defaultValue);
        slider->setPopupDisplayEnabled (true, true, nullptr);
        slider->setTextValueSuffix (juce::String (" ") + spec.unit);
        slider->getValueObject().referTo (param.getPropertyAsValue (ids::value, undo));
        slider->onDragStart = [undo] { undo->beginNewTransaction(); };
        addAndMakeVisible (*slider);

        if (spec.modulatable)
        {
            targetAddress = ModAddress::target (module[ids::id].toString(), spec.id);
            routes = ctx.state.getRoot().getChildWithName (ids::MOD_ROUTES);
            routes.addListener (this);
            depthHandle = std::make_unique<DepthHandle> (*this);
            addAndMakeVisible (*depthHandle);
            updateModulation();
        }
    }

    setTooltip (juce::String (spec.name) + (spec.modulatable ? "  (drop a mod source here)" : ""));
}

juce::ValueTree ParamKnob::findRoute() const
{
    for (int i = routes.getNumChildren(); --i >= 0;)
    {
        const auto route = routes.getChild (i);
        if (route[ids::target].toString() == targetAddress && (! route.hasProperty (ids::enabled) || (bool) route[ids::enabled]))
            return route;
    }
    return {};
}

void ParamKnob::updateModulation()
{
    if (slider == nullptr)
        return;

    auto& props = slider->getProperties();
    if (const auto route = findRoute(); route.isValid())
    {
        props.set ("modDepth", (float) route[ids::depth]);
        props.set ("modBipolar", (bool) route[ids::bipolar]);
    }
    else
    {
        props.remove ("modDepth");
        props.remove ("modBipolar");
        props.remove ("modValue");
    }
    slider->repaint();
    if (depthHandle != nullptr)
        depthHandle->repaint();
}

// ---- depth handle -----------------------------------------------------------------
ParamKnob::DepthHandle::DepthHandle (ParamKnob& owner) : knob (owner)
{
    setTooltip ("Modulation depth: drag up/down (shift = fine). Right-click: bipolar, remove.");
    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
}

juce::Point<float> ParamKnob::DepthHandle::handlePoint() const
{
    // Same geometry as WinampLookAndFeel::drawRotarySlider (outer cyan ring).
    auto& s = *knob.slider;
    const auto bounds = getLocalBounds().toFloat().reduced (2.0f);
    const auto radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f + 1.0f;
    const auto rotary = s.getRotaryParameters();
    const auto depth = (float) s.getProperties()["modDepth"];
    const auto base = (float) s.valueToProportionOfLength (s.getValue());
    const auto end = juce::jlimit (0.0f, 1.0f, base + std::abs (depth) * ((bool) s.getProperties()["modBipolar"] || depth >= 0.0f ? 1.0f : -1.0f));
    const auto angle = rotary.startAngleRadians + end * (rotary.endAngleRadians - rotary.startAngleRadians);
    return bounds.getCentre().getPointOnCircumference (radius, angle);
}

bool ParamKnob::DepthHandle::hitTest (int x, int y)
{
    if (knob.slider == nullptr || ! knob.slider->getProperties().contains ("modDepth"))
        return false;
    return handlePoint().getDistanceFrom ({ (float) x, (float) y }) < 7.0f;
}

void ParamKnob::DepthHandle::paint (juce::Graphics& g)
{
    if (knob.slider == nullptr || ! knob.slider->getProperties().contains ("modDepth"))
        return;
    const auto p = handlePoint();
    juce::Path diamond;
    diamond.addRectangle (-3.0f, -3.0f, 6.0f, 6.0f);
    diamond.applyTransform (juce::AffineTransform::rotation (juce::MathConstants<float>::pi * 0.25f).translated (p));
    g.setColour (dragging || isMouseOver() ? juce::Colours::white : Skin::cyan);
    g.fillPath (diamond);
    g.setColour (Skin::bevelShadow);
    g.strokePath (diamond, juce::PathStrokeType (1.0f));
}

void ParamKnob::DepthHandle::mouseDown (const juce::MouseEvent& e)
{
    auto route = knob.findRoute();
    if (! route.isValid())
        return;

    auto* undo = &knob.ctx.state.getUndoManager();
    if (e.mods.isPopupMenu())
    {
        juce::PopupMenu menu;
        menu.addItem (1, "BIPOLAR", true, (bool) route[ids::bipolar]);
        menu.addItem (2, "INVERT DEPTH");
        menu.addSeparator();
        menu.addItem (3, "REMOVE MODULATION");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [route, undo, safe = juce::Component::SafePointer<DepthHandle> (this)] (int result) mutable
        {
            if (safe == nullptr || ! route.isValid()) return;
            undo->beginNewTransaction ("Modulation");
            if (result == 1) route.setProperty (ids::bipolar, ! (bool) route[ids::bipolar], undo);
            if (result == 2) route.setProperty (ids::depth, -(float) route[ids::depth], undo);
            if (result == 3) route.getParent().removeChild (route, undo);
        });
        return;
    }

    undo->beginNewTransaction ("Modulation depth");
    startDepth = (float) route[ids::depth];
    dragging = true;
    repaint();
}

void ParamKnob::DepthHandle::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging || e.mods.isPopupMenu())
        return;
    auto route = knob.findRoute();
    if (! route.isValid())
        return;
    const auto depth = juce::jlimit (-1.0f, 1.0f, startDepth - (float) e.getDistanceFromDragStartY() / (e.mods.isShiftDown() ? 800.0f : 150.0f));
    route.setProperty (ids::depth, depth, &knob.ctx.state.getUndoManager());
}

void ParamKnob::DepthHandle::mouseUp (const juce::MouseEvent&)
{
    dragging = false;
    repaint();
}

ParamKnob::~ParamKnob()
{
    routes.removeListener (this);
    param.removeListener (this);
}

void ParamKnob::valueTreePropertyChanged (juce::ValueTree& tree, const juce::Identifier& property)
{
    if (tree.hasType (ids::ROUTE))
    {
        updateModulation();
        return;
    }

    if (combo != nullptr && tree == param && property == ids::value)
        combo->setSelectedItemIndex (juce::roundToInt ((float) param[ids::value]), juce::dontSendNotification);
}

void ParamKnob::setModulationDisplay (float normalised)
{
    // Only parameters with a route have a live value; the others keep stale display values.
    if (slider == nullptr || ! spec.modulatable || ! slider->getProperties().contains ("modDepth"))
        return;

    const auto previous = slider->getProperties()["modValue"];
    if (previous.isVoid() || std::abs ((float) previous - normalised) > 0.002f)
    {
        slider->getProperties().set ("modValue", normalised);
        slider->repaint();
    }
}

void ParamKnob::resized()
{
    auto r = getLocalBounds();
    auto caption = r.removeFromBottom (12);
    juce::ignoreUnused (caption);

    if (slider != nullptr)
        slider->setBounds (r.reduced (4, 0));
    if (depthHandle != nullptr && slider != nullptr)
        depthHandle->setBounds (slider->getBounds());
    else if (combo != nullptr)
        combo->setBounds (r.withSizeKeepingCentre (r.getWidth() - 4, 20));
}

void ParamKnob::paint (juce::Graphics& g)
{
    // While a modulation source is dragged, every knob that can take it gets a cyan frame.
    if (! dragHover && spec.modulatable)
        if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this))
            if (container->isDragAndDropActive() && container->getCurrentDragDescription().toString().startsWith ("modsrc:"))
            {
                g.setColour (Skin::cyan.withAlpha (0.55f));
                g.drawRect (getLocalBounds(), 1);
            }

    if (dragHover)
    {
        g.setColour (Skin::cyan.withAlpha (0.2f));
        g.fillRect (getLocalBounds());
        g.setColour (Skin::cyan);
        g.drawRect (getLocalBounds(), 1);
    }

    PixelFont::drawFitted (g, juce::String (spec.name), getLocalBounds().removeFromBottom (11).toFloat(),
                           juce::Justification::centred, spec.modulatable ? Skin::text : Skin::text.withAlpha (0.6f), false);
}

bool ParamKnob::isInterestedInDragSource (const SourceDetails& details)
{
    return spec.modulatable && details.description.toString().startsWith ("modsrc:");
}

void ParamKnob::itemDropped (const SourceDetails& details)
{
    dragHover = false;
    repaint();
    const auto source = details.description.toString().fromFirstOccurrenceOf ("modsrc:", false, false);
    ctx.state.getUndoManager().beginNewTransaction ("Add modulation");
    ctx.state.addRoute (source, ModAddress::target (module[ids::id].toString(), spec.id), 0.25f, false);
}

// =============================================================================
ModuleWindow::ModuleWindow (UiContext& context, juce::ValueTree moduleNode)
    : ctx (context), module (moduleNode)
{
    type = ModuleRegistry::findType (module[ids::type].toString());
    auto* undo = &ctx.state.getUndoManager();

    power.setButtonText ("ON");
    power.getToggleStateValue().referTo (module.getPropertyAsValue (ids::enabled, undo));
    addAndMakeVisible (power);

    const auto id = module[ids::id].toString();
    upButton.onClick = [this, id] { const auto i = module.getParent().indexOf (module); ctx.state.moveModule (id, i - 1); };
    downButton.onClick = [this, id] { const auto i = module.getParent().indexOf (module); ctx.state.moveModule (id, i + 1); };
    removeButton.onClick = [this, id] { ctx.state.removeModule (id); };
    upButton.setTooltip ("Move up");
    downButton.setTooltip ("Move down");
    removeButton.setTooltip ("Remove");
    for (auto* b : { &upButton, &downButton, &removeButton })
        addAndMakeVisible (*b);

    if (type == nullptr)
        return;

    if (type->defaultResource != nullptr)
    {
        resourceButton.setButtonText (juce::File::isAbsolutePath (module[ids::resource].toString())
                                          ? juce::File (module[ids::resource].toString()).getFileNameWithoutExtension()
                                          : module[ids::resource].toString().fromFirstOccurrenceOf ("builtin:", false, false));
        resourceButton.onClick = [this] { showResourceMenu(); };
        resourceButton.setTooltip ("Choose a built-in or load your own file");
        addAndMakeVisible (resourceButton);
    }

    if (type->kind == ModuleKind::split)
    {
        if (juce::String (type->typeId) != "multiband")
        {
            addBranchButton.onClick = [this, id] { ctx.state.addBranch (id); };
            addAndMakeVisible (addBranchButton);
        }

        for (const auto& child : module)
            if (child.hasType (ids::BRANCH))
                addAndMakeVisible (branches.add (new ChainView (ctx, child, false)));
    }

    if (ModuleVisual::supports (*type))
    {
        visual = std::make_unique<ModuleVisual> (ctx, module, *type);
        addAndMakeVisible (*visual);
    }

    for (int i = 0; i < (int) type->params.size(); ++i)
        addAndMakeVisible (knobs.add (new ParamKnob (ctx, module, *type, i)));

    startTimerHz (30);
}

ModuleWindow::~ModuleWindow()
{
    stopTimer();
}

int ModuleWindow::knobRows (int width) const
{
    const auto perRow = juce::jmax (1, (width - 8) / knobWidth);
    return (knobs.size() + perRow - 1) / perRow;
}

int ModuleWindow::getIdealHeight (int width) const
{
    auto h = titleHeight + toolbarHeight + knobRows (width) * knobHeight + 8 + (visual != nullptr ? visualHeight + 4 : 0);
    for (auto* branch : branches)
        h += branch->getIdealHeight (width - 16) + 16;
    return h;
}

void ModuleWindow::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    Skin::fillBrushedSteel (g, r, true);
    Skin::drawBevel (g, r, true);

    const auto kind = type == nullptr ? juce::String ("UNKNOWN") : juce::String (type->displayName);
    Skin::drawTitleBar (g, r.removeFromTop ((float) titleHeight).reduced (1.0f),
                        module[ids::name].toString() + "  " + kind, (bool) module[ids::enabled]);

    // Branch lane captions.
    for (int b = 0; b < branches.size(); ++b)
    {
        const auto lane = branches[b]->getBounds().toFloat();
        const auto multiband = type != nullptr && juce::String (type->typeId) == "multiband";
        const juce::String caption = multiband ? juce::StringArray { "LOW", "MID", "HIGH" }[juce::jmin (b, 2)]
                                               : "LANE " + juce::String (b + 1);
        PixelFont::drawFitted (g, caption, { lane.getX(), lane.getY() - 13.0f, 80.0f, 11.0f },
                               juce::Justification::centredLeft, Skin::amber, false);
    }
}

void ModuleWindow::resized()
{
    auto r = getLocalBounds().reduced (3);
    r.removeFromTop (titleHeight);

    auto bar = r.removeFromTop (toolbarHeight).reduced (0, 2);
    power.setBounds (bar.removeFromLeft (44));
    removeButton.setBounds (bar.removeFromRight (18));
    downButton.setBounds (bar.removeFromRight (18));
    upButton.setBounds (bar.removeFromRight (18));
    if (addBranchButton.isVisible())
        addBranchButton.setBounds (bar.removeFromRight (48).reduced (2, 0));
    if (resourceButton.isVisible())
        resourceButton.setBounds (bar.reduced (4, 0).withWidth (juce::jmin (170, bar.getWidth() - 8)));

    if (visual != nullptr)
    {
        visual->setBounds (r.removeFromTop (visualHeight).reduced (1, 0));
        r.removeFromTop (4);
    }

    const auto perRow = juce::jmax (1, (r.getWidth() - 2) / knobWidth);
    for (int i = 0; i < knobs.size(); ++i)
        knobs[i]->setBounds (r.getX() + (i % perRow) * knobWidth, r.getY() + (i / perRow) * knobHeight, knobWidth, knobHeight);

    auto y = r.getY() + knobRows (getWidth()) * knobHeight + 4;
    for (auto* branch : branches)
    {
        y += 14;
        const auto h = branch->getIdealHeight (getWidth() - 16);
        branch->setBounds (r.getX() + 8, y, r.getWidth() - 10, h);
        y += h + 2;
    }
}

void ModuleWindow::timerCallback()
{
    // Live modulation rings: read the display values the audio thread publishes.
    ctx.compiler.visitModule (module[ids::id].toString(), [this] (Module& m)
    {
        for (auto* knob : knobs)
            knob->setModulationDisplay (m.getParams().getDisplayNormalised (knob->getParamIndex()));
    });
}

void ModuleWindow::showResourceMenu()
{
    juce::StringArray names;
    ctx.compiler.visitModule (module[ids::id].toString(), [&names] (Module& m)
    {
        if (auto* user = dynamic_cast<ResourceUser*> (&m))
            names = user->getBuiltInResourceNames();
    });

    juce::PopupMenu menu;
    for (int i = 0; i < names.size(); ++i)
        menu.addItem (i + 1, names[i].toUpperCase());
    menu.addSeparator();
    menu.addItem (1000, "LOAD FILE...");

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (resourceButton),
                        [this, names] (int result)
    {
        auto* undo = &ctx.state.getUndoManager();
        if (result > 0 && result <= names.size())
        {
            module.setProperty (ids::resource, "builtin:" + names[result - 1], undo);
        }
        else if (result == 1000)
        {
            chooser = std::make_unique<juce::FileChooser> ("Load audio", juce::File(), "*.wav;*.aif;*.aiff;*.flac");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe = juce::Component::SafePointer<ModuleWindow> (this)] (const juce::FileChooser& fc)
            {
                if (safe == nullptr || fc.getResult() == juce::File())
                    return;
                safe->module.setProperty (ids::resource, fc.getResult().getFullPathName(), &safe->ctx.state.getUndoManager());
            });
        }
    });
}

// =============================================================================
ChainView::ChainView (UiContext& context, juce::ValueTree containerNode, bool isGeneratorSection)
    : ctx (context), container (containerNode), generators (isGeneratorSection)
{
    for (const auto& child : container)
        if (child.hasType (ids::MODULE))
            addAndMakeVisible (windows.add (new ModuleWindow (ctx, child)));

    addButton.setButtonText (generators ? "+ ADD GENERATOR" : "+ ADD FX");
    addButton.onClick = [this] { showAddMenu(); };
    addAndMakeVisible (addButton);
}

int ChainView::layout (int width, bool apply)
{
    // Wide racks (the SYNTH and FX tabs) become a grid read left to right, top to bottom,
    // so the chain order stays the reading order. Nested lanes stay a single column.
    const auto columns = juce::jlimit (1, 3, width / 420);
    const auto gap = 4;
    const auto columnWidth = (width - gap * (columns - 1)) / columns;
    auto y = 0;

    for (int first = 0; first < windows.size(); first += columns)
    {
        auto rowHeight = 0;
        for (int c = 0; c < columns && first + c < windows.size(); ++c)
            rowHeight = juce::jmax (rowHeight, windows[first + c]->getIdealHeight (columnWidth));

        if (apply)
            for (int c = 0; c < columns && first + c < windows.size(); ++c)
                windows[first + c]->setBounds (c * (columnWidth + gap), y, columnWidth, rowHeight);

        y += rowHeight + gap;
    }

    if (apply)
        addButton.setBounds (0, y, juce::jmin (width, 160), 20);
    return y + 24;
}

int ChainView::getIdealHeight (int width) const
{
    return const_cast<ChainView*> (this)->layout (width, false);
}

void ChainView::resized()
{
    layout (getWidth(), true);
}

void ChainView::paint (juce::Graphics& g)
{
    if (! generators && container.hasType (ids::BRANCH))
    {
        g.setColour (Skin::amber.withAlpha (0.35f));
        g.fillRect (0, 0, 2, getHeight());
    }
}

void ChainView::showAddMenu()
{
    juce::PopupMenu menu;
    std::vector<const ModuleTypeInfo*> offered;

    for (const auto* t : ModuleRegistry::getAllTypes())
    {
        const auto fits = generators ? t->kind == ModuleKind::generator
                                     : (t->kind == ModuleKind::effect || t->kind == ModuleKind::split);
        if (fits)
        {
            offered.push_back (t);
            menu.addItem ((int) offered.size(), juce::String (t->displayName).toUpperCase());
        }
    }

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (addButton), [this, offered] (int result)
    {
        if (result <= 0 || result > (int) offered.size())
            return;

        ctx.state.getUndoManager().beginNewTransaction ("Add module");
        const auto* t = offered[(size_t) result - 1];
        if (generators)
            ctx.state.addModule (t->typeId);
        else
            ctx.state.addFxModule (t->typeId, container.hasType (ids::BRANCH) ? container[ids::id].toString() : juce::String());
    });
}
} // namespace grim
