// Headless engine tests for GRIM//AMP Phase 1.
// Run: ./GrimAmpTests   (exit code 0 = all passed)

#include "PluginProcessor.h"
#include "Core/Ids.h"
#include "Core/LockFree.h"
#include "Core/StateLayout.h"
#include "Modulation/BreakpointShape.h"
#include "Modulation/LfoModule.h"
#include <juce_events/juce_events.h>
#include <atomic>
#include <cstdlib>
#include <new>
#include <thread>

// =============================================================================
//  Allocation tracker: counts heap allocations made on a thread while it has
//  `trackAllocations` set. processBlock must make zero.
// =============================================================================
namespace
{
    thread_local bool trackAllocations = false;
    std::atomic<int> trackedAllocations { 0 };

    void* allocate (std::size_t size)
    {
        if (trackAllocations)
            trackedAllocations.fetch_add (1, std::memory_order_relaxed);

        if (auto* ptr = std::malloc (size == 0 ? 1 : size))
            return ptr;

        throw std::bad_alloc();
    }

    struct AllocationGuard
    {
        AllocationGuard()  { trackAllocations = true; }
        ~AllocationGuard() { trackAllocations = false; }
    };
}

void* operator new (std::size_t size)                 { return allocate (size); }
void* operator new[] (std::size_t size)               { return allocate (size); }
void operator delete (void* ptr) noexcept             { std::free (ptr); }
void operator delete[] (void* ptr) noexcept           { std::free (ptr); }
void operator delete (void* ptr, std::size_t) noexcept   { std::free (ptr); }
void operator delete[] (void* ptr, std::size_t) noexcept { std::free (ptr); }

using namespace grim;

namespace
{
    constexpr double testRate = 48000.0;
    constexpr int testBlock = 256;

    struct RenderStats
    {
        float peak = 0.0f;
        double rms = 0.0;
        bool finite = true;
    };

    RenderStats render (GrimAmpProcessor& proc, int numBlocks, juce::MidiBuffer firstBlockMidi = {})
    {
        juce::AudioBuffer<float> buffer (2, testBlock);
        RenderStats stats;
        double sum = 0.0;
        long count = 0;

        for (int b = 0; b < numBlocks; ++b)
        {
            juce::MidiBuffer midi;
            if (b == 0)
                midi = firstBlockMidi;

            {
                AllocationGuard guard;
                proc.processBlock (buffer, midi);
            }

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < testBlock; ++i)
                {
                    const auto s = buffer.getSample (ch, i);
                    stats.finite = stats.finite && std::isfinite (s);
                    stats.peak = juce::jmax (stats.peak, std::abs (s));
                    sum += (double) s * s;
                    ++count;
                }
        }

        stats.rms = std::sqrt (sum / (double) juce::jmax (1L, count));
        return stats;
    }

    juce::MidiBuffer noteOn (int note = 48, float velocity = 1.0f)
    {
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, note, velocity), 0);
        return midi;
    }

    juce::MidiBuffer noteOff (int note = 48)
    {
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOff (1, note), 0);
        return midi;
    }

    juce::String firstModuleId (GrimAmpProcessor& proc, const juce::Identifier& section)
    {
        return proc.getStateController().getRoot().getChildWithName (section).getChild (0)[ids::id].toString();
    }

    void setHostParam (GrimAmpProcessor& proc, const juce::String& id, float plainValue)
    {
        auto* param = proc.getHostParameters().getParameter (id);
        param->setValueNotifyingHost (param->convertTo0to1 (plainValue));
    }
}

// =============================================================================
class LockFreeTests final : public juce::UnitTest
{
public:
    LockFreeTests() : juce::UnitTest ("Lock-free primitives", "GRIM") {}

    void runTest() override
    {
        beginTest ("TripleBuffer hands over the newest complete value");
        {
            TripleBuffer<std::array<int, 4>> tb;
            expect (! tb.acquireLatest());

            for (int v = 1; v <= 3; ++v)
            {
                tb.getWriteBuffer().fill (v);
                tb.publish();
            }

            expect (tb.acquireLatest());
            expectEquals (tb.getReadBuffer()[0], 3);
            expect (! tb.acquireLatest());
        }

        beginTest ("TripleBuffer under concurrent writer never tears");
        {
            TripleBuffer<std::array<int, 64>> tb;
            std::atomic<bool> done { false };
            std::thread writer ([&]
            {
                for (int v = 0; v < 200000; ++v)
                {
                    tb.getWriteBuffer().fill (v);
                    tb.publish();
                }
                done = true;
            });

            bool consistent = true;
            while (! done.load())
                if (tb.acquireLatest())
                {
                    const auto& b = tb.getReadBuffer();
                    for (auto x : b)
                        consistent = consistent && x == b[0];
                }

            writer.join();
            expect (consistent);
        }

        beginTest ("SpscRing wraps and drops when full");
        {
            SpscRing<float> ring (8);
            const float in[10] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9 };
            expectEquals (ring.push (in, 10), 7);   // AbstractFifo keeps one slot free
            float out[10] {};
            expectEquals (ring.pop (out, 3), 3);
            expectEquals (out[2], 2.0f);
            expectEquals (ring.push (in, 3), 3);
            expectEquals (ring.pop (out, 10), 7);
            expectEquals (out[0], 3.0f);
            expectEquals (out[6], 2.0f);
        }
    }
};

// =============================================================================
class ShapeTests final : public juce::UnitTest
{
public:
    ShapeTests() : juce::UnitTest ("Breakpoint shapes", "GRIM") {}

    void runTest() override
    {
        beginTest ("bend is monotonic and hits its endpoints");
        for (auto c : { -1.0f, -0.4f, 0.0f, 0.3f, 1.0f })
        {
            expectWithinAbsoluteError (BreakpointShape::bend (0.0f, c), 0.0f, 1.0e-6f);
            expectWithinAbsoluteError (BreakpointShape::bend (1.0f, c), 1.0f, 1.0e-6f);
            auto previous = -1.0f;
            for (int i = 0; i <= 100; ++i)
            {
                const auto v = BreakpointShape::bend ((float) i / 100.0f, c);
                expect (v >= previous);
                previous = v;
            }
        }

        beginTest ("sanitise closes, clamps and sorts");
        {
            std::vector<Breakpoint> points { { 0.7f, 2.0f, 0.0f }, { 0.2f, 0.5f, 0.0f } };
            BreakpointShape::sanitise (points);
            expectEquals ((int) points.size(), 4);
            expectEquals (points.front().x, 0.0f);
            expectEquals (points.back().x, 1.0f);
            expectEquals (points[2].y, 1.0f);
        }

        beginTest ("rendered table matches exact evaluation, including vertical steps");
        {
            std::vector<Breakpoint> points { { 0.0f, 0.0f, 0.5f }, { 0.5f, 1.0f, 0.0f },
                                             { 0.5f, 0.2f, -0.7f }, { 1.0f, 0.8f, 0.0f } };
            BreakpointShape::sanitise (points);
            BreakpointShape::Table table;
            BreakpointShape::render (points, table);

            float maxError = 0.0f;
            for (int i = 0; i < BreakpointShape::tableSize; ++i)
            {
                const auto x = ((float) i + 0.5f) / (float) BreakpointShape::tableSize;
                if (std::abs (x - 0.5f) < 0.002f)
                    continue;   // interpolation across the step itself is expected to differ
                maxError = juce::jmax (maxError, std::abs (BreakpointShape::lookup (table, x)
                                                           - BreakpointShape::evaluate (points, x)));
            }
            expectLessThan (maxError, 0.01f);
            expectWithinAbsoluteError (BreakpointShape::evaluate (points, 0.5f), 0.2f, 1.0e-6f);
        }

        beginTest ("grid snapping");
        expectWithinAbsoluteError (BreakpointShape::snap (0.26f, 4), 0.25f, 1.0e-6f);
        expectWithinAbsoluteError (BreakpointShape::snap (0.26f, 0), 0.26f, 1.0e-6f);

        beginTest ("ValueTree round trip");
        {
            std::vector<Breakpoint> points { { 0.0f, 0.1f, 0.2f }, { 0.4f, 0.9f, -0.3f }, { 1.0f, 0.0f, 0.0f } };
            juce::ValueTree shape { ids::SHAPE };
            BreakpointShape::writeToValueTree (points, shape, nullptr);
            expect (BreakpointShape::fromValueTree (shape) == points);
        }
    }
};

// =============================================================================
class StateTests final : public juce::UnitTest
{
public:
    StateTests() : juce::UnitTest ("State layout and serialisation", "GRIM") {}

    void runTest() override
    {
        beginTest ("default document is valid and stable under repair");
        {
            auto doc = StateLayout::createDefault();
            auto copy = doc.createCopy();
            expect (StateLayout::migrateAndRepair (copy));
            expect (copy.isEquivalentTo (doc));
        }

        beginTest ("repair fills missing params, re-issues duplicate ids, drops junk");
        {
            auto doc = StateLayout::createDefault();
            auto gens = doc.getChildWithName (ids::GENERATORS);
            auto osc = gens.getChild (0);
            osc.removeChild (StateLayout::findParam (osc, "level"), nullptr);
            gens.appendChild (osc.createCopy(), nullptr);                     // duplicate id
            gens.appendChild (juce::ValueTree ("GARBAGE"), nullptr);
            StateLayout::findParam (osc, "coarse").setProperty (ids::value, 999.0f, nullptr);

            expect (StateLayout::migrateAndRepair (doc));
            expectEquals (gens.getNumChildren(), 2);
            expect (gens.getChild (0)[ids::id] != gens.getChild (1)[ids::id]);
            expect (StateLayout::findParam (gens.getChild (0), "level").isValid());
            expectEquals ((float) StateLayout::findParam (gens.getChild (0), "coarse")[ids::value], 48.0f);
        }

        beginTest ("unknown module types survive a load");
        {
            auto doc = StateLayout::createDefault();
            juce::ValueTree future { ids::MODULE };
            future.setProperty (ids::id, "future01", nullptr).setProperty (ids::type, "quantumOsc", nullptr);
            doc.getChildWithName (ids::GENERATORS).appendChild (future, nullptr);
            expect (StateLayout::migrateAndRepair (doc));
            expect (StateLayout::findModule (doc, "future01").isValid());
        }

        beginTest ("processor state round trip keeps a variable number of modules");
        {
            GrimAmpProcessor a;
            auto& sc = a.getStateController();
            sc.addModule ("primitive");
            sc.addModule ("primitive");
            const auto lfo2 = sc.addModule ("lfo");
            const auto split = sc.addFxModule ("split");
            const auto branch = sc.addBranch (split);
            sc.addFxModule ("utility", branch);
            sc.addRoute (ModAddress::forModule (lfo2),
                         ModAddress::target (firstModuleId (a, ids::GENERATORS), "level"), -0.5f, false);
            sc.setShape (lfo2, { { 0.0f, 0.0f, 0.0f }, { 0.25f, 1.0f, 0.6f }, { 1.0f, 0.0f, 0.0f } });
            setHostParam (a, "macro3", 0.75f);
            sc.rebuildNow();   // no message loop here to run the async rebuild

            juce::MemoryBlock blob;
            a.getStateInformation (blob);

            GrimAmpProcessor b;
            b.setStateInformation (blob.getData(), (int) blob.getSize());

            auto docA = a.createStateSnapshot();
            auto docB = b.createStateSnapshot();
            expect (docA.isEquivalentTo (docB), "documents differ after round trip");
            expectEquals (docB.getChildWithName (ids::GENERATORS).getNumChildren(), 3);
            expectEquals (docB.getChildWithName (ids::MODULATORS).getNumChildren(), 2);
            expectWithinAbsoluteError (b.getHostParameters().getRawParameterValue ("macro3")->load(), 0.75f, 1.0e-4f);
            expectEquals (b.getCompiler().getNumLiveModules(), a.getCompiler().getNumLiveModules());
        }
    }
};

// =============================================================================
class EngineTests final : public juce::UnitTest
{
public:
    EngineTests() : juce::UnitTest ("Engine rendering", "GRIM") {}

    void runTest() override
    {
        beginTest ("note on renders finite audio with zero allocations; note off returns to silence");
        {
            GrimAmpProcessor proc;
            proc.prepareToPlay (testRate, testBlock);
            trackedAllocations = 0;

            const auto on = render (proc, 40, noteOn());
            expect (on.finite);
            expectGreaterThan (on.peak, 0.05f);
            expectLessThan (on.peak, 2.0f);

            expectEquals (proc.getNumActiveVoices(), 1);
            render (proc, 1, noteOff());
            render (proc, 30);
            expectEquals (proc.getNumActiveVoices(), 0, "voice still sounding after release");
            const auto tail = render (proc, 30);
            expectLessThan (tail.peak, 1.0e-4f);
            expectEquals (trackedAllocations.load(), 0, "processBlock allocated memory");
            proc.releaseResources();
        }

        beginTest ("every oversampling factor renders");
        for (int stages = 0; stages <= kMaxOversamplingStages; ++stages)
        {
            GrimAmpProcessor proc;
            setHostParam (proc, "oversampling", (float) stages);
            proc.prepareToPlay (testRate, testBlock);
            const auto stats = render (proc, 20, noteOn (36));
            expect (stats.finite);
            expectGreaterThan (stats.rms, 0.01, "silent at " + juce::String (1 << stages) + "x");
        }

        beginTest ("polyphony limit and stealing");
        {
            GrimAmpProcessor proc;
            setHostParam (proc, "polyphony", 4.0f);
            proc.prepareToPlay (testRate, testBlock);
            juce::MidiBuffer chord;
            for (int n = 0; n < 10; ++n)
                chord.addEvent (juce::MidiMessage::noteOn (1, 40 + n, 1.0f), n);
            trackedAllocations = 0;
            const auto stats = render (proc, 10, chord);
            expect (stats.finite);
            expectEquals (trackedAllocations.load(), 0);
        }

        beginTest ("macro route to level can silence the oscillator");
        {
            GrimAmpProcessor proc;
            auto& sc = proc.getStateController();
            const auto osc = firstModuleId (proc, ids::GENERATORS);
            sc.addRoute ("macro:1", ModAddress::target (osc, "level"), -1.0f, false);
            sc.rebuildNow();
            proc.prepareToPlay (testRate, testBlock);

            const auto loud = render (proc, 10, noteOn());
            setHostParam (proc, "macro1", 1.0f);
            render (proc, 2);   // let the level ramp settle
            const auto quiet = render (proc, 10);

            expectGreaterThan (loud.rms, 0.05);
            expectLessThan (quiet.rms, 1.0e-3);
        }

        beginTest ("LFO route modulates per voice and reports feedback");
        {
            GrimAmpProcessor proc;
            auto& sc = proc.getStateController();
            const auto osc = firstModuleId (proc, ids::GENERATORS);
            const auto lfo = firstModuleId (proc, ids::MODULATORS);
            sc.setParameter (lfo, "rateMode", 0.0f);
            sc.setParameter (lfo, "rateHz", 8.0f);
            const auto route = sc.addRoute (ModAddress::forModule (lfo), ModAddress::target (osc, "level"), -0.8f, false);
            sc.rebuildNow();
            proc.prepareToPlay (testRate, testBlock);

            render (proc, 7, noteOn());
            float phase = -1.0f;
            float display = -1.0f;
            proc.getCompiler().visitModule (lfo, [&] (Module& m) { phase = dynamic_cast<LfoModule&> (m).getDisplayPhase(); });
            proc.getCompiler().visitModule (osc, [&] (Module& m) { display = m.getParams().getDisplayNormalised (1); });

            expectGreaterThan (phase, 0.0f);
            expect (std::abs (proc.getCompiler().getRouteDisplayAmount (route)) > 0.0f);
            expect (display >= 0.0f && display <= 1.0f);

            // Collect the windowed RMS: the LFO must make it move a lot.
            float minWindow = 1.0e9f, maxWindow = 0.0f;
            for (int i = 0; i < 40; ++i)
            {
                const auto s = render (proc, 1);
                minWindow = juce::jmin (minWindow, (float) s.rms);
                maxWindow = juce::jmax (maxWindow, (float) s.rms);
            }
            expectGreaterThan (maxWindow, minWindow * 2.0f);
        }

        beginTest ("FX rack: utility gain and parallel split");
        {
            GrimAmpProcessor proc;
            auto& sc = proc.getStateController();
            proc.prepareToPlay (testRate, testBlock);
            const auto dry = render (proc, 20, noteOn());
            render (proc, 1, noteOff());
            render (proc, 60);

            // Split with two empty branches at mix 1 = input summed twice (+6 dB).
            const auto split = sc.addFxModule ("split");
            sc.rebuildNow();
            const auto doubled = render (proc, 20, noteOn());
            expectWithinAbsoluteError (doubled.rms / dry.rms, 2.0, 0.1);

            // Utility at -60 dB inside one branch leaves one branch: back to ~1x.
            const auto firstBranch = StateLayout::findModule (sc.getRoot(), split).getChild (2)[ids::id].toString();
            const auto util = sc.addFxModule ("utility", firstBranch);
            sc.setParameter (util, "gain", -60.0f);
            sc.rebuildNow();
            render (proc, 2);
            const auto single = render (proc, 18);
            expectWithinAbsoluteError (single.rms / dry.rms, 1.0, 0.1);
        }

        beginTest ("modules keep their identity across reorders; removed ones are reclaimed");
        {
            GrimAmpProcessor proc;
            auto& sc = proc.getStateController();
            auto& compiler = proc.getCompiler();
            proc.prepareToPlay (testRate, testBlock);

            const auto first = firstModuleId (proc, ids::GENERATORS);
            const auto second = sc.addModule ("primitive");
            sc.rebuildNow();

            Module* before = nullptr;
            compiler.visitModule (first, [&] (Module& m) { before = &m; });
            sc.moveModule (second, 0);
            sc.rebuildNow();
            Module* after = nullptr;
            compiler.visitModule (first, [&] (Module& m) { after = &m; });
            expect (before != nullptr && before == after);

            const auto live = compiler.getNumLiveModules();
            sc.removeModule (second);
            sc.rebuildNow();
            expectEquals (compiler.getNumLiveModules(), live - 1);
            expectGreaterThan (compiler.getNumPendingFrees(), 0);

            render (proc, 1);   // the audio thread adopts the new snapshot
            compiler.collectGarbage();
            expectEquals (compiler.getNumPendingFrees(), 0);
        }

        beginTest ("graph rebuilds while the audio thread renders");
        {
            GrimAmpProcessor proc;
            auto& sc = proc.getStateController();
            proc.prepareToPlay (testRate, testBlock);

            std::atomic<bool> stop { false };
            std::atomic<bool> bad { false };
            std::atomic<int> allocations { 0 };

            std::thread audio ([&]
            {
                juce::AudioBuffer<float> buffer (2, testBlock);
                int block = 0;
                while (! stop.load())
                {
                    juce::MidiBuffer midi;
                    if (block % 50 == 0)
                        midi.addEvent (juce::MidiMessage::noteOn (1, 36 + (block / 50) % 24, 0.9f), 0);
                    if (block % 50 == 25)
                        midi.addEvent (juce::MidiMessage::allNotesOff (1), 0);

                    trackAllocations = true;
                    trackedAllocations = 0;
                    proc.processBlock (buffer, midi);
                    trackAllocations = false;
                    allocations += trackedAllocations.load();

                    for (int ch = 0; ch < 2; ++ch)
                        for (int i = 0; i < testBlock; ++i)
                            if (! std::isfinite (buffer.getSample (ch, i)))
                                bad = true;
                    ++block;
                }
            });

            juce::StringArray added;
            juce::Random rng (42);
            for (int i = 0; i < 300; ++i)
            {
                const auto choice = rng.nextInt (5);
                if (choice == 0 || added.isEmpty())
                    added.add (sc.addModule (rng.nextBool() ? "primitive" : "lfo"));
                else if (choice == 1)
                    added.add (sc.addFxModule (rng.nextBool() ? "utility" : "split"));
                else if (choice == 2)
                {
                    const auto victim = added[rng.nextInt (added.size())];
                    sc.removeModule (victim);
                    added.removeString (victim);
                }
                else if (choice == 3)
                    sc.addRoute ("macro:" + juce::String (1 + rng.nextInt (8)),
                                 ModAddress::target (firstModuleId (proc, ids::GENERATORS), "coarse"),
                                 rng.nextFloat() * 2.0f - 1.0f, rng.nextBool());
                else
                    sc.moveModule (added[rng.nextInt (added.size())], rng.nextInt (4));

                sc.rebuildNow();
                proc.getCompiler().collectGarbage();
                std::this_thread::sleep_for (std::chrono::microseconds (200));
            }

            stop = true;
            audio.join();
            proc.getCompiler().collectGarbage();

            expect (! bad.load(), "non-finite output during rebuilds");
            expectEquals (allocations.load(), 0, "audio thread allocated during rebuilds");
            expectLessOrEqual (proc.getCompiler().getNumPendingFrees(), 1);
        }
    }
};

static LockFreeTests lockFreeTests;
static ShapeTests shapeTests;
static StateTests stateTests;
static EngineTests engineTests;

int main()
{
    juce::ScopedJuceInitialiser_GUI juce;   // MessageManager for timers and async updaters

    juce::UnitTestRunner runner;
    runner.setAssertOnFailure (false);
    runner.runTestsInCategory ("GRIM");

    int failures = 0;
    for (int i = 0; i < runner.getNumResults(); ++i)
        failures += runner.getResult (i)->failures;

    std::printf ("\n%s: %d failure(s)\n", failures == 0 ? "PASS" : "FAIL", failures);
    return failures == 0 ? 0 : 1;
}
