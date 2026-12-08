#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace grim::PixelFont
{
/**
    5x7 bitmap font drawn as square "pixels", for the LCD panels and title
    bars (the crisp look of early-2000s player skins). Letters render in
    upper case; unknown characters render as a blank cell.
*/
inline constexpr int glyphWidth = 5;
inline constexpr int glyphHeight = 7;

/** Width in pixels of `text` at `scale` (1 pixel gap between glyphs). */
int getTextWidth (const juce::String& text, float scale) noexcept;

/** Draws with the top-left of the first glyph at (x, y). */
void draw (juce::Graphics& g, const juce::String& text, float x, float y, float scale, juce::Colour colour);

/** Draws fitted into `area` with the justification given (scale picked from the height). */
void drawFitted (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> area,
                 juce::Justification justification, juce::Colour colour, bool glow = true);
}
