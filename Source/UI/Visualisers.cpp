#include "UI/Visualisers.h"
#include "UI/PixelFont.h"

namespace grim
{
// =============================================================================
void AnalysisFeed::pull()
{
    for (;;)
    {
        const auto n = bridge.readScope (scratch.data(), (int) scratch.size());
        if (n <= 0)
            break;

        for (int i = 0; i < n; ++i)
        {
            history[(size_t) writePosition] = scratch[(size_t) i];
            writePosition = (writePosition + 1) % historySize;
        }
    }
}

void AnalysisFeed::copyLatest (float* destination, int count) const
{
    count = juce::jmin (count, historySize);
    auto start = writePosition - count;
    if (start < 0)
        start += historySize;

    for (int i = 0; i < count; ++i)
        destination[i] = history[(size_t) ((start + i) % historySize)];
}

// =============================================================================
void LedMeter::setLevel (float linearPeak)
{
    level = juce::jmax (linearPeak, level * 0.86f);   // instant attack, ~300 ms fall at 30 fps
    if (level >= hold)
    {
        hold = level;
        holdFrames = 30;
    }
    else if (--holdFrames < 0)
        hold *= 0.92f;

    repaint();
}

void LedMeter::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    Skin::drawLcdPanel (g, r);
    r = r.reduced (2.0f);

    constexpr int segments = 16;
    const auto vertical = r.getHeight() > r.getWidth();
    const auto toFraction = [] (float gain) { return juce::jmap (juce::Decibels::gainToDecibels (gain, -48.0f), -48.0f, 3.0f, 0.0f, 1.0f); };
    const auto lit = toFraction (level);
    const auto holdSeg = (int) (toFraction (hold) * segments);

    for (int s = 0; s < segments; ++s)
    {
        const auto colour = s >= segments - 2 ? Skin::red : s >= segments - 5 ? Skin::amber : Skin::green;
        const auto on = (float) s / (float) segments < lit || s == holdSeg - 1;
        g.setColour (on ? colour : colour.withAlpha (0.1f));

        if (vertical)
        {
            const auto h = r.getHeight() / (float) segments;
            g.fillRect (r.getX(), r.getBottom() - (float) (s + 1) * h + 1.0f, r.getWidth(), h - 1.5f);
        }
        else
        {
            const auto w = r.getWidth() / (float) segments;
            g.fillRect (r.getX() + (float) s * w, r.getY(), w - 1.5f, r.getHeight());
        }
    }
}

// =============================================================================
void Oscilloscope::resized()
{
    phosphor = juce::Image (juce::Image::ARGB, juce::jmax (1, getWidth()), juce::jmax (1, getHeight()), true);
}

void Oscilloscope::refresh()
{
    const auto sr = juce::jmax (8000.0f, feed.getSampleRate());
    const auto f0 = feed.getFundamental();
    const auto period = f0 > 10.0f ? sr / f0 : sr / 50.0f;
    const auto span = juce::jlimit (64, 8192, (int) std::round (period * 2.0f));
    const auto searchLength = juce::jlimit (16, 8192, (int) std::ceil (period));

    // Need: span to display + one period to search for the trigger.
    const auto total = span + searchLength + 2;
    window.resize ((size_t) total);
    feed.copyLatest (window.data(), total);

    // Candidate triggers: rising zero crossings in the oldest period of the window.
    constexpr int comparePoints = 64;
    auto bestStart = 0;
    auto bestScore = std::numeric_limits<float>::max();
    auto foundAny = false;

    for (int i = 1; i <= searchLength; ++i)
    {
        if (! (window[(size_t) i - 1] < 0.0f && window[(size_t) i] >= 0.0f))
            continue;

        foundAny = true;
        if (! hasPrevious || (int) previousFrame.size() != comparePoints)
        {
            bestStart = i;
            break;
        }

        float score = 0.0f;
        for (int k = 0; k < comparePoints; ++k)
        {
            const auto idx = i + (int) ((float) k / (float) comparePoints * (float) span);
            score += std::abs (window[(size_t) idx] - previousFrame[(size_t) k]);
        }

        if (score < bestScore)
        {
            bestScore = score;
            bestStart = i;
        }
    }

    if (! foundAny)
        bestStart = searchLength;   // free-run when there is no crossing (silence or DC)

    display.assign (window.begin() + bestStart, window.begin() + bestStart + span);

    previousFrame.resize ((size_t) comparePoints);
    for (int k = 0; k < comparePoints; ++k)
        previousFrame[(size_t) k] = display[(size_t) ((float) k / (float) comparePoints * (float) span)];
    hasPrevious = true;

    // Phosphor: fade the old image, draw the new trace into it.
    if (phosphor.isValid())
    {
        juce::Graphics pg (phosphor);
        pg.setColour (juce::Colours::black.withAlpha (0.45f));
        pg.fillAll();

        const auto w = (float) phosphor.getWidth(), h = (float) phosphor.getHeight();
        juce::Path trace;
        for (int x = 0; x < (int) w; ++x)
        {
            const auto idx = juce::jmin ((int) display.size() - 1, (int) ((float) x / w * (float) display.size()));
            const auto y = h * 0.5f - juce::jlimit (-1.1f, 1.1f, display[(size_t) idx]) * h * 0.45f;
            if (x == 0) trace.startNewSubPath (0.0f, y);
            else        trace.lineTo ((float) x, y);
        }

        pg.setColour (Skin::green.withAlpha (0.25f));
        pg.strokePath (trace, juce::PathStrokeType (4.0f));
        pg.setColour (Skin::green);
        pg.strokePath (trace, juce::PathStrokeType (1.3f));
    }

    repaint();
}

void Oscilloscope::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    Skin::drawLcdPanel (g, r);

    g.setColour (Skin::green.withAlpha (0.12f));
    g.drawHorizontalLine ((int) r.getCentreY(), r.getX(), r.getRight());
    for (int i = 1; i < 4; ++i)
        g.drawVerticalLine ((int) (r.getX() + r.getWidth() * (float) i / 4.0f), r.getY(), r.getBottom());

    // Phosphor is drawn transparent-over-black so the panel grid shows through.
    g.drawImageAt (phosphor, 0, 0);

    const auto f0 = feed.getFundamental();
    const auto label = f0 > 10.0f ? juce::String (f0, 1) + " HZ" : juce::String ("FREE");
    PixelFont::drawFitted (g, label, r.reduced (4.0f).removeFromTop (10.0f), juce::Justification::topRight, Skin::amber, false);
    Skin::drawBevel (g, r, false);
}

// =============================================================================
SpectrumAnalyser::SpectrumAnalyser (AnalysisFeed& f) : feed (f), data ((size_t) fftSize * 2, 0.0f) {}

void SpectrumAnalyser::refresh()
{
    std::fill (data.begin(), data.end(), 0.0f);
    feed.copyLatest (data.data(), fftSize);
    hann.multiplyWithWindowingTable (data.data(), (size_t) fftSize);
    fft.performFrequencyOnlyForwardTransform (data.data());

    const auto sr = juce::jmax (8000.0f, feed.getSampleRate());
    const auto binHz = sr / (float) fftSize;

    for (int b = 0; b < numBars; ++b)
    {
        const auto lo = 30.0f * std::pow (16000.0f / 30.0f, (float) b / (float) numBars);
        const auto hi = 30.0f * std::pow (16000.0f / 30.0f, (float) (b + 1) / (float) numBars);
        const auto b0 = juce::jlimit (1, fftSize / 2 - 1, (int) (lo / binHz));
        const auto b1 = juce::jlimit (b0, fftSize / 2 - 1, (int) (hi / binHz));

        float magnitude = 0.0f;
        for (int k = b0; k <= b1; ++k)
            magnitude = juce::jmax (magnitude, data[(size_t) k]);

        const auto db = juce::Decibels::gainToDecibels (magnitude / (float) fftSize * 4.0f, -72.0f);
        const auto value = juce::jmap (db, -72.0f, 0.0f, 0.0f, 1.0f);

        bars[(size_t) b] = juce::jmax (value, bars[(size_t) b] - 0.04f);
        peaks[(size_t) b] = juce::jmax (bars[(size_t) b], peaks[(size_t) b] - 0.012f);
    }

    repaint();
}

void SpectrumAnalyser::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    Skin::drawLcdPanel (g, r);
    const auto inner = r.reduced (3.0f);
    const auto barWidth = inner.getWidth() / (float) numBars;

    for (int b = 0; b < numBars; ++b)
    {
        const auto x = inner.getX() + (float) b * barWidth;
        const auto h = bars[(size_t) b] * inner.getHeight();
        g.setGradientFill (juce::ColourGradient (Skin::red, x, inner.getY(), Skin::green, x, inner.getBottom(), false));
        g.fillRect (x + 0.5f, inner.getBottom() - h, barWidth - 1.5f, h);

        g.setColour (Skin::text.withAlpha (0.8f));
        g.fillRect (x + 0.5f, inner.getBottom() - peaks[(size_t) b] * inner.getHeight() - 1.0f, barWidth - 1.5f, 1.0f);
    }
}
} // namespace grim
