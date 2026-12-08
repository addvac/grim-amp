#include "UI/WinampLookAndFeel.h"
#include "UI/PixelFont.h"

namespace grim
{
// =============================================================================
void Skin::drawBevel (juce::Graphics& g, juce::Rectangle<float> r, bool raised, float t)
{
    const auto light = raised ? bevelLight : bevelShadow;
    const auto dark = raised ? bevelShadow : bevelLight.withAlpha (0.6f);

    g.setColour (light);
    g.fillRect (r.getX(), r.getY(), r.getWidth(), t);
    g.fillRect (r.getX(), r.getY(), t, r.getHeight());
    g.setColour (dark);
    g.fillRect (r.getX(), r.getBottom() - t, r.getWidth(), t);
    g.fillRect (r.getRight() - t, r.getY(), t, r.getHeight());
}

void Skin::fillBrushedSteel (juce::Graphics& g, juce::Rectangle<float> r, bool darker)
{
    const auto top = darker ? steelMid : steelLight;
    const auto bottom = darker ? steelDark : steelMid;
    g.setGradientFill (juce::ColourGradient (top, r.getX(), r.getY(), bottom, r.getX(), r.getBottom(), false));
    g.fillRect (r);

    // Brushed grain: deterministic faint lines.
    juce::Random grain (0x5ee1);
    for (auto y = r.getY(); y < r.getBottom(); y += 2.0f)
    {
        g.setColour (juce::Colours::white.withAlpha (0.02f + 0.03f * grain.nextFloat()));
        g.fillRect (r.getX(), y, r.getWidth(), 1.0f);
    }
}

void Skin::drawLcdPanel (juce::Graphics& g, juce::Rectangle<float> r)
{
    g.setColour (lcd);
    g.fillRect (r);
    g.setColour (lcdGrid);
    for (auto x = r.getX() + 2.0f; x < r.getRight(); x += 3.0f)
        g.fillRect (x, r.getY(), 1.0f, r.getHeight());
    for (auto y = r.getY() + 2.0f; y < r.getBottom(); y += 3.0f)
        g.fillRect (r.getX(), y, r.getWidth(), 1.0f);
    drawBevel (g, r, false);
}

void Skin::drawTitleBar (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& title, bool active)
{
    fillBrushedSteel (g, r, ! active);
    drawBevel (g, r, true);

    const auto textWidth = (float) PixelFont::getTextWidth (title, 1.0f) + 12.0f;
    const auto textArea = r.withSizeKeepingCentre (textWidth, r.getHeight());

    // Striped grips either side of the title.
    for (auto side : { juce::Rectangle<float> (r.getX() + 4.0f, r.getY(), textArea.getX() - r.getX() - 6.0f, r.getHeight()),
                       juce::Rectangle<float> (textArea.getRight() + 2.0f, r.getY(), r.getRight() - textArea.getRight() - 6.0f, r.getHeight()) })
    {
        for (auto y = side.getY() + 3.0f; y < side.getBottom() - 2.0f; y += 2.0f)
        {
            g.setColour (active ? amber.withAlpha (0.55f) : bevelShadow.withAlpha (0.6f));
            g.fillRect (side.getX(), y, side.getWidth(), 1.0f);
        }
    }

    PixelFont::drawFitted (g, title, textArea, juce::Justification::centred, active ? text : text.withAlpha (0.6f), false);
}

// =============================================================================
WinampLookAndFeel::WinampLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, Skin::background);
    setColour (juce::Slider::textBoxTextColourId, Skin::green);
    setColour (juce::Slider::textBoxBackgroundColourId, Skin::lcd);
    setColour (juce::Slider::textBoxOutlineColourId, Skin::bevelShadow);
    setColour (juce::Label::textColourId, Skin::text);
    setColour (juce::ComboBox::textColourId, Skin::green);
    setColour (juce::ComboBox::backgroundColourId, Skin::lcd);
    setColour (juce::ComboBox::arrowColourId, Skin::green);
    setColour (juce::PopupMenu::backgroundColourId, Skin::lcd);
    setColour (juce::PopupMenu::textColourId, Skin::green);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, Skin::green.withAlpha (0.25f));
    setColour (juce::PopupMenu::highlightedTextColourId, Skin::green);
    setColour (juce::TextButton::textColourOffId, Skin::text);
    setColour (juce::TextButton::textColourOnId, Skin::amber);
    setColour (juce::ToggleButton::textColourId, Skin::text);
    setColour (juce::TextEditor::backgroundColourId, Skin::lcd);
    setColour (juce::TextEditor::textColourId, Skin::green);
    setColour (juce::ScrollBar::thumbColourId, Skin::steelLight);
    setColour (juce::TooltipWindow::backgroundColourId, Skin::lcd);
    setColour (juce::TooltipWindow::textColourId, Skin::green);
}

juce::Font WinampLookAndFeel::getLcdFont (float height)
{
    return juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), height, juce::Font::bold));
}

void WinampLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float pos,
                                          float startAngle, float endAngle, juce::Slider& slider)
{
    const auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height).reduced (2.0f);
    const auto radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto centre = bounds.getCentre();
    const auto ringRadius = radius - 2.0f;
    const auto angle = startAngle + pos * (endAngle - startAngle);

    // LED ring: dim track, lit value arc.
    auto arc = [&] (float from, float to, float r, float thickness, juce::Colour colour)
    {
        juce::Path p;
        p.addCentredArc (centre.x, centre.y, r, r, 0.0f, from, to, true);
        g.setColour (colour);
        g.strokePath (p, juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
    };

    arc (startAngle, endAngle, ringRadius, 3.0f, Skin::lcdGrid.brighter (0.3f));
    const auto bipolar = slider.getMinimum() < 0.0 && slider.getMaximum() > 0.0;
    const auto zeroAngle = bipolar ? startAngle + (float) slider.valueToProportionOfLength (0.0) * (endAngle - startAngle) : startAngle;
    arc (juce::jmin (zeroAngle, angle), juce::jmax (zeroAngle, angle), ringRadius, 3.0f,
         slider.isEnabled() ? Skin::green : Skin::steelMid);

    // Modulation: the range the route can reach (dim cyan, outer ring) and where it is now (bright).
    const auto depthVar = slider.getProperties()["modDepth"];
    if (! depthVar.isVoid())
    {
        const auto depth = (float) depthVar;
        const auto bipolarRoute = (bool) slider.getProperties()["modBipolar"];
        const auto lo = juce::jlimit (0.0f, 1.0f, bipolarRoute ? pos - std::abs (depth) : juce::jmin (pos, pos + depth));
        const auto hi = juce::jlimit (0.0f, 1.0f, bipolarRoute ? pos + std::abs (depth) : juce::jmax (pos, pos + depth));
        const auto toAngle = [&] (float p) { return startAngle + p * (endAngle - startAngle); };
        if (hi - lo > 0.002f)
            arc (toAngle (lo), toAngle (hi), ringRadius + 3.0f, 2.0f, Skin::cyan.withAlpha (0.4f));

        const auto modVar = slider.getProperties()["modValue"];
        if (! modVar.isVoid())
        {
            const auto modAngle = toAngle (juce::jlimit (0.0f, 1.0f, (float) modVar));
            if (std::abs (modAngle - angle) > 0.01f)
                arc (juce::jmin (modAngle, angle), juce::jmax (modAngle, angle), ringRadius + 3.0f, 2.0f, Skin::cyan);
        }
    }

    // Knob cap: embossed steel with an indicator notch.
    const auto capRadius = radius * 0.62f;
    const auto cap = juce::Rectangle<float> (capRadius * 2.0f, capRadius * 2.0f).withCentre (centre);
    g.setGradientFill (juce::ColourGradient (Skin::steelLight, cap.getX(), cap.getY(),
                                             Skin::steelDark, cap.getRight(), cap.getBottom(), false));
    g.fillEllipse (cap);
    g.setColour (Skin::bevelShadow);
    g.drawEllipse (cap, 1.0f);
    g.setColour (Skin::bevelLight.withAlpha (0.5f));
    g.drawEllipse (cap.reduced (1.5f), 0.7f);

    juce::Path notch;
    notch.addRectangle (-1.0f, -capRadius + 1.5f, 2.0f, capRadius * 0.6f);
    g.setColour (Skin::amber);
    g.fillPath (notch, juce::AffineTransform::rotation (angle).translated (centre));
}

void WinampLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height, float sliderPos,
                                          float, float, juce::Slider::SliderStyle style, juce::Slider& slider)
{
    const auto r = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height);
    const auto vertical = style == juce::Slider::LinearVertical;

    // Recessed groove (EQ-window style).
    const auto groove = vertical ? r.withSizeKeepingCentre (4.0f, r.getHeight()) : r.withSizeKeepingCentre (r.getWidth(), 4.0f);
    g.setColour (Skin::lcd);
    g.fillRect (groove);
    Skin::drawBevel (g, groove, false);

    // Filled part.
    g.setColour (Skin::green.withAlpha (slider.isEnabled() ? 0.8f : 0.3f));
    if (vertical)
        g.fillRect (groove.withTop (sliderPos).reduced (1.0f, 0.0f));
    else
        g.fillRect (groove.withRight (sliderPos).reduced (0.0f, 1.0f));

    // Thumb: small embossed steel block.
    const auto thumb = vertical ? juce::Rectangle<float> (r.getWidth() * 0.8f, 8.0f).withCentre ({ r.getCentreX(), sliderPos })
                                : juce::Rectangle<float> (8.0f, r.getHeight() * 0.8f).withCentre ({ sliderPos, r.getCentreY() });
    Skin::fillBrushedSteel (g, thumb);
    Skin::drawBevel (g, thumb, true);
}

void WinampLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour&,
                                              bool highlighted, bool down)
{
    auto r = button.getLocalBounds().toFloat();
    const auto on = button.getToggleState();
    Skin::fillBrushedSteel (g, r, down || on);
    if (highlighted && ! down)
    {
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.fillRect (r);
    }
    Skin::drawBevel (g, r, ! (down || on));
}

void WinampLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& button, bool, bool down)
{
    auto area = button.getLocalBounds().toFloat().reduced (3.0f, 2.0f);
    if (down)
        area.translate (1.0f, 1.0f);
    const auto colour = button.getToggleState() ? Skin::amber : Skin::text;
    PixelFont::drawFitted (g, button.getButtonText(), area, juce::Justification::centred,
                           button.isEnabled() ? colour : colour.withAlpha (0.4f), false);
}

void WinampLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& button, bool, bool)
{
    auto r = button.getLocalBounds().toFloat();
    const auto led = juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ r.getX() + 7.0f, r.getCentreY() });
    g.setColour (Skin::lcd);
    g.fillRect (led.expanded (1.0f));
    g.setColour (button.getToggleState() ? Skin::green : Skin::green.withAlpha (0.12f));
    g.fillRect (led);
    if (button.getToggleState())
    {
        g.setColour (Skin::green.withAlpha (0.25f));
        g.fillRect (led.expanded (2.0f));
    }

    PixelFont::drawFitted (g, button.getButtonText(), r.withTrimmedLeft (15.0f), juce::Justification::centredLeft,
                           Skin::text, false);
}

void WinampLookAndFeel::drawComboBox (juce::Graphics& g, int width, int height, bool, int, int, int, int, juce::ComboBox&)
{
    const auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height);
    Skin::drawLcdPanel (g, r);

    juce::Path arrow;
    const auto ax = (float) width - 9.0f, ay = (float) height * 0.5f;
    arrow.addTriangle (ax - 4.0f, ay - 2.0f, ax + 4.0f, ay - 2.0f, ax, ay + 3.0f);
    g.setColour (Skin::green);
    g.fillPath (arrow);
}

juce::Font WinampLookAndFeel::getComboBoxFont (juce::ComboBox& box)
{
    return getLcdFont (juce::jmin (13.0f, (float) box.getHeight() * 0.7f));
}

void WinampLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (2, 1, box.getWidth() - 18, box.getHeight() - 2);
    label.setFont (getComboBoxFont (box));
}

void WinampLookAndFeel::drawLabel (juce::Graphics& g, juce::Label& label)
{
    if (label.isBeingEdited())
        return;

    g.setColour (label.findColour (juce::Label::textColourId).withMultipliedAlpha (label.isEnabled() ? 1.0f : 0.5f));
    g.setFont (getLabelFont (label));
    g.drawFittedText (label.getText(), label.getLocalBounds().reduced (1), label.getJustificationType(), 1, 0.8f);
}

juce::Font WinampLookAndFeel::getLabelFont (juce::Label& label)
{
    return getLcdFont (juce::jmin (12.0f, (float) label.getHeight() * 0.85f));
}

void WinampLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int width, int height)
{
    Skin::drawLcdPanel (g, { 0.0f, 0.0f, (float) width, (float) height });
}

void WinampLookAndFeel::drawScrollbar (juce::Graphics& g, juce::ScrollBar&, int x, int y, int width, int height,
                                       bool isVertical, int thumbStart, int thumbSize, bool, bool)
{
    const auto track = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height);
    g.setColour (Skin::lcd);
    g.fillRect (track);

    const auto thumb = isVertical ? juce::Rectangle<float> ((float) x, (float) thumbStart, (float) width, (float) thumbSize)
                                  : juce::Rectangle<float> ((float) thumbStart, (float) y, (float) thumbSize, (float) height);
    Skin::fillBrushedSteel (g, thumb.reduced (1.0f));
    Skin::drawBevel (g, thumb.reduced (1.0f), true);
}
} // namespace grim
