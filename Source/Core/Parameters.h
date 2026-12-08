#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <memory>
#include <span>
#include <vector>

namespace grim
{
// =============================================================================
/**
    Static description of one module parameter. Every module type exposes a
    constexpr table of these; the table index is the parameter's slot.

    Choice parameters use numChoices > 0 and the plain range 0 .. numChoices-1.
*/
struct ParamSpec
{
    const char* id;
    const char* name;
    float minValue;
    float maxValue;
    float defaultValue;
    float skewCentre = 0.0f;   // 0 = linear, otherwise the plain value at the range midpoint
    int numChoices = 0;
    bool modulatable = true;
    const char* unit = "";

    juce::NormalisableRange<float> makeRange() const
    {
        if (numChoices > 0)
            return { 0.0f, (float) (numChoices - 1), 1.0f };

        juce::NormalisableRange<float> range { minValue, maxValue };
        if (skewCentre > minValue && skewCentre < maxValue)
            range.setSkewForCentre (skewCentre);
        return range;
    }
};

// =============================================================================
/**
    Lock-free storage for one module's parameters.

    - Base values are stored *normalised* (0..1). The message thread writes them
      (from ValueTree edits); the audio thread reads them each control block.
    - Display values are the base plus live modulation of the newest voice,
      written by the audio thread and polled by the UI for modulation rings.

    Allocated once on the message thread when the module is created.
*/
class ParamBlock
{
public:
    explicit ParamBlock (std::span<const ParamSpec> specsToUse)
        : specs (specsToUse),
          base (std::make_unique<std::atomic<float>[]> (specsToUse.size())),
          display (std::make_unique<std::atomic<float>[]> (specsToUse.size()))
    {
        ranges.reserve (specs.size());
        for (size_t i = 0; i < specs.size(); ++i)
        {
            ranges.push_back (specs[i].makeRange());
            const auto normalised = ranges.back().convertTo0to1 (specs[i].defaultValue);
            base[i].store (normalised, std::memory_order_relaxed);
            display[i].store (normalised, std::memory_order_relaxed);
        }
    }

    int size() const noexcept                                   { return (int) specs.size(); }
    const ParamSpec& spec (int index) const noexcept            { return specs[(size_t) index]; }
    const juce::NormalisableRange<float>& range (int index) const noexcept { return ranges[(size_t) index]; }

    int indexOf (juce::StringRef paramId) const noexcept
    {
        for (size_t i = 0; i < specs.size(); ++i)
            if (paramId == juce::StringRef (specs[i].id))
                return (int) i;
        return -1;
    }

    // ---- message thread ------------------------------------------------------
    void setPlain (int index, float plainValue) noexcept
    {
        const auto& r = ranges[(size_t) index];
        base[(size_t) index].store (r.convertTo0to1 (r.snapToLegalValue (plainValue)), std::memory_order_relaxed);
    }

    float getBasePlain (int index) const noexcept
    {
        return ranges[(size_t) index].convertFrom0to1 (getBaseNormalised (index));
    }

    float getDisplayNormalised (int index) const noexcept
    {
        return display[(size_t) index].load (std::memory_order_relaxed);
    }

    // ---- audio thread --------------------------------------------------------
    float getBaseNormalised (int index) const noexcept
    {
        return base[(size_t) index].load (std::memory_order_relaxed);
    }

    float toPlain (int index, float normalised) const noexcept
    {
        const auto& r = ranges[(size_t) index];
        const auto plain = r.convertFrom0to1 (juce::jlimit (0.0f, 1.0f, normalised));
        return r.interval > 0.0f ? r.snapToLegalValue (plain) : plain;
    }

    void setDisplayNormalised (int index, float normalised) noexcept
    {
        display[(size_t) index].store (normalised, std::memory_order_relaxed);
    }

private:
    std::span<const ParamSpec> specs;
    std::vector<juce::NormalisableRange<float>> ranges;
    std::unique_ptr<std::atomic<float>[]> base, display;
};
} // namespace grim
