#include "UI/ModuleVisuals.h"
#include "Core/Ids.h"
#include "Core/Resources.h"
#include "Core/StateLayout.h"
#include "Fx/Distortion.h"
#include "Fx/Multiband.h"
#include "Fx/StandardFx.h"
#include "Fx/ZdfSvf.h"
#include "Generators/Granulator.h"
#include "Generators/WavetableOscillator.h"
#include "Modulation/ModSources.h"
#include "UI/PixelFont.h"

namespace grim
{
namespace
{
    constexpr double kResponseRate = 48000.0;
    constexpr int kFftOrder = 13;
    constexpr int kFftSize = 1 << kFftOrder;
    constexpr double kTimeRate = 12000.0;     // probe rate for envelopes over seconds
    constexpr int kCycle = 1024;              // samples per rendered oscillator cycle

    float freqToNorm (float hz) noexcept { return juce::jlimit (0.0f, 1.0f, std::log (juce::jmax (1.0f, hz) / 20.0f) / std::log (1000.0f)); }
    float normToFreq (float n) noexcept  { return 20.0f * std::pow (1000.0f, juce::jlimit (0.0f, 1.0f, n)); }

    float dbToY (float db, float lo, float hi, juce::Rectangle<float> plot) noexcept
    {
        return plot.getBottom() - juce::jlimit (0.0f, 1.0f, (db - lo) / (hi - lo)) * plot.getHeight();
    }

    void strokeGlow (juce::Graphics& g, const juce::Path& path, juce::Colour colour, float width = 1.5f)
    {
        g.setColour (colour.withAlpha (0.22f));
        g.strokePath (path, juce::PathStrokeType (width + 3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (colour);
        g.strokePath (path, juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    juce::Path polyline (const std::vector<float>& ys, juce::Rectangle<float> plot)
    {
        juce::Path p;
        const auto n = (int) ys.size();
        for (int i = 0; i < n; ++i)
        {
            const auto x = plot.getX() + plot.getWidth() * (float) i / (float) juce::jmax (1, n - 1);
            if (i == 0) p.startNewSubPath (x, ys[(size_t) i]);
            else        p.lineTo (x, ys[(size_t) i]);
        }
        return p;
    }

    /** Waveform samples resampled to `width` points of y coordinates. */
    std::vector<float> waveYs (const std::vector<float>& samples, juce::Rectangle<float> plot, float scale)
    {
        const auto width = juce::jmax (2, (int) plot.getWidth());
        std::vector<float> ys ((size_t) width);
        const auto n = (int) samples.size();
        for (int x = 0; x < width; ++x)
        {
            const auto pos = (float) x / (float) (width - 1) * (float) (n - 1);
            const auto i = juce::jlimit (0, n - 2, (int) pos);
            const auto frac = pos - (float) i;
            const auto v = samples[(size_t) i] + (samples[(size_t) i + 1] - samples[(size_t) i]) * frac;
            ys[(size_t) x] = plot.getCentreY() - juce::jlimit (-1.2f, 1.2f, v * scale) * plot.getHeight() * 0.42f;
        }
        return ys;
    }

    float windowShape (int type, float t) noexcept   // t in 0..1
    {
        constexpr auto pi = juce::MathConstants<float>::pi;
        switch (type)
        {
            case 1:   // Tukey, half the grain flat
                if (t < 0.25f) return 0.5f * (1.0f - std::cos (pi * t / 0.25f));
                if (t > 0.75f) return 0.5f * (1.0f - std::cos (pi * (1.0f - t) / 0.25f));
                return 1.0f;
            case 2: { const auto x = (t - 0.5f) / 0.18f; return std::exp (-0.5f * x * x); }   // Gaussian
            default: return 0.5f * (1.0f - std::cos (2.0f * pi * t));                         // Hann
        }
    }
}

// =============================================================================
bool ModuleVisual::supports (const ModuleTypeInfo& info) noexcept
{
    if (info.kind == ModuleKind::generator || info.kind == ModuleKind::effect)
        return true;
    return juce::String (info.typeId) == "multiband";
}

ModuleVisual::ModuleVisual (UiContext& context, juce::ValueTree moduleNode, const ModuleTypeInfo& typeInfo)
    : ctx (context), module (moduleNode), type (typeInfo), typeId (typeInfo.typeId)
{
    for (const auto& spec : type.params)
        paramNodes.push_back (StateLayout::findParam (module, spec.id));

    live.assign (type.params.size(), 0.0f);
    base.assign (type.params.size(), 0.0f);

    auto add = [this] (const char* x, const char* y, float fixedX = 0.5f, float fixedY = 0.5f)
    {
        handles.push_back ({ x != nullptr ? indexOf (x) : -1, y != nullptr ? indexOf (y) : -1, fixedX, fixedY });
    };

    if (typeId == "wavetable")       { view = View::wavetable;  add ("position", "warpAmount"); }
    else if (typeId == "primitive")  { view = View::waveform;   add ("pan", "level"); add (nullptr, "subLevel", 0.95f); }
    else if (typeId == "granular")   { view = View::granular;   add ("position", "spray"); }
    else if (typeId == "noise")      { view = View::noise;      add ("tone", "level"); }
    else if (typeId == "filter")     { view = View::response;   add ("cutoff", "resonance"); }
    else if (typeId == "formant")    { view = View::response;   add ("vowel", "resonance"); }
    else if (typeId == "comb")       { view = View::response;   add ("frequency", "feedback"); }
    else if (typeId == "eq")
    {
        view = View::response;
        add ("lowCut", nullptr, 0.0f, 0.5f);
        add ("lowShelfFreq", "lowShelfGain");
        add ("bell1Freq", "bell1Gain");
        add ("bell2Freq", "bell2Gain");
        add ("highShelfFreq", "highShelfGain");
        add ("highCut", nullptr, 0.0f, 0.5f);
    }
    else if (typeId == "multiband")  { view = View::crossover;  add ("lowMid", nullptr, 0.0f, 0.5f); add ("midHigh", nullptr, 0.0f, 0.5f); }
    else if (typeId == "convolver")  { view = View::convolver;  add ("lowCut", nullptr, 0.0f, 0.5f); add ("highCut", nullptr, 0.0f, 0.5f); add (nullptr, "mix", 0.95f); }
    else if (typeId == "distortion") { view = View::distortion; add ("bias", "drive"); }
    else if (typeId == "compressor") { view = View::compressor; add ("threshold", "ratio"); }
    else if (typeId == "ott")
    {
        view = View::ott;
        add (nullptr, "lowGain", 1.0f / 6.0f);
        add (nullptr, "midGain", 0.5f);
        add (nullptr, "highGain", 5.0f / 6.0f);
        add ("depth", nullptr, 0.5f, 0.04f);
    }
    else if (typeId == "delay")      { view = View::echoes;     add ("mix", "feedback"); }
    else if (typeId == "reverb")     { view = View::echoes;     add ("size", "mix"); }
    else if (typeId == "utility")    { view = View::stereo;     add ("balance", "gain"); add (nullptr, "width", 0.95f); }

    // Drop handles whose parameters this module type does not have.
    handles.erase (std::remove_if (handles.begin(), handles.end(), [] (const Handle& h) { return h.x < 0 && h.y < 0; }), handles.end());

    setRepaintsOnMouseActivity (false);
    pullValues();
    startTimerHz (30);
}

ModuleVisual::~ModuleVisual()
{
    stopTimer();
}

// =============================================================================
int ModuleVisual::indexOf (const char* paramId) const noexcept
{
    for (size_t i = 0; i < type.params.size(); ++i)
        if (juce::String (type.params[i].id) == paramId)
            return (int) i;
    return -1;
}

float ModuleVisual::value (const char* paramId) const noexcept
{
    const auto i = indexOf (paramId);
    return i >= 0 ? live[(size_t) i] : 0.0f;
}

bool ModuleVisual::isFrequency (int param) const noexcept
{
    return param >= 0 && juce::String (type.params[(size_t) param].unit) == "Hz";
}

float ModuleVisual::toNorm (int param, float plain) const noexcept
{
    if (isFrequency (param))
        return freqToNorm (plain);
    return juce::jlimit (0.0f, 1.0f, type.params[(size_t) param].makeRange().convertTo0to1 (plain));
}

float ModuleVisual::fromNorm (int param, float norm) const noexcept
{
    const auto& spec = type.params[(size_t) param];
    if (isFrequency (param))
        return juce::jlimit (spec.minValue, spec.maxValue, normToFreq (norm));
    return spec.makeRange().convertFrom0to1 (juce::jlimit (0.0f, 1.0f, norm));
}

juce::Rectangle<float> ModuleVisual::plotArea() const noexcept
{
    return getLocalBounds().toFloat().reduced (6.0f, 5.0f).withTrimmedTop (9.0f);
}

juce::Point<float> ModuleVisual::handlePosition (const Handle& h, bool useLive) const noexcept
{
    const auto& values = useLive ? live : base;
    const auto plot = plotArea();
    const auto nx = h.x >= 0 ? toNorm (h.x, values[(size_t) h.x]) : h.fixedX;
    const auto ny = h.y >= 0 ? toNorm (h.y, values[(size_t) h.y]) : h.fixedY;
    return { plot.getX() + nx * plot.getWidth(), plot.getBottom() - ny * plot.getHeight() };
}

int ModuleVisual::handleAt (juce::Point<float> p) const noexcept
{
    auto best = -1;
    auto bestDistance = 14.0f;
    for (size_t i = 0; i < handles.size(); ++i)
    {
        const auto d = handlePosition (handles[i], false).getDistanceFrom (p);
        if (d < bestDistance)
        {
            bestDistance = d;
            best = (int) i;
        }
    }
    return best;
}

void ModuleVisual::setParam (int param, float plain)
{
    if (param < 0 || ! paramNodes[(size_t) param].isValid())
        return;
    const auto& spec = type.params[(size_t) param];
    plain = juce::jlimit (spec.minValue, spec.maxValue, plain);
    if (spec.numChoices > 0)
        plain = (float) juce::roundToInt (plain);
    paramNodes[(size_t) param].setProperty (ids::value, plain, &ctx.state.getUndoManager());
}

juce::String ModuleVisual::describe (int param, float plain) const
{
    const auto& spec = type.params[(size_t) param];
    juce::String text (spec.name);
    text << " ";
    if (isFrequency (param))
        text << (plain >= 1000.0f ? juce::String (plain / 1000.0f, 2) + "K" : juce::String (juce::roundToInt (plain)) + "HZ");
    else
        text << juce::String (plain, std::abs (plain) < 10.0f ? 2 : 1) << spec.unit;
    return text;
}

// =============================================================================
bool ModuleVisual::pullValues()
{
    auto changed = false;

    for (size_t i = 0; i < type.params.size(); ++i)
    {
        const auto b = paramNodes[i].isValid() ? (float) paramNodes[i][ids::value] : type.params[i].defaultValue;
        if (std::abs (b - base[i]) > 1.0e-6f) changed = true;
        base[i] = b;
    }

    // Live values: the base, replaced by the audio thread's display value where a route modulates it.
    auto next = base;
    const auto moduleId = module[ids::id].toString();
    const auto routes = ctx.state.getRoot().getChildWithName (ids::MOD_ROUTES);
    juce::Array<int> modulated;
    for (const auto& route : routes)
    {
        if (route.hasProperty (ids::enabled) && ! (bool) route[ids::enabled])
            continue;
        const auto [targetModule, targetParam] = ModAddress::splitTarget (route[ids::target].toString());
        if (targetModule == moduleId)
            modulated.addIfNotAlreadyThere (indexOf (targetParam.toRawUTF8()));
    }

    if (! modulated.isEmpty())
    {
        ctx.compiler.visitModule (moduleId, [&] (Module& m)
        {
            for (auto i : modulated)
                if (i >= 0 && i < m.getParams().size())
                    next[(size_t) i] = m.getParams().range (i).convertFrom0to1 (m.getParams().getDisplayNormalised (i));
        });
    }

    for (size_t i = 0; i < next.size(); ++i)
        if (std::abs (next[i] - live[i]) > 1.0e-4f * juce::jmax (1.0f, std::abs (type.params[i].maxValue - type.params[i].minValue)))
            changed = true;
    live = std::move (next);

    if (type.defaultResource != nullptr)
    {
        auto key = module[ids::resource].toString();
        if (key.isEmpty()) key = type.defaultResource;
        if (key != probeResource) changed = true;
    }

    return changed;
}

void ModuleVisual::timerCallback()
{
    if (pullValues() || dirty)
    {
        dirty = false;
        recompute();
        repaint();
    }
}

void ModuleVisual::resized()
{
    dirty = true;
}

void ModuleVisual::ensureProbe (double sampleRate)
{
    if (probe == nullptr || std::abs (probeRate - sampleRate) > 0.5)
    {
        probe = type.create ("visual-probe", type);
        EngineSpec spec;
        spec.sampleRate = sampleRate;
        spec.maxBlockSize = kControlBlockSize;
        probe->prepare (spec);
        probeRate = sampleRate;
        probeResource.clear();
    }

    if (auto* user = dynamic_cast<ResourceUser*> (probe.get()))
    {
        auto key = module[ids::resource].toString();
        if (key.isEmpty() && type.defaultResource != nullptr) key = type.defaultResource;
        if (key != probeResource)
        {
            user->applyResource (key);   // the probe never reaches the audio thread: drop the old one now
            probeResource = key;
        }
    }
}

void ModuleVisual::recompute()
{
    switch (view)
    {
        case View::waveform:
        case View::wavetable:
        case View::granular:
        case View::noise:     computeGenerator(); break;
        case View::response:
        case View::crossover:
        case View::convolver: computeResponse(); break;
        case View::echoes:    computeEchoes(); break;
        case View::distortion:
        case View::compressor:
        case View::ott:
        case View::stereo:    break;   // drawn straight from the values in paint()
    }
}

// =============================================================================
void ModuleVisual::computeGenerator()
{
    if (view == View::granular)
    {
        ensureProbe (kResponseRate);
        overview.clear();
        sampleSeconds = 0.0f;
        if (auto* gran = dynamic_cast<Granulator*> (probe.get()))
            if (const auto* sample = gran->getSample())
            {
                const auto& audio = sample->audio;
                const auto n = audio.getNumSamples();
                sampleSeconds = (float) (n / sample->sampleRate);
                constexpr int buckets = 512;
                for (int b = 0; b < buckets && n > 0; ++b)
                {
                    const auto start = (int) ((int64_t) b * n / buckets), end = juce::jmax (start + 1, (int) ((int64_t) (b + 1) * n / buckets));
                    const auto range = audio.findMinMax (0, start, juce::jmin (end, n) - start);
                    overview.push_back ({ range.getStart(), range.getEnd() });
                }
            }
        return;
    }

    const auto rate = view == View::noise ? kTimeRate : kResponseRate;
    ensureProbe (rate);
    auto* gen = dynamic_cast<GeneratorModule*> (probe.get());
    if (gen == nullptr)
        return;

    auto params = live;
    auto set = [&] (const char* id, float v) { if (const auto i = indexOf (id); i >= 0) params[(size_t) i] = v; };
    set ("pan", 0.0f); set ("coarse", 0.0f); set ("fine", 0.0f); set ("phase", 0.0f); set ("phaseRandom", 0.0f);
    set ("unison", 0.0f); set ("detune", 0.0f); set ("xmodSource", 0.0f); set ("xmodAmount", 0.0f);

    EngineSpec spec;
    spec.sampleRate = rate;
    spec.maxBlockSize = kControlBlockSize;
    probe->prepare (spec);
    gen->startVoice (0, 60, 1.0f, false);

    VoiceRenderContext vc;
    vc.voiceIndex = 0;
    vc.sampleRate = rate;
    vc.frequencyHz = view == View::noise ? 261.63f : (float) (rate / kCycle);
    vc.velocity = 1.0f;
    vc.params = params.data();

    // Oscillators: render three cycles, keep the last two (level smoothing settles in the first).
    // Noise: half a second, decay included.
    const auto total = view == View::noise ? (int) (kTimeRate * 0.5) : kCycle * 3;
    const auto keep = view == View::noise ? total : kCycle * 2;
    std::vector<float> left ((size_t) total + kControlBlockSize), right ((size_t) total + kControlBlockSize);
    for (int s = 0; s < total; s += kControlBlockSize)
    {
        vc.numSamples = kControlBlockSize;
        gen->renderVoice (vc, left.data() + s, right.data() + s);
    }

    curveA.assign ((size_t) keep, 0.0f);
    for (int i = 0; i < keep; ++i)
        curveA[(size_t) i] = 0.5f * (left[(size_t) (total - keep + i)] + right[(size_t) (total - keep + i)]) * 2.0f;

    frames.clear();
    if (auto* wt = dynamic_cast<WavetableOscillator*> (probe.get()))
        if (const auto* table = wt->getTable(); table != nullptr && table->numFrames > 0)
        {
            const auto shown = juce::jmin (14, table->numFrames);
            for (int f = 0; f < shown; ++f)
            {
                const auto frame = shown == 1 ? 0 : juce::roundToInt ((float) f * (float) (table->numFrames - 1) / (float) (shown - 1));
                const auto* data = table->get (frame, 4);
                std::vector<float> points (128);
                for (int i = 0; i < 128; ++i)
                    points[(size_t) i] = data[i * (WavetableData::frameSize / 128)];
                frames.push_back (std::move (points));
            }
        }
}

std::vector<float> ModuleVisual::responseFromImpulse (const std::vector<float>& impulse, double sampleRate, int width) const
{
    juce::dsp::FFT fft (kFftOrder);
    std::vector<float> data ((size_t) kFftSize * 2, 0.0f);
    std::copy_n (impulse.begin(), juce::jmin ((int) impulse.size(), kFftSize), data.begin());
    fft.performFrequencyOnlyForwardTransform (data.data());

    std::vector<float> db ((size_t) juce::jmax (2, width));
    for (size_t x = 0; x < db.size(); ++x)
    {
        const auto f = normToFreq ((float) x / (float) (db.size() - 1));
        const auto bin = f * (float) kFftSize / (float) sampleRate;
        const auto i = juce::jlimit (0, kFftSize / 2 - 1, (int) bin);
        const auto frac = juce::jlimit (0.0f, 1.0f, bin - (float) i);
        const auto mag = data[(size_t) i] + (data[(size_t) i + 1] - data[(size_t) i]) * frac;
        db[x] = juce::Decibels::gainToDecibels (mag, -120.0f);
    }
    return db;
}

std::vector<float> ModuleVisual::runEffectImpulse (double sampleRate, int length, int channel)
{
    ensureProbe (sampleRate);
    auto* fx = dynamic_cast<EffectModule*> (probe.get());
    std::vector<float> out ((size_t) length, 0.0f);
    if (fx == nullptr)
        return out;

    EngineSpec spec;
    spec.sampleRate = sampleRate;
    spec.maxBlockSize = kControlBlockSize;
    probe->prepare (spec);

    FxRenderContext fc;
    fc.sampleRate = sampleRate;
    fc.params = live.data();
    fc.bpm = 120.0;

    juce::AudioBuffer<float> buffer (2, kControlBlockSize);
    for (int pre = 0; pre < 2; ++pre)   // let parameter smoothing settle on silence
    {
        buffer.clear();
        juce::dsp::AudioBlock<float> block (buffer);
        fx->process (fc, block);
    }

    for (int s = 0; s < length; s += kControlBlockSize)
    {
        buffer.clear();
        if (s == 0)
        {
            buffer.setSample (0, 0, 1.0f);
            buffer.setSample (1, 0, 1.0f);
        }
        juce::dsp::AudioBlock<float> block (buffer);
        fx->process (fc, block);
        const auto n = juce::jmin (kControlBlockSize, length - s);
        std::copy_n (buffer.getReadPointer (channel), n, out.begin() + s);
    }
    return out;
}

void ModuleVisual::computeResponse()
{
    const auto width = juce::jmax (2, (int) plotArea().getWidth());

    if (view == View::crossover)
    {
        ThreeBandCrossover crossover;
        crossover.prepare (kResponseRate);
        crossover.setFrequencies (value ("lowMid"), value ("midHigh"));
        std::vector<float> lo ((size_t) kFftSize), mid ((size_t) kFftSize), hi ((size_t) kFftSize);
        for (int i = 0; i < kFftSize; ++i)
            crossover.process (0, i == 0 ? 1.0f : 0.0f, lo[(size_t) i], mid[(size_t) i], hi[(size_t) i]);
        curveA = responseFromImpulse (lo, kResponseRate, width);
        curveB = responseFromImpulse (mid, kResponseRate, width);
        curveC = responseFromImpulse (hi, kResponseRate, width);
        return;
    }

    if (view == View::convolver)
    {
        ZdfEqBand lowCut, highCut;
        lowCut.setup (ZdfEqBand::Shape::lowCut, value ("lowCut"), kResponseRate, 0.0f, 0.707f);
        highCut.setup (ZdfEqBand::Shape::highCut, value ("highCut"), kResponseRate, 0.0f, 0.707f);
        std::vector<float> ir ((size_t) kFftSize);
        for (int i = 0; i < kFftSize; ++i)
            ir[(size_t) i] = highCut.process (lowCut.process (i == 0 ? 1.0f : 0.0f));
        curveA = responseFromImpulse (ir, kResponseRate, width);
        return;
    }

    curveA = responseFromImpulse (runEffectImpulse (kResponseRate, kFftSize, 0), kResponseRate, width);
}

void ModuleVisual::computeEchoes()
{
    windowSeconds = typeId == "reverb" ? juce::jlimit (1.0f, 8.0f, value ("decay") * 1.3f + value ("predelay") * 0.001f) : 3.0f;
    // Run at the processing rate (delay lines and the FDN are tuned in samples), then keep
    // the per-pixel peaks only, relative to the loudest echo so quiet mixes still show their shape.
    const auto length = (int) (kResponseRate * windowSeconds);
    const auto skipDry = (int) (kResponseRate * 0.002);
    auto reduce = [&] (const std::vector<float>& signal)
    {
        constexpr int buckets = 1024;
        std::vector<float> peaks ((size_t) buckets, 0.0f);
        for (size_t i = (size_t) skipDry; i < signal.size(); ++i)
        {
            auto& p = peaks[i * buckets / signal.size()];
            p = juce::jmax (p, std::abs (signal[i]));
        }
        return peaks;
    };
    curveA = reduce (runEffectImpulse (kResponseRate, length, 0));
    curveB = reduce (runEffectImpulse (kResponseRate, length, 1));
    const auto loudest = juce::jmax (1.0e-6f, *std::max_element (curveA.begin(), curveA.end()), *std::max_element (curveB.begin(), curveB.end()));
    for (auto* c : { &curveA, &curveB })
        for (auto& v : *c)
            v /= loudest;
}

// =============================================================================
void ModuleVisual::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    Skin::drawLcdPanel (g, bounds);
    const auto plot = plotArea();
    const auto green = Skin::green, cyan = Skin::cyan, amber = Skin::amber;
    const auto grid = Skin::lcdGrid.brighter (0.25f);

    auto vLine = [&] (float x, juce::Colour c) { g.setColour (c); g.drawVerticalLine ((int) x, plot.getY(), plot.getBottom()); };
    auto hLine = [&] (float y, juce::Colour c) { g.setColour (c); g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight()); };
    auto freqGrid = [&]
    {
        for (auto f : { 100.0f, 1000.0f, 10000.0f })
            vLine (plot.getX() + freqToNorm (f) * plot.getWidth(), grid);
        PixelFont::drawFitted (g, "100", { plot.getX() + freqToNorm (100.0f) * plot.getWidth() + 2.0f, plot.getBottom() - 8.0f, 30.0f, 7.0f }, juce::Justification::centredLeft, grid.brighter (0.4f), false);
        PixelFont::drawFitted (g, "1K", { plot.getX() + freqToNorm (1000.0f) * plot.getWidth() + 2.0f, plot.getBottom() - 8.0f, 30.0f, 7.0f }, juce::Justification::centredLeft, grid.brighter (0.4f), false);
        PixelFont::drawFitted (g, "10K", { plot.getX() + freqToNorm (10000.0f) * plot.getWidth() + 2.0f, plot.getBottom() - 8.0f, 30.0f, 7.0f }, juce::Justification::centredLeft, grid.brighter (0.4f), false);
    };
    auto responsePath = [&] (const std::vector<float>& db, float lo, float hi)
    {
        std::vector<float> ys (db.size());
        for (size_t i = 0; i < db.size(); ++i)
            ys[i] = dbToY (db[i], lo, hi, plot);
        return polyline (ys, plot);
    };
    auto fillUnder = [&] (juce::Path path, juce::Colour c)
    {
        path.lineTo (plot.getRight(), plot.getBottom());
        path.lineTo (plot.getX(), plot.getBottom());
        path.closeSubPath();
        g.setColour (c.withAlpha (0.13f));
        g.fillPath (path);
    };

    juce::String caption;

    switch (view)
    {
        case View::waveform:
        case View::wavetable:
        {
            hLine (plot.getCentreY(), grid);
            if (view == View::wavetable && ! frames.empty())
            {
                // 3D stack, back to front; the frame nearest the position glows.
                const auto n = (int) frames.size();
                const auto stackArea = plot.withTrimmedLeft (plot.getWidth() * 0.45f);
                const auto current = juce::roundToInt (value ("position") * (float) (n - 1));
                for (int f = n - 1; f >= 0; --f)
                {
                    const auto depth = (float) f / (float) juce::jmax (1, n - 1);
                    const auto area = juce::Rectangle<float> (stackArea.getX() + depth * stackArea.getWidth() * 0.25f,
                                                              stackArea.getY() + (1.0f - depth) * stackArea.getHeight() * 0.35f,
                                                              stackArea.getWidth() * 0.75f, stackArea.getHeight() * 0.65f);
                    std::vector<float> ys (frames[(size_t) f].size());
                    for (size_t i = 0; i < ys.size(); ++i)
                        ys[i] = area.getCentreY() - frames[(size_t) f][i] * area.getHeight() * 0.45f;
                    g.setColour (f == current ? amber : green.withAlpha (0.18f + 0.2f * (1.0f - depth)));
                    g.strokePath (polyline (ys, area), juce::PathStrokeType (f == current ? 1.4f : 0.8f));
                }
                const auto front = plot.withWidth (plot.getWidth() * 0.5f);
                strokeGlow (g, polyline (waveYs (curveA, front, 1.0f), front), green);
                caption = "FRAME " + juce::String (current + 1) + "/" + juce::String (n) + "  " + probeResource.fromFirstOccurrenceOf ("builtin:", false, false);
            }
            else if (! curveA.empty())
            {
                strokeGlow (g, polyline (waveYs (curveA, plot, 1.0f), plot), green);
            }
            break;
        }

        case View::noise:
        {
            hLine (plot.getCentreY(), grid);
            if (! curveA.empty())
            {
                const auto width = (int) plot.getWidth();
                g.setColour (green.withAlpha (0.85f));
                for (int x = 0; x < width; ++x)
                {
                    const auto s0 = (size_t) x * curveA.size() / (size_t) width, s1 = juce::jmax (s0 + 1, (size_t) (x + 1) * curveA.size() / (size_t) width);
                    auto lo = 0.0f, hi = 0.0f;
                    for (auto s = s0; s < s1 && s < curveA.size(); ++s) { lo = juce::jmin (lo, curveA[s]); hi = juce::jmax (hi, curveA[s]); }
                    g.drawVerticalLine ((int) plot.getX() + x, plot.getCentreY() - juce::jmin (1.0f, hi) * plot.getHeight() * 0.45f,
                                        plot.getCentreY() - juce::jmax (-1.0f, lo) * plot.getHeight() * 0.45f + 1.0f);
                }
            }
            caption = "0.5 S";
            break;
        }

        case View::granular:
        {
            hLine (plot.getCentreY(), grid);
            const auto n = (int) overview.size();
            g.setColour (green.withAlpha (0.55f));
            for (int i = 0; i < n; ++i)
            {
                const auto x = plot.getX() + plot.getWidth() * (float) i / (float) juce::jmax (1, n);
                g.fillRect (x, plot.getCentreY() - overview[(size_t) i].second * plot.getHeight() * 0.45f,
                            juce::jmax (1.0f, plot.getWidth() / (float) juce::jmax (1, n)),
                            juce::jmax (1.0f, (overview[(size_t) i].second - overview[(size_t) i].first) * plot.getHeight() * 0.45f));
            }
            const auto pos = value ("position"), spray = value ("spray");
            const auto px = plot.getX() + pos * plot.getWidth();
            g.setColour (cyan.withAlpha (0.14f));
            g.fillRect (juce::Rectangle<float> (px - spray * 0.5f * plot.getWidth(), plot.getY(), spray * plot.getWidth(), plot.getHeight()).getIntersection (plot));
            if (sampleSeconds > 0.0f)
            {
                const auto grainWidth = juce::jlimit (4.0f, plot.getWidth(), value ("size") * 0.001f / sampleSeconds * plot.getWidth());
                const auto windowType = juce::roundToInt (value ("window"));
                juce::Path w;
                for (int i = 0; i <= 40; ++i)
                {
                    const auto t = (float) i / 40.0f;
                    const auto pt = juce::Point<float> (px - grainWidth * 0.5f + t * grainWidth, plot.getBottom() - windowShape (windowType, t) * plot.getHeight() * 0.9f);
                    if (i == 0) w.startNewSubPath (pt); else w.lineTo (pt);
                }
                strokeGlow (g, w, amber, 1.2f);
                caption = juce::String (sampleSeconds, 2) + " S";
            }
            vLine (px, amber);
            break;
        }

        case View::response:
        {
            const auto isEq = typeId == "eq";
            const auto lo = isEq ? -18.0f : -36.0f, hi = isEq ? 18.0f : 24.0f;
            freqGrid();
            hLine (dbToY (0.0f, lo, hi, plot), amber.withAlpha (0.35f));
            if (! curveA.empty())
            {
                const auto path = responsePath (curveA, lo, hi);
                fillUnder (path, green);
                strokeGlow (g, path, green);
            }
            caption = isEq ? "+-18 DB" : "-36..+24 DB";
            break;
        }

        case View::crossover:
        {
            freqGrid();
            hLine (dbToY (0.0f, -36.0f, 6.0f, plot), amber.withAlpha (0.35f));
            const std::array<juce::Colour, 3> colours { green, amber, cyan };
            const std::array<const std::vector<float>*, 3> curves { &curveA, &curveB, &curveC };
            for (size_t b = 0; b < 3; ++b)
                if (! curves[b]->empty())
                    strokeGlow (g, responsePath (*curves[b], -36.0f, 6.0f), colours[b], 1.2f);
            caption = "LOW  MID  HIGH";
            break;
        }

        case View::convolver:
        {
            freqGrid();
            // Pre-delay and a sketch of the tail along the bottom, the filtered band above.
            const auto pre = juce::jlimit (0.0f, 1.0f, value ("predelay") / 250.0f);
            g.setColour (cyan.withAlpha (0.25f));
            for (int x = 0; x < (int) plot.getWidth(); x += 3)
            {
                const auto t = (float) x / plot.getWidth();
                if (t < pre * 0.4f) continue;
                const auto env = std::exp (-5.0f * (t - pre * 0.4f)) * value ("mix");
                g.fillRect (plot.getX() + (float) x, plot.getBottom() - env * plot.getHeight() * 0.5f, 2.0f, env * plot.getHeight() * 0.5f);
            }
            if (! curveA.empty())
            {
                const auto path = responsePath (curveA, -36.0f, 6.0f);
                fillUnder (path, green);
                strokeGlow (g, path, green);
            }
            caption = probeResource.isNotEmpty() ? probeResource.fromFirstOccurrenceOf ("builtin:", false, false) : juce::String (module[ids::resource].toString()).fromFirstOccurrenceOf ("builtin:", false, false);
            break;
        }

        case View::distortion:
        {
            vLine (plot.getCentreX(), grid);
            hLine (plot.getCentreY(), grid);
            const auto mode = (DistortionFx::Mode) juce::jlimit (0, 4, juce::roundToInt (value ("mode")));
            const auto drive = juce::Decibels::decibelsToGain (value ("drive"));
            const auto bias = value ("bias");
            const auto output = juce::Decibels::decibelsToGain (value ("output"));
            const auto mix = value ("mix");
            const auto levels = std::pow (2.0f, juce::jmax (1.0f, value ("bits")) - 1.0f);
            auto transfer = [&] (float x)
            {
                auto y = DistortionFx::shape (mode, x * drive, bias);
                if (mode == DistortionFx::Mode::crush)
                    y = std::round (juce::jlimit (-1.0f, 1.0f, y) * levels) / levels;
                return x + (y * output - x) * mix;
            };

            // A sine through the curve, behind it.
            const auto width = (int) plot.getWidth();
            std::vector<float> sine ((size_t) width);
            for (int x = 0; x < width; ++x)
                sine[(size_t) x] = plot.getCentreY() - juce::jlimit (-1.2f, 1.2f, transfer (std::sin (juce::MathConstants<float>::twoPi * (float) x / (float) width))) * plot.getHeight() * 0.4f;
            g.setColour (cyan.withAlpha (0.45f));
            g.strokePath (polyline (sine, plot), juce::PathStrokeType (1.0f));

            std::vector<float> ys ((size_t) width);
            for (int x = 0; x < width; ++x)
                ys[(size_t) x] = plot.getCentreY() - juce::jlimit (-1.2f, 1.2f, transfer (-1.0f + 2.0f * (float) x / (float) (width - 1))) * plot.getHeight() * 0.4f;
            strokeGlow (g, polyline (ys, plot), green);
            caption = "IN > OUT";
            break;
        }

        case View::compressor:
        {
            const auto threshold = value ("threshold"), ratio = value ("ratio"), knee = value ("knee"), makeup = value ("makeup"), mix = value ("mix");
            const auto width = (int) plot.getWidth();
            std::vector<float> ys ((size_t) width), diag ((size_t) width);
            for (int x = 0; x < width; ++x)
            {
                const auto in = -60.0f + 60.0f * (float) x / (float) (width - 1);
                const auto wet = in + CompressorFx::gainComputer (in, threshold, ratio, knee) + makeup;
                const auto out = juce::Decibels::gainToDecibels (juce::Decibels::decibelsToGain (in) * (1.0f - mix) + juce::Decibels::decibelsToGain (wet) * mix, -100.0f);
                ys[(size_t) x] = dbToY (out, -60.0f, 12.0f, plot);
                diag[(size_t) x] = dbToY (in, -60.0f, 12.0f, plot);
            }
            g.setColour (grid);
            g.strokePath (polyline (diag, plot), juce::PathStrokeType (1.0f));
            vLine (plot.getX() + (threshold + 60.0f) / 60.0f * plot.getWidth(), amber.withAlpha (0.4f));
            strokeGlow (g, polyline (ys, plot), green);
            caption = "IN DB > OUT DB";
            break;
        }

        case View::ott:
        {
            constexpr std::array<float, 3> downThreshold { -33.8f, -30.2f, -35.5f };
            constexpr std::array<float, 3> upThreshold { -40.8f, -41.8f, -40.8f };
            constexpr float downRatio = 66.7f, upRatio = 4.17f, maxUpwardDb = 36.0f;
            const auto depth = value ("depth"), upward = value ("upward"), downward = value ("downward"), output = value ("output");
            const std::array<float, 3> bandGain { value ("lowGain"), value ("midGain"), value ("highGain") };
            const std::array<const char*, 3> names { "LOW", "MID", "HIGH" };
            const std::array<juce::Colour, 3> colours { green, amber, cyan };

            for (size_t b = 0; b < 3; ++b)
            {
                const auto column = juce::Rectangle<float> (plot.getX() + plot.getWidth() * (float) b / 3.0f, plot.getY(), plot.getWidth() / 3.0f, plot.getHeight()).reduced (4.0f, 0.0f);
                if (b > 0) vLine (column.getX() - 4.0f, grid);
                const auto width = juce::jmax (2, (int) column.getWidth());
                std::vector<float> ys ((size_t) width), diag ((size_t) width);
                for (int x = 0; x < width; ++x)
                {
                    const auto e = -60.0f + 60.0f * (float) x / (float) (width - 1);
                    float gainDb = 0.0f;
                    if (e > downThreshold[b])
                        gainDb -= (e - downThreshold[b]) * (1.0f - 1.0f / downRatio) * downward;
                    else if (e < upThreshold[b])
                        gainDb += juce::jmin (maxUpwardDb, (upThreshold[b] - e) * (1.0f - 1.0f / upRatio)) * upward;
                    ys[(size_t) x] = dbToY (e + gainDb * depth + bandGain[b] + output, -60.0f, 24.0f, column);
                    diag[(size_t) x] = dbToY (e, -60.0f, 24.0f, column);
                }
                g.setColour (grid);
                g.strokePath (polyline (diag, column), juce::PathStrokeType (1.0f));
                strokeGlow (g, polyline (ys, column), colours[b], 1.3f);
                PixelFont::drawFitted (g, names[b], column.withHeight (8.0f).translated (0.0f, 2.0f), juce::Justification::centredRight, colours[b].withAlpha (0.7f), false);
            }
            break;
        }

        case View::echoes:
        {
            hLine (plot.getCentreY(), grid);
            const auto width = (int) plot.getWidth();
            auto drawChannel = [&] (const std::vector<float>& data, bool up, juce::Colour c)
            {
                if (data.empty()) return;
                g.setColour (c);
                for (int x = 0; x < width; ++x)
                {
                    const auto s0 = (size_t) x * data.size() / (size_t) width, s1 = juce::jmax (s0 + 1, (size_t) (x + 1) * data.size() / (size_t) width);
                    auto peak = 0.0f;
                    for (auto s = s0; s < s1 && s < data.size(); ++s) peak = juce::jmax (peak, std::abs (data[s]));
                    const auto h = juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (peak, -100.0f) + 60.0f) / 60.0f) * plot.getHeight() * 0.48f;
                    if (h > 0.5f)
                        g.fillRect (plot.getX() + (float) x, up ? plot.getCentreY() - h : plot.getCentreY(), 1.5f, h);
                }
            };
            drawChannel (curveA, true, green.withAlpha (0.85f));
            drawChannel (curveB, false, cyan.withAlpha (0.85f));
            for (int s = 1; s < (int) windowSeconds; ++s)
                vLine (plot.getX() + plot.getWidth() * (float) s / windowSeconds, grid);
            caption = "WET  L / R  " + juce::String (windowSeconds, 1) + " S  (60 DB)";
            break;
        }

        case View::stereo:
        {
            vLine (plot.getCentreX(), grid);
            const auto gain = juce::Decibels::decibelsToGain (value ("gain"));
            const auto balance = value ("balance"), width = value ("width");
            const auto left = gain * (balance > 0.0f ? 1.0f - balance : 1.0f);
            const auto right = gain * (balance < 0.0f ? 1.0f + balance : 1.0f);
            const auto barH = [&] (float lin) { return juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (lin, -100.0f) + 48.0f) / 60.0f) * plot.getHeight(); };
            g.setColour (green.withAlpha (0.8f));
            g.fillRect (plot.getX(), plot.getBottom() - barH (left), 8.0f, barH (left));
            g.fillRect (plot.getRight() - 30.0f, plot.getBottom() - barH (right), 8.0f, barH (right));
            const auto cx = plot.getCentreX() + balance * plot.getWidth() * 0.25f;
            const auto rx = juce::jmax (1.0f, width * 0.5f * plot.getHeight() * 0.9f), ry = plot.getHeight() * 0.45f;
            g.setColour (cyan.withAlpha (0.18f));
            g.fillEllipse (cx - rx, plot.getCentreY() - ry, rx * 2.0f, ry * 2.0f);
            g.setColour (cyan);
            g.drawEllipse (cx - rx, plot.getCentreY() - ry, rx * 2.0f, ry * 2.0f, 1.2f);
            caption = width < 0.01f ? "MONO" : "WIDTH " + juce::String (juce::roundToInt (width * 100.0f)) + "%";
            break;
        }
    }

    // Handles: square at the knob value, cyan dot where modulation has it right now.
    for (size_t i = 0; i < handles.size(); ++i)
    {
        const auto p = handlePosition (handles[i], false);
        const auto l = handlePosition (handles[i], true);
        if (p.getDistanceFrom (l) > 1.5f)
        {
            g.setColour (cyan.withAlpha (0.6f));
            g.drawLine ({ p, l }, 1.0f);
            g.setColour (cyan);
            g.fillEllipse (l.x - 2.5f, l.y - 2.5f, 5.0f, 5.0f);
        }
        const auto hot = (int) i == activeHandle || (int) i == hoverHandle;
        const auto box = juce::Rectangle<float> (7.0f, 7.0f).withCentre (p);
        g.setColour (hot ? amber : juce::Colours::black);
        g.fillRect (box);
        g.setColour (hot ? juce::Colours::white : green);
        g.drawRect (box, 1.0f);
    }

    // Top line: what the hovered handle edits, otherwise a short caption.
    const auto shown = activeHandle >= 0 ? activeHandle : hoverHandle;
    if (shown >= 0)
    {
        const auto& h = handles[(size_t) shown];
        juce::StringArray parts;
        if (h.x >= 0) parts.add (describe (h.x, base[(size_t) h.x]));
        if (h.y >= 0) parts.add (describe (h.y, base[(size_t) h.y]));
        caption = parts.joinIntoString ("  ");
    }
    if (caption.isNotEmpty())
        PixelFont::drawFitted (g, caption, bounds.reduced (6.0f, 3.0f).withHeight (8.0f), juce::Justification::centredLeft, amber, false);
}

// =============================================================================
void ModuleVisual::mouseMove (const juce::MouseEvent& e)
{
    const auto h = handleAt (e.position);
    if (h != hoverHandle)
    {
        hoverHandle = h;
        setMouseCursor (h >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void ModuleVisual::mouseExit (const juce::MouseEvent&)
{
    hoverHandle = -1;
    repaint();
}

void ModuleVisual::mouseDown (const juce::MouseEvent& e)
{
    activeHandle = handleAt (e.position);
    if (activeHandle < 0 && handles.size() == 1)
        activeHandle = 0;   // a single handle follows a click anywhere
    if (activeHandle < 0)
        return;

    ctx.state.getUndoManager().beginNewTransaction ("Edit " + juce::String (type.displayName));
    const auto& h = handles[(size_t) activeHandle];
    dragStart = e.position;
    dragStartX = h.x >= 0 ? toNorm (h.x, base[(size_t) h.x]) : 0.0f;
    dragStartY = h.y >= 0 ? toNorm (h.y, base[(size_t) h.y]) : 0.0f;
    if (handles.size() == 1 && handleAt (e.position) < 0)
        mouseDrag (e);   // jump to the click
    repaint();
}

void ModuleVisual::mouseDrag (const juce::MouseEvent& e)
{
    if (activeHandle < 0)
        return;

    const auto plot = plotArea();
    const auto& h = handles[(size_t) activeHandle];
    float nx, ny;
    if (e.mods.isShiftDown())
    {
        nx = dragStartX + (e.position.x - dragStart.x) / plot.getWidth() * 0.2f;
        ny = dragStartY - (e.position.y - dragStart.y) / plot.getHeight() * 0.2f;
    }
    else
    {
        nx = (e.position.x - plot.getX()) / plot.getWidth();
        ny = (plot.getBottom() - e.position.y) / plot.getHeight();
    }

    if (h.x >= 0) setParam (h.x, fromNorm (h.x, nx));
    if (h.y >= 0) setParam (h.y, fromNorm (h.y, ny));
    pullValues();
    recompute();
    repaint();
}

void ModuleVisual::mouseUp (const juce::MouseEvent&)
{
    activeHandle = -1;
    repaint();
}

void ModuleVisual::mouseDoubleClick (const juce::MouseEvent& e)
{
    const auto i = handleAt (e.position);
    if (i < 0)
        return;
    ctx.state.getUndoManager().beginNewTransaction ("Reset " + juce::String (type.displayName));
    const auto& h = handles[(size_t) i];
    if (h.x >= 0) setParam (h.x, type.params[(size_t) h.x].defaultValue);
    if (h.y >= 0) setParam (h.y, type.params[(size_t) h.y].defaultValue);
}
} // namespace grim
