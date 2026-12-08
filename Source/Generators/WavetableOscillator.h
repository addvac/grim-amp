#pragma once

#include "Core/Resources.h"
#include "Generators/GeneratorCommon.h"
#include <array>

namespace grim
{
/**
    Mip-mapped wavetable oscillator with frame morphing, up to 8 unison voices,
    phase warps (FM, Phase Distortion, Bend, Sync, PWM) and FM/PM/AM input from
    earlier generators.

    The mip level is chosen from the *effective* bandwidth (pitch times the
    harmonic expansion of the active warp), so warps stay clean together with
    the oversampled generator bus.
*/
class WavetableOscillator final : public GeneratorModule,
                                  public ResourceUser
{
public:
    enum class Warp { none = 0, fm, phaseDistortion, bend, sync, pwm };
    static constexpr int maxUnison = 8;

    enum ParamIndex
    {
        pPosition = 0,
        pWarpMode,
        pWarpAmount,
        pLevel,
        pPan,
        pCoarse,
        pFine,
        pUnison,
        pDetune,
        pSpread,
        pPhase,
        pPhaseRandom,
        pXmodSource,
        pXmodType,
        pXmodAmount,
        numParams
    };

    static const ModuleTypeInfo typeInfo;
    static const juce::StringArray& getWarpNames();

    WavetableOscillator (const juce::String& instanceId, const ModuleTypeInfo& typeInfoToUse);

    // ResourceUser
    std::unique_ptr<Resource> applyResource (const juce::String& key) override;
    juce::StringArray getBuiltInResourceNames() const override;

    // GeneratorModule
    void prepare (const EngineSpec& spec) override;
    void startVoice (int voiceIndex, int midiNote, float velocity, bool legato) noexcept override;
    void renderVoice (const VoiceRenderContext& ctx, float* left, float* right) noexcept override;

    /** Maps a phase through a warp. Returns < 0 for "silent" (PWM gap). */
    static float warpPhase (Warp warp, float phase, float amount) noexcept;

    /** How many times more harmonics the warp produces (for mip selection). */
    static float warpBandwidth (Warp warp, float amount) noexcept;

    /** Current table (for the editor's 3D wavetable display). */
    const WavetableData* getTable() const noexcept { return table.get(); }

private:
    ResourceSlot<WavetableData> table;

    struct VoiceState
    {
        std::array<double, maxUnison> phase {};
        float previousPosition = -1.0f;
        float previousLevel = -1.0f;
    };

    std::array<VoiceState, kMaxVoices> voices;
    FastRandom random;
};
} // namespace grim
