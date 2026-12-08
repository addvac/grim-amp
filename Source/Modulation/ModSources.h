#pragma once

#include <juce_core/juce_core.h>
#include <array>
#include <optional>

namespace grim
{
/**
    Built-in modulation sources. Module sources (LFOs, and later envelopes and
    random generators) are appended after these in every snapshot, so a source
    index is stable within one snapshot and cheap to look up.

    Every source yields [0, 1] except the bipolar ones, which yield [-1, 1].
*/
enum class FixedSource : int
{
    macro1 = 0, macro2, macro3, macro4, macro5, macro6, macro7, macro8,
    modWheel,
    pitchBend,      // bipolar
    aftertouch,     // channel pressure
    velocity,       // per voice
    keyTrack,       // per voice, bipolar: (note - 60) / 60
    ampEnvelope,    // per voice
    noteRandom,     // per voice, new value on each note-on
    count
};

inline constexpr int kNumFixedSources = (int) FixedSource::count;
inline constexpr int kNumMacros = 8;

struct FixedSourceInfo
{
    const char* id;
    const char* name;
    bool perVoice;
    bool bipolar;
};

inline constexpr std::array<FixedSourceInfo, kNumFixedSources> fixedSourceInfo { {
    { "macro:1", "Macro 1", false, false }, { "macro:2", "Macro 2", false, false },
    { "macro:3", "Macro 3", false, false }, { "macro:4", "Macro 4", false, false },
    { "macro:5", "Macro 5", false, false }, { "macro:6", "Macro 6", false, false },
    { "macro:7", "Macro 7", false, false }, { "macro:8", "Macro 8", false, false },
    { "modwheel",   "Mod Wheel",   false, false },
    { "pitchbend",  "Pitch Bend",  false, true  },
    { "aftertouch", "Aftertouch",  false, false },
    { "velocity",   "Velocity",    true,  false },
    { "keytrack",   "Key Track",   true,  true  },
    { "ampenv",     "Amp Envelope", true, false },
    { "random",     "Note Random", true,  false },
} };

namespace ModAddress
{
    /** Route source strings: a fixed id from fixedSourceInfo, or "mod:<moduleId>". */
    inline juce::String forModule (const juce::String& moduleId) { return "mod:" + moduleId; }

    inline std::optional<int> parseFixed (const juce::String& source)
    {
        for (int i = 0; i < kNumFixedSources; ++i)
            if (source == fixedSourceInfo[(size_t) i].id)
                return i;
        return std::nullopt;
    }

    inline juce::String moduleIdFromSource (const juce::String& source)
    {
        return source.startsWith ("mod:") ? source.substring (4) : juce::String();
    }

    /** Route target strings: "<moduleId>/<paramId>". */
    inline juce::String target (const juce::String& moduleId, const juce::String& paramId)
    {
        return moduleId + "/" + paramId;
    }

    inline std::pair<juce::String, juce::String> splitTarget (const juce::String& target)
    {
        return { target.upToFirstOccurrenceOf ("/", false, false),
                 target.fromFirstOccurrenceOf ("/", false, false) };
    }
}
} // namespace grim
