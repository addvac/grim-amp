#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <memory>
#include <vector>

namespace grim
{
// =============================================================================
/** Heavy, immutable data (samples, wavetables, impulse responses) that modules
    read on the audio thread. Built on the message thread; freed there too,
    through GraphCompiler's generation-based retirement. */
struct Resource
{
    virtual ~Resource() = default;
    juce::String key;   // "builtin:<name>" or an absolute file path
};

struct SampleData final : Resource
{
    juce::AudioBuffer<float> audio;   // 1 or 2 channels
    double sampleRate = 44100.0;
};

/**
    Band-limited wavetable: frames x mip levels x (frameSize + 1 guard) floats.
    Mip level m holds at most (frameSize / 2) >> m harmonics.
*/
struct WavetableData final : Resource
{
    static constexpr int frameSize = 2048;
    static constexpr int numMips = 11;                  // 1024 .. 1 harmonics
    static constexpr int stride = frameSize + 1;

    int numFrames = 0;
    std::vector<float> data;

    const float* get (int frame, int mip) const noexcept
    {
        return data.data() + ((size_t) frame * numMips + (size_t) mip) * stride;
    }

    /** Mip level whose highest harmonic stays below Nyquist for this pitch. */
    static int mipFor (double frequencyHz, double sampleRate) noexcept
    {
        const auto maxHarmonics = (sampleRate * 0.5) / juce::jmax (1.0, frequencyHz);
        auto level = 0;
        auto harmonics = (double) (frameSize / 2);
        while (harmonics > maxHarmonics && level < numMips - 1)
        {
            harmonics *= 0.5;
            ++level;
        }
        return level;
    }
};

// =============================================================================
/**
    A resource pointer the audio thread can read at any time. The message thread
    swaps in a new one and receives the old one back, which it hands to the
    GraphCompiler so it is freed only after the audio thread has moved on.
*/
template <typename T>
class ResourceSlot
{
public:
    const T* get() const noexcept { return current.load (std::memory_order_acquire); }
    const juce::String& getKey() const noexcept { return key; }

    /** Message thread. Returns the previous resource (may be nullptr). */
    std::unique_ptr<Resource> swap (std::unique_ptr<T> next)
    {
        key = next != nullptr ? next->key : juce::String();
        auto previous = std::move (owned);
        owned = std::move (next);
        current.store (owned.get(), std::memory_order_release);
        return previous;
    }

private:
    std::atomic<const T*> current { nullptr };
    std::unique_ptr<T> owned;
    juce::String key;
};

/** Mixin for modules that load a resource named by the MODULE's `resource` property. */
class ResourceUser
{
public:
    virtual ~ResourceUser() = default;

    /** Message thread. Loads `key` if it differs from the current one.
        Returns the replaced resource for deferred freeing, or nullptr. */
    virtual std::unique_ptr<Resource> applyResource (const juce::String& key) = 0;

    /** Names offered in the editor's resource menu. */
    virtual juce::StringArray getBuiltInResourceNames() const = 0;
};
} // namespace grim
