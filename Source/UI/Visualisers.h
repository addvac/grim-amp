#pragma once

#include "Analysis/AnalysisBridge.h"
#include "UI/WinampLookAndFeel.h"
#include <juce_dsp/juce_dsp.h>
#include <vector>

namespace grim
{
/**
    Message-thread history of the output signal. The single consumer of the
    AnalysisBridge scope ring; the oscilloscope and spectrum both read from it.
*/
class AnalysisFeed
{
public:
    static constexpr int historySize = 16384;

    explicit AnalysisFeed (AnalysisBridge& b) : bridge (b), history ((size_t) historySize, 0.0f) {}

    /** Call from a UI timer. */
    void pull();

    /** Copies the newest `count` samples, oldest first. */
    void copyLatest (float* destination, int count) const;

    float getFundamental() const noexcept { return bridge.getScopeFundamental(); }
    float getSampleRate() const noexcept  { return bridge.getSampleRate(); }

private:
    AnalysisBridge& bridge;
    std::vector<float> history;
    int writePosition = 0;
    std::array<float, 4096> scratch {};
};

// =============================================================================
/** Classic segmented green-yellow-red peak meter with peak hold. */
class LedMeter final : public juce::Component
{
public:
    void setLevel (float linearPeak);
    void paint (juce::Graphics&) override;

private:
    float level = 0.0f, hold = 0.0f;
    int holdFrames = 0;
};

// =============================================================================
/**
    Pitch-tracked, cycle-locked phosphor oscilloscope.

    The window spans two periods of the newest voice's fundamental. Among the
    rising zero crossings one period back, the one whose waveform best matches
    the previous frame is chosen as the trigger, so even heavily FM'd or
    wavefolded bass stays still on screen instead of jittering between
    crossings. Old frames fade like CRT phosphor.
*/
class Oscilloscope final : public juce::Component
{
public:
    explicit Oscilloscope (AnalysisFeed& f) : feed (f) {}

    void refresh();
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    AnalysisFeed& feed;
    juce::Image phosphor;
    std::vector<float> window, previousFrame, display;
    bool hasPrevious = false;
};

// =============================================================================
/** Winamp-style mini spectrum analyser: log-spaced bars with falling peak caps. */
class SpectrumAnalyser final : public juce::Component
{
public:
    static constexpr int numBars = 24;

    explicit SpectrumAnalyser (AnalysisFeed& f);
    void refresh();
    void paint (juce::Graphics&) override;

private:
    static constexpr int fftOrder = 11;
    static constexpr int fftSize = 1 << fftOrder;

    AnalysisFeed& feed;
    juce::dsp::FFT fft { fftOrder };
    juce::dsp::WindowingFunction<float> hann { (size_t) fftSize, juce::dsp::WindowingFunction<float>::hann };
    std::vector<float> data;
    std::array<float, numBars> bars {}, peaks {};
};
} // namespace grim
