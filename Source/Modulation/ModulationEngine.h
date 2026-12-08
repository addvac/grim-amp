#pragma once

#include "Engine/EngineSnapshot.h"
#include "Engine/VoiceManager.h"

namespace grim
{
/**
    Control-rate modulation routing, evaluated once per kControlBlockSize samples.

    1. Source values: fixed sources (macros, wheel, bend, velocity, key, amp env,
       note random) plus every modulator module, per active voice, and once more
       for the "reference" (newest) voice to drive global destinations.
    2. Routes accumulate source * depth into normalised offsets: per voice for
       generator parameters, globally for effect parameters.
    3. Resolution: plain value = range.convertFrom0to1(clamp(base + offset)),
       written to flat arrays that modules read through a const float*.
    4. UI feedback: each destination's display value and each route's live
       amount are stored in atomics for the editor to poll.

    All state lives in the snapshot's preallocated scratch arrays, so these
    functions are allocation-free and lock-free.
*/
namespace ModulationEngine
{
    struct GlobalInputs
    {
        std::array<float, kNumMacros> macros {};
        float modWheel = 0.0f;
        float pitchBend = 0.0f;
        float aftertouch = 0.0f;
    };

    void beginBlock (EngineSnapshot& snapshot, const TransportInfo& transport) noexcept;
    void voiceStarted (EngineSnapshot& snapshot, int voiceIndex) noexcept;
    void evaluate (EngineSnapshot& snapshot, const VoiceManager& voices, const GlobalInputs& inputs) noexcept;
    void advance (EngineSnapshot& snapshot, std::span<const int> activeVoices, int numBaseSamples) noexcept;

    inline const float* voiceParams (const EngineSnapshot& s, int voiceIndex, int destOffset) noexcept
    {
        return s.voiceResolved.data() + (size_t) voiceIndex * (size_t) s.numDestinations() + (size_t) destOffset;
    }

    inline const float* globalParams (const EngineSnapshot& s, int destOffset) noexcept
    {
        return s.globalResolved.data() + (size_t) destOffset;
    }
}
} // namespace grim
