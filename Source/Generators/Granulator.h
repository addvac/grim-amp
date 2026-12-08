#pragma once

#include "Core/Resources.h"
#include "Generators/GeneratorCommon.h"
#include <array>

namespace grim
{
/**
    Real-time granular engine over a sample.

    Per voice, a scheduler emits grains at `density` grains/s (with jitter).
    Each grain reads the sample from position + spray, at a pitch from the
    note (when key-tracked), the pitch offset and random detune, shaped by a
    Hann, Tukey or Gaussian window, and panned by the stereo spread.
    The play position can scan through the sample while the note is held.

    Fixed pool of grains per voice: no allocation on the audio thread.
*/
class Granulator final : public GeneratorModule,
                         public ResourceUser
{
public:
    enum class Window { hann = 0, tukey, gaussian };
    static constexpr int maxGrainsPerVoice = 48;

    enum ParamIndex
    {
        pPosition = 0,
        pScan,
        pSpray,
        pSize,
        pDensity,
        pPitch,
        pPitchRandom,
        pWindow,
        pSpread,
        pKeyTrack,
        pLevel,
        pXmodSource,
        pXmodType,
        pXmodAmount,
        numParams
    };

    static const ModuleTypeInfo typeInfo;

    Granulator (const juce::String& instanceId, const ModuleTypeInfo& typeInfoToUse);

    std::unique_ptr<Resource> applyResource (const juce::String& key) override;
    juce::StringArray getBuiltInResourceNames() const override;

    void prepare (const EngineSpec& spec) override;
    void startVoice (int voiceIndex, int midiNote, float velocity, bool legato) noexcept override;
    void renderVoice (const VoiceRenderContext& ctx, float* left, float* right) noexcept override;

    /** Window value for x in [0, 1]. */
    static float window (Window shape, float x) noexcept;

    const SampleData* getSample() const noexcept { return sample.get(); }

    /** Newest voice's play position (0..1) for the editor. */
    float getDisplayPosition() const noexcept { return displayPosition.load (std::memory_order_relaxed); }

private:
    struct Grain
    {
        bool active = false;
        double position = 0.0;   // in source samples
        double increment = 1.0;  // source samples per output sample
        int age = 0;
        int length = 1;
        float gainL = 1.0f, gainR = 1.0f;
    };

    struct VoiceState
    {
        std::array<Grain, maxGrainsPerVoice> grains {};
        double playhead = 0.0;   // scan offset (0..1) added to the position parameter
        double untilNextGrain = 0.0;
        FastRandom random;
    };

    ResourceSlot<SampleData> sample;
    std::array<VoiceState, kMaxVoices> voices;
    std::atomic<float> displayPosition { 0.0f };
};
} // namespace grim
