#include "Modulation/LfoModule.h"
#include <cmath>

namespace grim
{
namespace
{
    struct SyncDivision
    {
        const char* name;
        double beats;   // length of one LFO cycle in quarter notes
    };

    constexpr std::array<SyncDivision, 19> syncDivisions { {
        { "8/1", 32.0 },        { "4/1", 16.0 },        { "2/1", 8.0 },
        { "1/1", 4.0 },         { "1/2D", 3.0 },        { "1/2", 2.0 },
        { "1/2T", 4.0 / 3.0 },  { "1/4D", 1.5 },        { "1/4", 1.0 },
        { "1/4T", 2.0 / 3.0 },  { "1/8D", 0.75 },       { "1/8", 0.5 },
        { "1/8T", 1.0 / 3.0 },  { "1/16D", 0.375 },     { "1/16", 0.25 },
        { "1/16T", 1.0 / 6.0 }, { "1/32", 0.125 },      { "1/32T", 1.0 / 12.0 },
        { "1/64", 0.0625 },
    } };

    constexpr int defaultDivision = 8;   // 1/4

    const std::array<ParamSpec, LfoModule::numParams> lfoParams { {
        { "mode",      "Mode",       0.0f, 3.0f,  1.0f,   0.0f, 4,  false },
        { "rateMode",  "Rate Mode",  0.0f, 1.0f,  1.0f,   0.0f, 2,  false },
        { "rateHz",    "Rate",       0.01f, 40.0f, 2.0f,  2.0f, 0,  false, "Hz" },
        { "division",  "Division",   0.0f, (float) syncDivisions.size() - 1.0f, (float) defaultDivision,
                                                            0.0f, (int) syncDivisions.size(), false },
        { "phase",     "Phase",      0.0f, 1.0f,  0.0f,   0.0f, 0,  false },
        { "loopStart", "Loop Start", 0.0f, 1.0f,  0.5f,   0.0f, 0,  false },
    } };

    std::unique_ptr<Module> createLfo (const juce::String& instanceId, const ModuleTypeInfo& info)
    {
        return std::make_unique<LfoModule> (instanceId, info);
    }
}

const ModuleTypeInfo LfoModule::typeInfo { "lfo", "LFO", ModuleKind::modulator, lfoParams, &createLfo, true };

const juce::StringArray& LfoModule::getSyncDivisionNames()
{
    static const juce::StringArray names = []
    {
        juce::StringArray result;
        for (const auto& d : syncDivisions)
            result.add (d.name);
        return result;
    }();
    return names;
}

double LfoModule::getSyncDivisionBeats (int index) noexcept
{
    return syncDivisions[(size_t) juce::jlimit (0, (int) syncDivisions.size() - 1, index)].beats;
}

LfoModule::LfoModule (const juce::String& instanceId, const ModuleTypeInfo& typeInfoToUse)
    : ModulatorModule (instanceId, typeInfoToUse)
{
    auto points = BreakpointShape::makeDefault();
    setShape (points);
    shapeTables.acquireLatest();
}

void LfoModule::setShape (const std::vector<Breakpoint>& sanitisedPoints) noexcept
{
    BreakpointShape::render (sanitisedPoints, shapeTables.getWriteBuffer());
    shapeTables.publish();
}

void LfoModule::prepare (const EngineSpec& spec)
{
    sampleRate = spec.sampleRate;
    globalPhase = 0.0;
    voicePhase.fill (0.0);
}

float LfoModule::getParamPlain (int index) const noexcept
{
    const auto& p = getParams();
    return p.toPlain (index, p.getBaseNormalised (index));
}

void LfoModule::beginBlock (const TransportInfo& transport) noexcept
{
    shapeTables.acquireLatest();

    sampleRate = transport.sampleRate;
    mode = (Mode) juce::roundToInt (getParamPlain (pMode));
    phaseOffset = getParamPlain (pPhaseOffset);
    loopStart = getParamPlain (pLoopStart);

    const auto synced = juce::roundToInt (getParamPlain (pRateMode)) == (int) RateMode::sync;
    const auto beatsPerCycle = getSyncDivisionBeats (juce::roundToInt (getParamPlain (pSyncDivision)));

    const auto cyclesPerSecond = synced ? (transport.bpm / 60.0) / beatsPerCycle
                                        : (double) getParamPlain (pRateHz);

    increment = cyclesPerSecond / juce::jmax (1.0, sampleRate);

    // Lock the free-running phase to the song position while the host plays.
    if (mode == Mode::free && synced && transport.isPlaying)
    {
        const auto cycles = transport.ppqAtBlockStart / beatsPerCycle + (double) phaseOffset;
        globalPhase = cycles - std::floor (cycles);
    }
}

void LfoModule::startVoice (int voiceIndex) noexcept
{
    voicePhase[(size_t) voiceIndex] = mode == Mode::trigger ? (double) phaseOffset : 0.0;
}

double LfoModule::effectiveLoopPhase (double runningPhase) const noexcept
{
    if (runningPhase < 1.0)
        return runningPhase;

    const auto loopLength = 1.0 - (double) loopStart;
    if (loopLength <= 1.0e-4)
        return 1.0;

    return (double) loopStart + std::fmod (runningPhase - 1.0, loopLength);
}

float LfoModule::readAt (double phase) const noexcept
{
    const auto& table = shapeTables.getReadBuffer();

    if (phase >= 1.0)   // only reachable for one-shot modes: hold the end value
        return table.back();

    return BreakpointShape::lookup (table, phase);
}

float LfoModule::getValue (int voiceIndex) const noexcept
{
    const auto phase = voicePhase[(size_t) voiceIndex];

    switch (mode)
    {
        case Mode::free:     return BreakpointShape::lookup (shapeTables.getReadBuffer(), globalPhase);
        case Mode::trigger:  return BreakpointShape::lookup (shapeTables.getReadBuffer(), phase);
        case Mode::envelope: return readAt (phase);
        case Mode::loop:     return readAt (effectiveLoopPhase (phase));
    }

    return 0.0f;
}

void LfoModule::advance (int numSamples, std::span<const int> activeVoices) noexcept
{
    const auto delta = increment * (double) numSamples;

    globalPhase += delta;
    globalPhase -= std::floor (globalPhase);

    for (const auto v : activeVoices)
    {
        auto& phase = voicePhase[(size_t) v];
        phase += delta;

        if (mode == Mode::trigger)
            phase -= std::floor (phase);
        else if (mode == Mode::envelope)
            phase = juce::jmin (phase, 1.0);
        else if (mode == Mode::loop && phase >= 2.0)
            phase = 1.0 + std::fmod (phase - 1.0, juce::jmax (1.0e-4, 1.0 - (double) loopStart));
    }

    double shown = globalPhase;
    if (mode != Mode::free && ! activeVoices.empty())
    {
        shown = voicePhase[(size_t) activeVoices.back()];
        if (mode == Mode::loop)
            shown = effectiveLoopPhase (shown);
    }

    displayPhase.store ((float) juce::jmin (shown, 1.0), std::memory_order_relaxed);
}
} // namespace grim
