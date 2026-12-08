#pragma once

#include <cmath>
#include <juce_core/juce_core.h>

namespace grim
{
/**
    Zero-delay-feedback (topology-preserving transform) state variable filter,
    after Zavalishin / Simper. Stable under fast modulation, self-oscillates
    cleanly at full resonance. One instance = one channel.

    Also provides Simper's bell and shelf responses, which the EQ builds on.
*/
struct ZdfSvf
{
    struct Outputs { float low, band, high; };

    float ic1 = 0.0f, ic2 = 0.0f;   // integrator states
    float g = 0.0f, k = 1.0f, a1 = 1.0f, a2 = 0.0f, a3 = 0.0f;

    void reset() noexcept { ic1 = ic2 = 0.0f; }

    /** cutoff in Hz, k = 1/Q (2 = no resonance, -> 0 = self-oscillation). */
    void setCoefficients (double cutoffHz, double sampleRate, float damping) noexcept
    {
        const auto fc = juce::jlimit (5.0, sampleRate * 0.49, cutoffHz);
        setG ((float) std::tan (juce::MathConstants<double>::pi * fc / sampleRate), damping);
    }

    void setG (float newG, float damping) noexcept
    {
        g = newG;
        k = damping;
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    Outputs process (float x) noexcept
    {
        const auto v3 = x - ic2;
        const auto v1 = a1 * ic1 + a2 * v3;
        const auto v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        return { v2, v1, x - k * v1 - v2 };
    }

    /** Resonance 0..1 to damping k. */
    static float dampingFromResonance (float resonance) noexcept
    {
        return 2.0f * (1.0f - 0.995f * juce::jlimit (0.0f, 1.0f, resonance));
    }
};

/** Simper EQ shapes on top of the SVF core. */
struct ZdfEqBand
{
    enum class Shape { bell = 0, lowShelf, highShelf, lowCut, highCut };

    ZdfSvf svf;
    Shape shape = Shape::bell;
    float A = 1.0f;

    void setup (Shape s, double frequency, double sampleRate, float gainDb, float q) noexcept
    {
        shape = s;
        A = std::pow (10.0f, gainDb / 40.0f);
        const auto base = (float) std::tan (juce::MathConstants<double>::pi
                                            * juce::jlimit (10.0, sampleRate * 0.49, frequency) / sampleRate);
        const auto safeQ = juce::jmax (0.1f, q);

        switch (s)
        {
            case Shape::bell:      svf.setG (base, 1.0f / (safeQ * A)); break;
            case Shape::lowShelf:  svf.setG (base / std::sqrt (A), 1.0f / safeQ); break;
            case Shape::highShelf: svf.setG (base * std::sqrt (A), 1.0f / safeQ); break;
            case Shape::lowCut:
            case Shape::highCut:   svf.setG (base, 1.0f / safeQ); break;
        }
    }

    float process (float x) noexcept
    {
        const auto o = svf.process (x);
        switch (shape)
        {
            case Shape::bell:      return x + svf.k * (A * A - 1.0f) * o.band;
            case Shape::lowShelf:  return x + svf.k * (A - 1.0f) * o.band + (A * A - 1.0f) * o.low;
            case Shape::highShelf: return A * A * o.high + svf.k * A * o.band + o.low;
            case Shape::lowCut:    return o.high;
            case Shape::highCut:   return o.low;
        }
        return x;
    }
};
} // namespace grim
