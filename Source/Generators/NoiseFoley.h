#pragma once

#include "Core/Resources.h"
#include "Generators/GeneratorCommon.h"
#include <array>

namespace grim
{
/**
    Noise and foley generator for transients and tearout texture.

    Types: White, Pink, Brown, Metallic (six detuned square oscillators at
    cymbal-like inharmonic ratios, ring-modulated in pairs), Crackle, and
    Sample (one-shot foley playback, optionally key-tracked from C3).
    Tone is a tilt filter; Decay gives each note its own transient envelope
    (0 = sustain for the whole note).
*/
class NoiseFoley final : public GeneratorModule,
                         public ResourceUser
{
public:
    enum class Type { white = 0, pink, brown, metallic, crackle, sample };

    enum ParamIndex
    {
        pType = 0,
        pLevel,
        pPan,
        pTone,
        pDecay,
        pStart,
        pKeyTrack,
        pPitch,
        pWidth,
        pXmodSource,
        pXmodType,
        pXmodAmount,
        numParams
    };

    static const ModuleTypeInfo typeInfo;
    static const juce::StringArray& getTypeNames();

    NoiseFoley (const juce::String& instanceId, const ModuleTypeInfo& typeInfoToUse);

    std::unique_ptr<Resource> applyResource (const juce::String& key) override;
    juce::StringArray getBuiltInResourceNames() const override;

    void prepare (const EngineSpec& spec) override;
    void startVoice (int voiceIndex, int midiNote, float velocity, bool legato) noexcept override;
    void renderVoice (const VoiceRenderContext& ctx, float* left, float* right) noexcept override;

    /** Loaded foley sample (for the editor's display). */
    const SampleData* getSample() const noexcept { return sample.get(); }

private:
    struct Channel
    {
        std::array<float, 7> pink {};   // Paul Kellet's pink filter state
        float brown = 0.0f;
        float tiltLow = 0.0f;
    };

    struct VoiceState
    {
        std::array<Channel, 2> ch {};
        std::array<double, 6> metalPhase {};
        double samplePosition = 0.0;
        float envelope = 1.0f;
        FastRandom random;
    };

    float noiseSample (Type type, VoiceState& v, Channel& c, int channel, float metal) noexcept;

    ResourceSlot<SampleData> sample;
    std::array<VoiceState, kMaxVoices> voices;
};
} // namespace grim
