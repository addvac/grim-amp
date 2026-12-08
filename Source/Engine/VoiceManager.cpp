#include "Engine/VoiceManager.h"
#include <cmath>

namespace grim
{
void VoiceManager::prepare (double baseSampleRate)
{
    sampleRate = baseSampleRate;
    for (auto& v : voices)
    {
        v = Voice {};
        v.amp.setSampleRate (baseSampleRate);
    }

    numActive = 0;
    numHeld = 0;
    lastReferenceVoice = -1;
    lastNotePlayed = -1.0f;
    sustainDown = false;
}

void VoiceManager::setSettings (const Settings& newSettings, double envelopeRate) noexcept
{
    settings = newSettings;
    settings.polyphony = juce::jlimit (1, kMaxVoices, settings.polyphony);

    for (auto& v : voices)
    {
        v.amp.setSampleRate (envelopeRate);
        v.amp.setParameters (settings.amp);
    }
}

void VoiceManager::handleMidi (const juce::MidiMessage& m) noexcept
{
    if (m.isNoteOn())
        noteOn (m.getNoteNumber(), m.getFloatVelocity());
    else if (m.isNoteOff())
        noteOff (m.getNoteNumber());
    else if (m.isPitchWheel())
        pitchBend = juce::jlimit (-1.0f, 1.0f, (float) (m.getPitchWheelValue() - 8192) / 8192.0f);
    else if (m.isChannelPressure())
        aftertouch = (float) m.getChannelPressureValue() / 127.0f;
    else if (m.isSustainPedalOn())
        setSustain (true);
    else if (m.isSustainPedalOff())
        setSustain (false);
    else if (m.isController() && m.getControllerNumber() == 1)
        modWheel = (float) m.getControllerValue() / 127.0f;
    else if (m.isAllSoundOff())
        allNotesOff (true);
    else if (m.isAllNotesOff())
        allNotesOff (false);
}

void VoiceManager::allNotesOff (bool immediately) noexcept
{
    numHeld = 0;
    sustainDown = false;

    for (auto& v : voices)
    {
        if (! v.active)
            continue;

        if (immediately)
        {
            v.amp.reset();
            v.active = v.gate = v.sustained = false;
        }
        else
            releaseVoice (v);
    }

    rebuildActiveList();
}

// -----------------------------------------------------------------------------
void VoiceManager::noteOn (int note, float velocity) noexcept
{
    const auto glide = settings.glideSeconds > 0.0f;

    if (settings.mode == VoiceMode::poly)
    {
        const auto startPitch = glide && lastNotePlayed >= 0.0f ? lastNotePlayed : (float) note;
        startVoice (findVoiceToUse(), note, velocity, false, startPitch);
    }
    else
    {
        pushHeld (note);
        auto& v = voices[0];
        const auto isLegatoChange = settings.mode == VoiceMode::legato && v.active && v.gate;
        const auto startPitch = (glide && v.active) ? v.pitch : (float) note;
        startVoice (0, note, velocity, isLegatoChange, startPitch);
    }

    lastNotePlayed = (float) note;
}

void VoiceManager::noteOff (int note) noexcept
{
    if (settings.mode == VoiceMode::poly)
    {
        for (auto& v : voices)
        {
            if (! v.active || ! v.gate || v.note != note)
                continue;

            if (sustainDown)
                v.sustained = true;
            else
                releaseVoice (v);
        }
        return;
    }

    removeHeld (note);
    auto& v = voices[0];

    if (! v.active || ! v.gate || v.note != note)
        return;

    if (numHeld > 0)
    {
        // Fall back to the most recent key still held (classic mono bass behaviour).
        const auto fallback = heldStack[(size_t) numHeld - 1];
        const auto legato = settings.mode == VoiceMode::legato;
        startVoice (0, fallback, v.velocity, legato, settings.glideSeconds > 0.0f ? v.pitch : (float) fallback);
        lastNotePlayed = (float) fallback;
    }
    else if (sustainDown)
        v.sustained = true;
    else
        releaseVoice (v);
}

void VoiceManager::setSustain (bool down) noexcept
{
    sustainDown = down;
    if (down)
        return;

    for (auto& v : voices)
        if (v.active && v.sustained)
            releaseVoice (v);
}

void VoiceManager::startVoice (int index, int note, float velocity, bool legato, float startPitch) noexcept
{
    auto& v = voices[(size_t) index];

    v.note = note;
    v.velocity = velocity;
    v.startOrder = ++startCounter;
    v.sustained = false;
    v.gate = true;

    if (! legato || ! v.active)
    {
        legato = false;
        v.pitch = startPitch;
        v.noteRandom = random.nextFloat();
        v.lastEnvelope = 0.0f;
        v.amp.reset();
        v.amp.noteOn();
    }

    v.active = true;
    rebuildActiveList();

    if (listener != nullptr)
        listener->voiceStarted (index, v, legato);
}

void VoiceManager::releaseVoice (Voice& v) noexcept
{
    v.gate = false;
    v.sustained = false;
    v.amp.noteOff();
}

int VoiceManager::findVoiceToUse() noexcept
{
    auto firstFree = -1;
    for (int i = 0; i < kMaxVoices && firstFree < 0; ++i)
        if (! voices[(size_t) i].active)
            firstFree = i;

    if (numActive < settings.polyphony && firstFree >= 0)
        return firstFree;

    // Over the polyphony limit: pick a victim, preferring the oldest released voice.
    auto victim = -1;
    for (int pass = 0; pass < 2 && victim < 0; ++pass)
        for (int i = 0; i < numActive; ++i)   // activeList is oldest first
        {
            const auto index = activeList[(size_t) i];
            if (pass == 1 || ! voices[(size_t) index].gate)
            {
                victim = index;
                break;
            }
        }

    if (victim < 0)
        return firstFree >= 0 ? firstFree : 0;

    if (firstFree >= 0)
    {
        // Soft steal: let the victim fade with its release on a spare physical voice.
        releaseVoice (voices[(size_t) victim]);
        return firstFree;
    }

    return victim;   // hard steal: the pool is exhausted
}

void VoiceManager::rebuildActiveList() noexcept
{
    numActive = 0;
    for (int i = 0; i < kMaxVoices; ++i)
        if (voices[(size_t) i].active)
            activeList[(size_t) numActive++] = i;

    // Insertion sort by start order (at most 16 entries).
    for (int i = 1; i < numActive; ++i)
    {
        const auto key = activeList[(size_t) i];
        auto j = i - 1;
        while (j >= 0 && voices[(size_t) activeList[(size_t) j]].startOrder > voices[(size_t) key].startOrder)
        {
            activeList[(size_t) j + 1] = activeList[(size_t) j];
            --j;
        }
        activeList[(size_t) j + 1] = key;
    }

    if (numActive > 0)
        lastReferenceVoice = activeList[(size_t) numActive - 1];
}

int VoiceManager::getReferenceVoice() const noexcept
{
    return numActive > 0 ? activeList[(size_t) numActive - 1] : lastReferenceVoice;
}

void VoiceManager::reapFinishedVoices() noexcept
{
    auto changed = false;
    for (auto& v : voices)
        if (v.active && ! v.amp.isActive())
        {
            v.active = v.gate = v.sustained = false;
            changed = true;
        }

    if (changed)
        rebuildActiveList();
}

void VoiceManager::advanceGlide (int numBaseSamples) noexcept
{
    const auto glideSamples = (double) settings.glideSeconds * sampleRate;
    const auto coefficient = glideSamples > 1.0 ? (float) (1.0 - std::exp (-(double) numBaseSamples / glideSamples))
                                                : 1.0f;

    for (int i = 0; i < numActive; ++i)
    {
        auto& v = voices[(size_t) activeList[(size_t) i]];
        v.pitch += ((float) v.note - v.pitch) * coefficient;
        if (std::abs ((float) v.note - v.pitch) < 1.0e-4f)
            v.pitch = (float) v.note;
    }
}

float VoiceManager::frequencyFor (const Voice& voice) const noexcept
{
    const auto semitones = voice.pitch + pitchBend * settings.pitchBendRange - 69.0f;
    return 440.0f * std::exp2 (semitones / 12.0f);
}

// -----------------------------------------------------------------------------
void VoiceManager::pushHeld (int note) noexcept
{
    removeHeld (note);
    if (numHeld < (int) heldStack.size())
        heldStack[(size_t) numHeld++] = note;
}

void VoiceManager::removeHeld (int note) noexcept
{
    for (int i = 0; i < numHeld; ++i)
        if (heldStack[(size_t) i] == note)
        {
            for (int j = i; j < numHeld - 1; ++j)
                heldStack[(size_t) j] = heldStack[(size_t) j + 1];
            --numHeld;
            return;
        }
}
} // namespace grim
