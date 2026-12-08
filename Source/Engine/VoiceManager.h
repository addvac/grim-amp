#pragma once

#include "Engine/Module.h"
#include <array>

namespace grim
{
enum class VoiceMode { poly = 0, mono, legato };

struct Voice
{
    bool active = false;        // producing sound (gate on or releasing)
    bool gate = false;          // key (or sustain pedal) still held
    bool sustained = false;     // key released while the pedal was down
    int note = 60;
    float velocity = 1.0f;
    float noteRandom = 0.0f;
    uint64_t startOrder = 0;    // larger = newer

    float pitch = 60.0f;        // current pitch in semitones (glides toward note)
    float lastEnvelope = 0.0f;  // amp envelope at the start of the current control block

    juce::ADSR amp;
};

/**
    Fixed pool of kMaxVoices voices with poly / mono / legato allocation,
    oldest-released-first stealing, glide, and sustain pedal handling.

    Entirely allocation-free; MIDI handling happens on the audio thread.
    The listener is told about every note start so the engine can reset
    generator phases and per-voice LFOs.
*/
class VoiceManager
{
public:
    struct Listener
    {
        virtual ~Listener() = default;
        virtual void voiceStarted (int voiceIndex, const Voice& voice, bool legato) noexcept = 0;
    };

    struct Settings
    {
        VoiceMode mode = VoiceMode::poly;
        int polyphony = 8;
        float glideSeconds = 0.0f;
        float pitchBendRange = 2.0f;
        juce::ADSR::Parameters amp { 0.002f, 0.2f, 1.0f, 0.08f };
    };

    void prepare (double baseSampleRate);
    void setListener (Listener* l) noexcept { listener = l; }

    /** Called once per block before MIDI is handled. `envelopeRate` is the rate
        the amp envelopes are clocked at (the oversampled generator rate). */
    void setSettings (const Settings& newSettings, double envelopeRate) noexcept;

    void handleMidi (const juce::MidiMessage& message) noexcept;
    void allNotesOff (bool immediately) noexcept;

    /** Moves pitches toward their targets by one control block. */
    void advanceGlide (int numBaseSamples) noexcept;

    float frequencyFor (const Voice& voice) const noexcept;

    /** Indices of active voices, oldest first, newest last. Valid until the next MIDI event. */
    std::span<const int> getActiveVoices() const noexcept { return { activeList.data(), (size_t) numActive }; }

    Voice& getVoice (int index) noexcept             { return voices[(size_t) index]; }
    const Voice& getVoice (int index) const noexcept { return voices[(size_t) index]; }

    /** Newest sounding voice, or the last one that sounded (for global modulation), or -1. */
    int getReferenceVoice() const noexcept;

    /** Retires voices whose envelopes have finished. Call after rendering a block. */
    void reapFinishedVoices() noexcept;

    float getModWheel() const noexcept   { return modWheel; }
    float getPitchBend() const noexcept  { return pitchBend; }
    float getAftertouch() const noexcept { return aftertouch; }

private:
    void noteOn (int note, float velocity) noexcept;
    void noteOff (int note) noexcept;
    void setSustain (bool down) noexcept;
    void startVoice (int voiceIndex, int note, float velocity, bool legato, float startPitch) noexcept;
    void releaseVoice (Voice& voice) noexcept;
    int findVoiceToUse() noexcept;
    void rebuildActiveList() noexcept;

    // Mono note stack (last-note priority)
    void pushHeld (int note) noexcept;
    void removeHeld (int note) noexcept;

    std::array<Voice, kMaxVoices> voices;
    std::array<int, kMaxVoices> activeList {};
    int numActive = 0;
    int lastReferenceVoice = -1;

    std::array<int, 128> heldStack {};
    int numHeld = 0;

    Settings settings;
    double sampleRate = 44100.0;
    uint64_t startCounter = 0;
    float lastNotePlayed = -1.0f;
    bool sustainDown = false;
    float modWheel = 0.0f, pitchBend = 0.0f, aftertouch = 0.0f;
    juce::Random random { 0x6772696d };
    Listener* listener = nullptr;
};
} // namespace grim
