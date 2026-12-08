#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace grim
{
/** The GRIM//AMP palette: gunmetal, brushed steel, phosphor accents. */
namespace Skin
{
    inline const juce::Colour background   { 0xff22252a };
    inline const juce::Colour panel        { 0xff343941 };
    inline const juce::Colour steelLight   { 0xff7a838e };
    inline const juce::Colour steelMid     { 0xff4f565f };
    inline const juce::Colour steelDark    { 0xff2b2f35 };
    inline const juce::Colour bevelLight   { 0xff9aa3ad };
    inline const juce::Colour bevelShadow  { 0xff0e1012 };
    inline const juce::Colour lcd          { 0xff070b08 };
    inline const juce::Colour lcdGrid      { 0xff0f1a12 };
    inline const juce::Colour green        { 0xff39ff6a };
    inline const juce::Colour amber        { 0xffffb000 };
    inline const juce::Colour cyan         { 0xff33e0ff };
    inline const juce::Colour red          { 0xffff3b30 };
    inline const juce::Colour text         { 0xffd5dbe0 };

    /** Raised (or sunken) 3D bevel around `r`. */
    void drawBevel (juce::Graphics& g, juce::Rectangle<float> r, bool raised, float thickness = 1.0f);

    /** Brushed-steel fill: vertical gradient plus fine horizontal grain. */
    void fillBrushedSteel (juce::Graphics& g, juce::Rectangle<float> r, bool darker = false);

    /** Recessed LCD: black glass, faint dot grid, sunken bevel. */
    void drawLcdPanel (juce::Graphics& g, juce::Rectangle<float> r);

    /** Winamp-style title bar: striped bands either side of a pixel-font title. */
    void drawTitleBar (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& title, bool active);
}

/**
    Custom LookAndFeel in the spirit of early-2000s media-player skins:
    beveled steel, embossed buttons, LCD combo boxes, LED-ring knobs with
    a cyan modulation arc (read from the slider's "modValue" property).
*/
class WinampLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    WinampLookAndFeel();

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                           float startAngle, float endAngle, juce::Slider&) override;

    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                           float minSliderPos, float maxSliderPos, juce::Slider::SliderStyle, juce::Slider&) override;

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool highlighted, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool highlighted, bool down) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool highlighted, bool down) override;

    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown, int buttonX, int buttonY,
                       int buttonW, int buttonH, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;

    void drawLabel (juce::Graphics&, juce::Label&) override;
    juce::Font getLabelFont (juce::Label&) override;

    void drawPopupMenuBackground (juce::Graphics&, int width, int height) override;
    void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y, int width, int height, bool isVertical,
                        int thumbStartPosition, int thumbSize, bool isMouseOver, bool isMouseDown) override;

    static juce::Font getLcdFont (float height);
};
} // namespace grim
