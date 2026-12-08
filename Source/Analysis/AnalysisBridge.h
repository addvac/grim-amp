#pragma once

#include "Core/LockFree.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <cmath>

namespace grim
{
/**
    Audio-thread -> UI channel for everything the editor visualises.

    - Scope: mono samples through a wait-free SPSC ring, plus the fundamental
      of the newest voice so the Phase 4 oscilloscope can lock its trigger to
      whole cycles (readable waveforms under heavy FM and wavefolding).
    - Meters: per-channel peak (max-hold until the UI takes it) and block RMS.

    The audio thread only writes; the UI only reads. No locks, no allocation.
*/
class AnalysisBridge
{
public:
    static constexpr int scopeCapacity = 1 << 15;

    // ---- audio thread --------------------------------------------------------
    void pushBlock (const float* left, const float* right, int numSamples, float fundamentalHz) noexcept
    {
        std::array<float, 256> mono {};
        float sumL = 0.0f, sumR = 0.0f, peakL = 0.0f, peakR = 0.0f;

        for (int start = 0; start < numSamples; start += (int) mono.size())
        {
            const auto n = juce::jmin ((int) mono.size(), numSamples - start);

            for (int i = 0; i < n; ++i)
            {
                const auto l = left[start + i];
                const auto r = right[start + i];
                mono[(size_t) i] = 0.5f * (l + r);
                sumL += l * l;
                sumR += r * r;
                peakL = juce::jmax (peakL, std::abs (l));
                peakR = juce::jmax (peakR, std::abs (r));
            }

            scope.push (mono.data(), n);
        }

        atomicStoreMax (peak[0], peakL);
        atomicStoreMax (peak[1], peakR);

        const auto inv = 1.0f / (float) juce::jmax (1, numSamples);
        rms[0].store (std::sqrt (sumL * inv), std::memory_order_relaxed);
        rms[1].store (std::sqrt (sumR * inv), std::memory_order_relaxed);
        scopeFundamental.store (fundamentalHz, std::memory_order_relaxed);
    }

    void setSampleRate (double sr) noexcept { sampleRate.store ((float) sr, std::memory_order_relaxed); }

    // ---- UI thread -----------------------------------------------------------
    /** Peak since the last call (meters apply their own decay). */
    float takePeak (int channel) noexcept { return peak[(size_t) channel].exchange (0.0f, std::memory_order_relaxed); }
    float getRms (int channel) const noexcept { return rms[(size_t) channel].load (std::memory_order_relaxed); }

    int readScope (float* destination, int maxSamples) noexcept { return scope.pop (destination, maxSamples); }
    void trimScope (int keepNewest) noexcept { scope.discardAllBut (keepNewest); }

    float getScopeFundamental() const noexcept { return scopeFundamental.load (std::memory_order_relaxed); }
    float getSampleRate() const noexcept { return sampleRate.load (std::memory_order_relaxed); }

private:
    SpscRing<float> scope { scopeCapacity };
    std::array<std::atomic<float>, 2> peak {};
    std::array<std::atomic<float>, 2> rms {};
    std::atomic<float> scopeFundamental { 0.0f };
    std::atomic<float> sampleRate { 44100.0f };
};
} // namespace grim
