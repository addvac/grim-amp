#pragma once

#include "Engine/Module.h"
#include <cmath>
#include <cstdint>

namespace grim
{
// =============================================================================
/** Cross-modulation between generators. A generator may use any generator
    *earlier* in the list as its modulator (render order makes this causal). */
enum class CrossModType { fm = 0, pm, am };

inline constexpr int kMaxCrossModSources = 8;

/** Shared ParamSpec entries; each generator appends these to its own table. */
#define GRIM_CROSSMOD_PARAM_SPECS                                                                   \
    { "xmodSource", "X-Mod From", 0.0f, (float) kMaxCrossModSources, 0.0f, 0.0f, kMaxCrossModSources + 1, false }, \
    { "xmodType",   "X-Mod Type", 0.0f, 2.0f, 0.0f, 0.0f, 3, false },                              \
    { "xmodAmount", "X-Mod Amount", 0.0f, 1.0f, 0.0f }

struct CrossMod
{
    CrossModType type = CrossModType::fm;
    float amount = 0.0f;
    const float* left = nullptr;
    const float* right = nullptr;

    bool isActive() const noexcept { return left != nullptr && amount > 0.0f; }
    float signal (int i) const noexcept { return 0.5f * (left[i] + right[i]); }

    /** sourceParam: 0 = off, n = generator n (1-based) in the list. */
    static CrossMod resolve (const VoiceRenderContext& ctx, float sourceParam, float typeParam, float amountParam) noexcept
    {
        CrossMod x;
        const auto index = juce::roundToInt (sourceParam) - 1;
        if (index < 0 || index >= (int) ctx.earlierGenerators.size())
            return x;

        x.type = (CrossModType) juce::jlimit (0, 2, juce::roundToInt (typeParam));
        x.amount = juce::jlimit (0.0f, 1.0f, amountParam);
        x.left = ctx.earlierGenerators[(size_t) index].left;
        x.right = ctx.earlierGenerators[(size_t) index].right;
        return x;
    }

    /** Per-sample frequency multiplier (linear through-zero FM, index up to 8). */
    float fmMultiplier (int i) const noexcept { return type == CrossModType::fm ? 1.0f + amount * 8.0f * signal (i) : 1.0f; }

    /** Per-sample phase offset in cycles (PM, up to +-2 cycles). */
    float pmOffset (int i) const noexcept { return type == CrossModType::pm ? amount * 2.0f * signal (i) : 0.0f; }

    /** Per-sample gain (AM: crossfades from 1 to the modulator, i.e. ring modulation at full amount). */
    float amGain (int i) const noexcept { return type == CrossModType::am ? 1.0f - amount + amount * signal (i) : 1.0f; }
};

// =============================================================================
/** Small, allocation-free PRNG for per-voice randomness on the audio thread. */
struct FastRandom
{
    uint32_t state = 0x9e3779b9u;

    void seed (uint32_t s) noexcept { state = s != 0 ? s : 0x9e3779b9u; }

    uint32_t next() noexcept
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }

    float nextFloat() noexcept { return (float) (next() >> 8) * (1.0f / 16777216.0f); }   // [0, 1)
    float nextBipolar() noexcept { return nextFloat() * 2.0f - 1.0f; }
};

inline float wrapPhase (float p) noexcept { return p - std::floor (p); }
inline double wrapPhase (double p) noexcept { return p - std::floor (p); }

/** Constant-power pan gains for -1..1. */
inline std::pair<float, float> panGains (float pan) noexcept
{
    const auto angle = (juce::jlimit (-1.0f, 1.0f, pan) + 1.0f) * juce::MathConstants<float>::pi * 0.25f;
    return { std::cos (angle), std::sin (angle) };
}

inline float noteFromFrequency (float hz) noexcept { return 69.0f + 12.0f * std::log2 (juce::jmax (1.0f, hz) / 440.0f); }
} // namespace grim
