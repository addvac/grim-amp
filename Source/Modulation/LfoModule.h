#pragma once

#include "Engine/Module.h"
#include "Core/LockFree.h"
#include "Modulation/BreakpointShape.h"
#include <array>

namespace grim
{
/**
    Drawable multi-breakpoint LFO.

    Modes
    - Free:     one global phase shared by all voices. With Sync and the host
                playing it is locked to the song position, so wobbles land on
                the grid no matter where playback starts.
    - Trigger:  per-voice phase, restarted on every note, loops.
    - Envelope: per-voice one-shot; holds the last point's value at the end.
    - Loop:     per-voice; plays 0..1 once, then loops [loopStart, 1) while the
                note lasts (sustain-loop style "riddim stutter" shapes).

    Threading
    - setShape() runs on the message thread and hands a rendered table to the
      audio thread through a wait-free TripleBuffer.
    - All per-voice state is fixed-size; nothing here allocates after construction.
*/
class LfoModule final : public ModulatorModule
{
public:
    enum class Mode { free = 0, trigger, envelope, loop };
    enum class RateMode { hertz = 0, sync };

    enum ParamIndex
    {
        pMode = 0,
        pRateMode,
        pRateHz,
        pSyncDivision,
        pPhaseOffset,
        pLoopStart,
        numParams
    };

    static const ModuleTypeInfo typeInfo;
    static const juce::StringArray& getSyncDivisionNames();
    static double getSyncDivisionBeats (int index) noexcept;

    LfoModule (const juce::String& instanceId, const ModuleTypeInfo& typeInfoToUse);

    // ---- message thread ------------------------------------------------------
    void setShape (const std::vector<Breakpoint>& sanitisedPoints) noexcept;

    /** Phase of the newest voice (or the global phase) for the editor's playhead. */
    float getDisplayPhase() const noexcept { return displayPhase.load (std::memory_order_relaxed); }

    // ---- Module --------------------------------------------------------------
    void prepare (const EngineSpec& spec) override;

    // ---- ModulatorModule (audio thread) ----------------------------------------
    void beginBlock (const TransportInfo& transport) noexcept override;
    void startVoice (int voiceIndex) noexcept override;
    float getValue (int voiceIndex) const noexcept override;
    void advance (int numSamples, std::span<const int> activeVoices) noexcept override;

private:
    float readAt (double phase) const noexcept;
    double effectiveLoopPhase (double runningPhase) const noexcept;
    float getParamPlain (int index) const noexcept;

    TripleBuffer<BreakpointShape::Table> shapeTables;

    // Audio-thread state
    double sampleRate = 44100.0;
    double increment = 0.0;            // cycles per sample
    double globalPhase = 0.0;
    std::array<double, kMaxVoices> voicePhase {};
    Mode mode = Mode::trigger;
    float phaseOffset = 0.0f;
    float loopStart = 0.0f;

    std::atomic<float> displayPhase { 0.0f };
};
} // namespace grim
