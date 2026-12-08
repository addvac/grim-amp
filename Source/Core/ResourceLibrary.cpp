#include "Core/ResourceLibrary.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_dsp/juce_dsp.h>
#include <cmath>
#include <complex>

namespace grim::ResourceLibrary
{
namespace
{
    constexpr int N = WavetableData::frameSize;
    constexpr int fftOrder = 11;
    static_assert ((1 << fftOrder) == N);
    constexpr float twoPi = juce::MathConstants<float>::twoPi;

    /** One frame from a harmonic recipe: amplitude(h) for h = 1..maxHarmonic, sine phase.
        Built in the frequency domain (one inverse FFT per frame). */
    template <typename AmplitudeFn>
    std::vector<float> additiveFrame (AmplitudeFn amplitudeOf, int maxHarmonic = N / 2 - 1)
    {
        static juce::dsp::FFT fft (fftOrder);
        std::vector<std::complex<float>> spectrum ((size_t) N), time ((size_t) N);
        for (int h = 1; h <= juce::jmin (maxHarmonic, N / 2 - 1); ++h)
        {
            const auto a = amplitudeOf (h);
            spectrum[(size_t) h] = { 0.0f, -a };
            spectrum[(size_t) (N - h)] = { 0.0f, a };
        }
        fft.perform (spectrum.data(), time.data(), true);

        std::vector<float> frame ((size_t) N);
        for (int n = 0; n < N; ++n)
            frame[(size_t) n] = time[(size_t) n].real();
        return frame;
    }

    std::vector<std::vector<float>> basicFrames()
    {
        // sine -> triangle -> saw -> square, 32 frames, crossfaded spectra
        std::vector<std::vector<float>> frames;
        constexpr int count = 32;
        for (int f = 0; f < count; ++f)
        {
            const auto pos = 3.0f * (float) f / (float) (count - 1);
            frames.push_back (additiveFrame ([pos] (int h)
            {
                const auto sine = h == 1 ? 1.0f : 0.0f;
                const auto tri = (h % 2 == 1) ? ((h / 2) % 2 == 0 ? 1.0f : -1.0f) * 8.0f / (juce::MathConstants<float>::pi * juce::MathConstants<float>::pi * (float) (h * h)) : 0.0f;
                const auto saw = 2.0f / (juce::MathConstants<float>::pi * (float) h);
                const auto sqr = (h % 2 == 1) ? 4.0f / (juce::MathConstants<float>::pi * (float) h) : 0.0f;
                if (pos < 1.0f) return juce::jmap (pos, sine, tri);
                if (pos < 2.0f) return juce::jmap (pos - 1.0f, tri, saw);
                return juce::jmap (pos - 2.0f, saw, sqr);
            }));
        }
        return frames;
    }

    std::vector<std::vector<float>> growlFrames()
    {
        // Saw spectrum through a sweeping double formant: the classic "yoi"/growl table.
        std::vector<std::vector<float>> frames;
        constexpr int count = 64;
        for (int f = 0; f < count; ++f)
        {
            const auto t = (float) f / (float) (count - 1);
            const auto f1 = 2.0f + 14.0f * t;            // formant centres in harmonics
            const auto f2 = 9.0f + 40.0f * t * t;
            frames.push_back (additiveFrame ([=] (int h)
            {
                const auto hf = (float) h;
                const auto peak1 = std::exp (-0.5f * std::pow ((hf - f1) / (1.0f + 0.25f * f1), 2.0f));
                const auto peak2 = 0.6f * std::exp (-0.5f * std::pow ((hf - f2) / (2.0f + 0.2f * f2), 2.0f));
                return (0.25f + peak1 * 3.0f + peak2 * 3.0f) / hf;
            }, 256));
        }
        return frames;
    }

    std::vector<std::vector<float>> pulseFrames()
    {
        // Pulse width sweep 50% -> 2%: hollow to nasal riddim square.
        std::vector<std::vector<float>> frames;
        constexpr int count = 32;
        for (int f = 0; f < count; ++f)
        {
            const auto width = juce::jmap ((float) f / (float) (count - 1), 0.5f, 0.02f);
            frames.push_back (additiveFrame ([width] (int h)
            {
                return 4.0f / (juce::MathConstants<float>::pi * (float) h) * std::sin (juce::MathConstants<float>::pi * (float) h * width);
            }));
        }
        return frames;
    }

    std::vector<std::vector<float>> metalFrames()
    {
        // Harmonics with comb-like holes that walk through the spectrum: metallic, clangy.
        std::vector<std::vector<float>> frames;
        constexpr int count = 32;
        for (int f = 0; f < count; ++f)
        {
            const auto spacing = 2.0f + 10.0f * (float) f / (float) (count - 1);
            frames.push_back (additiveFrame ([spacing] (int h)
            {
                const auto comb = 0.5f + 0.5f * std::cos (twoPi * (float) h / spacing);
                return comb * comb / std::sqrt ((float) h);
            }, 400));
        }
        return frames;
    }

    std::unique_ptr<WavetableData> wavetableFromFile (const juce::File& file)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr || reader->lengthInSamples < 16)
            return nullptr;

        const auto length = (int) std::min<juce::int64> (reader->lengthInSamples, (juce::int64) N * 256);
        juce::AudioBuffer<float> audio ((int) reader->numChannels, length);
        reader->read (&audio, 0, length, 0, true, true);

        std::vector<std::vector<float>> frames;
        if (length < N)
        {
            // Single short cycle: resample to one frame.
            std::vector<float> frame ((size_t) N);
            for (int n = 0; n < N; ++n)
            {
                const auto pos = (float) n * (float) length / (float) N;
                const auto i0 = (int) pos;
                const auto i1 = (i0 + 1) % length;
                const auto frac = pos - (float) i0;
                const auto s0 = audio.getSample (0, i0), s1 = audio.getSample (0, i1);
                frame[(size_t) n] = s0 + (s1 - s0) * frac;
            }
            frames.push_back (std::move (frame));
        }
        else
        {
            for (int start = 0; start + N <= length; start += N)
            {
                std::vector<float> frame ((size_t) N, 0.0f);
                for (int ch = 0; ch < audio.getNumChannels(); ++ch)
                    for (int n = 0; n < N; ++n)
                        frame[(size_t) n] += audio.getSample (ch, start + n) / (float) audio.getNumChannels();
                frames.push_back (std::move (frame));
            }
        }

        return makeWavetable (frames, file.getFullPathName());
    }

    // ---- samples ---------------------------------------------------------------------
    std::unique_ptr<SampleData> makeSample (const juce::String& key, double seconds, int channels)
    {
        auto s = std::make_unique<SampleData>();
        s->key = key;
        s->sampleRate = 48000.0;
        s->audio.setSize (channels, (int) (seconds * s->sampleRate));
        s->audio.clear();
        return s;
    }

    void normalise (juce::AudioBuffer<float>& audio, float target = 0.9f)
    {
        const auto peak = audio.getMagnitude (0, audio.getNumSamples());
        if (peak > 0.0f)
            audio.applyGain (target / peak);
    }

    std::unique_ptr<SampleData> metalFoley (const juce::String& key)
    {
        // Struck metal: inharmonic partials (free-free bar ratios) with individual decays,
        // a few re-strikes, and a scrape of band-passed noise. 3 s stereo.
        auto s = makeSample (key, 3.0, 2);
        juce::Random rng (1337);
        constexpr std::array<float, 8> ratios { 1.0f, 2.756f, 5.404f, 8.933f, 13.34f, 18.64f, 3.17f, 7.11f };
        const auto sr = (float) s->sampleRate;

        for (int strike = 0; strike < 4; ++strike)
        {
            const auto start = (int) (sr * (0.0f + 0.7f * (float) strike));
            const auto fundamental = 180.0f * std::pow (1.19f, (float) strike);
            for (size_t p = 0; p < ratios.size(); ++p)
            {
                const auto freq = fundamental * ratios[p];
                const auto decay = 0.15f + 1.2f / (1.0f + (float) p);
                const auto amp = 0.6f / (1.0f + 0.5f * (float) p);
                const auto pan = rng.nextFloat();
                for (int n = start; n < s->audio.getNumSamples(); ++n)
                {
                    const auto t = (float) (n - start) / sr;
                    const auto v = amp * std::exp (-t / decay) * std::sin (twoPi * freq * t);
                    s->audio.addSample (0, n, v * (1.0f - pan));
                    s->audio.addSample (1, n, v * pan);
                }
            }
        }

        // Scrape: noise through a resonant two-pole sweeping 2k -> 6k.
        float z1 = 0.0f, z2 = 0.0f;
        for (int n = 0; n < s->audio.getNumSamples(); ++n)
        {
            const auto t = (float) n / (float) s->audio.getNumSamples();
            const auto f = 2000.0f + 4000.0f * t;
            const auto r = 0.995f;
            const auto c = 2.0f * r * std::cos (twoPi * f / sr);
            const auto x = (rng.nextFloat() * 2.0f - 1.0f) * 0.05f * (0.5f + 0.5f * std::sin (twoPi * 3.0f * t));
            const auto y = x + c * z1 - r * r * z2;
            z2 = z1;
            z1 = y;
            s->audio.addSample (0, n, y * 0.3f);
            s->audio.addSample (1, n, -y * 0.3f);
        }

        normalise (s->audio);
        return s;
    }

    std::unique_ptr<SampleData> grindLoop (const juce::String& key)
    {
        // Industrial grind: ring-modulated saw stack with gated noise. 2 s stereo.
        auto s = makeSample (key, 2.0, 2);
        juce::Random rng (99);
        const auto sr = (float) s->sampleRate;
        float p1 = 0.0f, p2 = 0.0f, p3 = 0.0f;
        for (int n = 0; n < s->audio.getNumSamples(); ++n)
        {
            const auto t = (float) n / sr;
            p1 += 55.0f / sr;  p1 -= std::floor (p1);
            p2 += 82.7f / sr;  p2 -= std::floor (p2);
            p3 += (310.0f + 200.0f * std::sin (twoPi * 0.5f * t)) / sr;  p3 -= std::floor (p3);
            const auto saw = (2.0f * p1 - 1.0f) + 0.7f * (2.0f * p2 - 1.0f);
            const auto ring = saw * std::sin (twoPi * p3);
            const auto gate = std::fmod (t * 8.0f, 1.0f) < 0.3f ? 1.0f : 0.15f;
            const auto noise = (rng.nextFloat() * 2.0f - 1.0f) * gate * 0.4f;
            s->audio.setSample (0, n, std::tanh (1.5f * (ring + noise)));
            s->audio.setSample (1, n, std::tanh (1.5f * (ring * 0.9f - noise)));
        }
        normalise (s->audio);
        return s;
    }

    std::unique_ptr<SampleData> voxGrowl (const juce::String& key)
    {
        // Formant-swept buzz ("wow-yow"), the granular-friendly vocal texture. 2 s mono.
        auto s = makeSample (key, 2.0, 1);
        const auto sr = (float) s->sampleRate;
        float phase = 0.0f;
        std::array<float, 6> z {};
        for (int n = 0; n < s->audio.getNumSamples(); ++n)
        {
            const auto t = (float) n / sr;
            phase += 98.0f / sr;
            phase -= std::floor (phase);
            const auto source = 2.0f * phase - 1.0f;
            const auto sweep = 0.5f - 0.5f * std::cos (twoPi * t * 0.5f);
            const std::array<float, 3> formants { 300.0f + 500.0f * sweep, 900.0f + 1300.0f * sweep, 2500.0f + 400.0f * sweep };
            auto out = 0.0f;
            for (size_t k = 0; k < 3; ++k)
            {
                const auto r = 0.985f;
                const auto c = 2.0f * r * std::cos (twoPi * formants[k] / sr);
                const auto y = source * (1.0f - r) + c * z[2 * k] - r * r * z[2 * k + 1];
                z[2 * k + 1] = z[2 * k];
                z[2 * k] = y;
                out += y / (1.0f + (float) k);
            }
            s->audio.setSample (0, n, out);
        }
        normalise (s->audio);
        return s;
    }

    std::unique_ptr<SampleData> sampleFromFile (const juce::File& file)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr || reader->lengthInSamples < 2)
            return nullptr;

        auto s = std::make_unique<SampleData>();
        s->key = file.getFullPathName();
        s->sampleRate = reader->sampleRate;
        const auto length = (int) std::min<juce::int64> (reader->lengthInSamples, (juce::int64) (reader->sampleRate * 60.0));
        s->audio.setSize (juce::jlimit (1, 2, (int) reader->numChannels), length);
        reader->read (&s->audio, 0, length, 0, true, true);
        return s;
    }

    // ---- impulse responses (Phase 3 convolver) ------------------------------------------
    std::unique_ptr<SampleData> metalPlateIR (const juce::String& key)
    {
        // Dense inharmonic resonator bank with exponential decay: hit -> metal plate.
        auto s = makeSample (key, 1.5, 2);
        juce::Random rng (7);
        const auto sr = (float) s->sampleRate;
        for (int k = 0; k < 120; ++k)
        {
            const auto freq = 200.0f * std::pow (1.0f + (float) k * 0.031f, 2.2f) + rng.nextFloat() * 40.0f;
            if (freq > 16000.0f) break;
            const auto decay = 0.08f + 0.9f * rng.nextFloat() / (1.0f + freq / 3000.0f);
            const auto amp = 1.0f / std::sqrt (1.0f + (float) k);
            const auto ph = rng.nextFloat() * twoPi;
            const auto ch = k % 2;
            for (int n = 0; n < s->audio.getNumSamples(); ++n)
            {
                const auto t = (float) n / sr;
                s->audio.addSample (ch, n, amp * std::exp (-t / decay) * std::sin (twoPi * freq * t + ph));
            }
        }
        normalise (s->audio, 0.5f);
        return s;
    }

    std::unique_ptr<SampleData> springIR (const juce::String& key)
    {
        // Spring tank: dispersive chirps repeating with decay (allpass-chain-like "boing").
        auto s = makeSample (key, 2.0, 2);
        const auto sr = (float) s->sampleRate;
        for (int echo = 0; echo < 14; ++echo)
        {
            const auto start = 0.035f * (float) echo + 0.003f;
            const auto gain = std::pow (0.72f, (float) echo);
            for (int ch = 0; ch < 2; ++ch)
            {
                const auto offset = start + (ch == 0 ? 0.0f : 0.0045f);
                for (int n = (int) (offset * sr), i = 0; n < s->audio.getNumSamples() && i < (int) (0.03f * sr); ++n, ++i)
                {
                    const auto t = (float) i / sr;
                    const auto f = 4500.0f * std::exp (-t * 90.0f) + 300.0f;   // downward chirp
                    const auto env = std::sin (juce::MathConstants<float>::pi * t / 0.03f);
                    s->audio.addSample (ch, n, gain * env * std::sin (twoPi * f * t * (1.0f + 3.0f * t)));
                }
            }
        }
        normalise (s->audio, 0.5f);
        return s;
    }

    std::unique_ptr<SampleData> industrialIR (const juce::String& key)
    {
        // Big concrete hall: sparse early reflections then decorrelated, darkening noise tail.
        auto s = makeSample (key, 3.5, 2);
        juce::Random rng (2024);
        const auto sr = (float) s->sampleRate;
        for (int r = 0; r < 24; ++r)
        {
            const auto pos = (int) (sr * (0.008f + 0.09f * rng.nextFloat()));
            s->audio.addSample (r % 2, pos, (rng.nextBool() ? 1.0f : -1.0f) * (0.6f - 0.02f * (float) r));
        }
        std::array<float, 2> lp {};
        for (int n = (int) (0.05f * sr); n < s->audio.getNumSamples(); ++n)
        {
            const auto t = (float) n / sr;
            const auto env = std::exp (-t / 0.75f);
            const auto coeff = 0.2f + 0.75f * juce::jmin (1.0f, t / 2.5f);   // darker over time
            for (int ch = 0; ch < 2; ++ch)
            {
                lp[(size_t) ch] += (1.0f - coeff) * ((rng.nextFloat() * 2.0f - 1.0f) - lp[(size_t) ch]);
                s->audio.addSample (ch, n, 0.35f * env * lp[(size_t) ch]);
            }
        }
        normalise (s->audio, 0.5f);
        return s;
    }

    bool isBuiltIn (const juce::String& key) { return key.startsWith ("builtin:"); }
    juce::String builtInName (const juce::String& key) { return key.fromFirstOccurrenceOf ("builtin:", false, false); }
}

// =============================================================================
juce::StringArray getBuiltInWavetables() { return { "Basic Shapes", "Growl", "Riddim Pulse", "Metal Comb" }; }
juce::StringArray getBuiltInSamples()    { return { "Metal Foley", "Industrial Grind", "Vox Growl" }; }
juce::StringArray getBuiltInImpulses()   { return { "Metal Plate", "Spring Tank", "Industrial Hall" }; }

std::unique_ptr<WavetableData> makeWavetable (const std::vector<std::vector<float>>& frames, const juce::String& key)
{
    auto table = std::make_unique<WavetableData>();
    table->key = key;
    table->numFrames = juce::jmax (1, (int) frames.size());
    table->data.assign ((size_t) table->numFrames * WavetableData::numMips * WavetableData::stride, 0.0f);

    juce::dsp::FFT fft (fftOrder);
    std::vector<std::complex<float>> time ((size_t) N), spectrum ((size_t) N), filtered ((size_t) N), out ((size_t) N);

    for (int f = 0; f < (int) frames.size(); ++f)
    {
        for (int n = 0; n < N; ++n)
            time[(size_t) n] = { n < (int) frames[(size_t) f].size() ? frames[(size_t) f][(size_t) n] : 0.0f, 0.0f };

        fft.perform (time.data(), spectrum.data(), false);
        spectrum[0] = {};   // remove DC

        float scale = 0.0f;
        for (int mip = 0; mip < WavetableData::numMips; ++mip)
        {
            const auto maxHarmonic = (N / 2) >> mip;
            for (int k = 0; k < N; ++k)
            {
                const auto h = k <= N / 2 ? k : N - k;
                filtered[(size_t) k] = (h > 0 && h < maxHarmonic) ? spectrum[(size_t) k] : std::complex<float> {};
            }

            fft.perform (filtered.data(), out.data(), true);

            if (mip == 0)
            {
                float peak = 0.0f;
                for (const auto& v : out)
                    peak = juce::jmax (peak, std::abs (v.real()));
                scale = peak > 0.0f ? 1.0f / peak : 0.0f;
            }

            auto* dest = table->data.data() + ((size_t) f * WavetableData::numMips + (size_t) mip) * WavetableData::stride;
            for (int n = 0; n < N; ++n)
                dest[n] = out[(size_t) n].real() * scale;
            dest[N] = dest[0];
        }
    }

    return table;
}

std::unique_ptr<WavetableData> loadWavetable (const juce::String& key)
{
    if (! isBuiltIn (key))
        if (auto fromFile = wavetableFromFile (juce::File (key)))
            return fromFile;

    const auto name = isBuiltIn (key) ? builtInName (key) : juce::String ("Basic Shapes");
    const auto resolvedKey = "builtin:" + name;

    if (name == "Growl")        return makeWavetable (growlFrames(), resolvedKey);
    if (name == "Riddim Pulse") return makeWavetable (pulseFrames(), resolvedKey);
    if (name == "Metal Comb")   return makeWavetable (metalFrames(), resolvedKey);
    return makeWavetable (basicFrames(), "builtin:Basic Shapes");
}

std::unique_ptr<SampleData> loadSample (const juce::String& key)
{
    if (! isBuiltIn (key))
        if (auto fromFile = sampleFromFile (juce::File (key)))
            return fromFile;

    const auto name = isBuiltIn (key) ? builtInName (key) : juce::String ("Metal Foley");
    if (name == "Industrial Grind") return grindLoop ("builtin:Industrial Grind");
    if (name == "Vox Growl")        return voxGrowl ("builtin:Vox Growl");
    return metalFoley ("builtin:Metal Foley");
}

std::unique_ptr<SampleData> loadImpulse (const juce::String& key)
{
    if (! isBuiltIn (key))
        if (auto fromFile = sampleFromFile (juce::File (key)))
            return fromFile;

    const auto name = isBuiltIn (key) ? builtInName (key) : juce::String ("Metal Plate");
    if (name == "Spring Tank")     return springIR ("builtin:Spring Tank");
    if (name == "Industrial Hall") return industrialIR ("builtin:Industrial Hall");
    return metalPlateIR ("builtin:Metal Plate");
}
} // namespace grim::ResourceLibrary
