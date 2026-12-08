#pragma once

#include "Generators/GeneratorCommon.h"
#include <array>

namespace grim
{
/**
    Virtual-analog primitive oscillator: band-limited (PolyBLEP) sine, saw,
    square and triangle, with a sub-oscillator one or two octaves down and
    FM / PM / AM input from any earlier generator.
*/
class PrimitiveOscillator final : public GeneratorModule
{
public:
    enum class Wave { sine = 0, saw, square, triangle };

    enum ParamIndex
    {
        pWave = 0,
        pLevel,
        pPan,
        pCoarse,
        pFine,
        pStartPhase,
        pSubLevel,
        pSubOctave,
        pSubWave,
        pXmodSource,
        pXmodType,
        pXmodAmount,
        numParams
    };

    static const ModuleTypeInfo typeInfo;

    PrimitiveOscillator (const juce::String& instanceId, const ModuleTypeInfo& typeInfoToUse);

    void prepare (const EngineSpec& spec) override;
    void startVoice (int voiceIndex, int midiNote, float velocity, bool legato) noexcept override;
    void renderVoice (const VoiceRenderContext& ctx, float* left, float* right) noexcept override;

    /** PolyBLEP residual for a discontinuity at phase 0; t in [0,1), dt = increment. */
    static float polyBlep (float t, float dt) noexcept;

    /** One band-limited sample of `wave` at phase t. */
    static float waveSample (Wave wave, float t, float dt) noexcept;

private:
    std::array<double, kMaxVoices> phase {};
    std::array<double, kMaxVoices> subPhase {};
    std::array<float, kMaxVoices> previousLevel {};
    std::array<float, kMaxVoices> previousSub {};
};
} // namespace grim
