# GRIM//AMP architecture

## Directory layout

```
grim-amp/
├─ CMakeLists.txt              JUCE 9.0.7 via FetchContent (or -DGRIMAMP_JUCE_PATH), C++20, VST3
├─ Source/
│  ├─ PluginProcessor.*        Plug-in shell: APVTS host params, state save/load, GC timer
│  ├─ PluginEditor.*           Phase 1 shell editor (generic params + LED meters)
│  ├─ PluginEntry.cpp          createPluginFilter() (plug-in target only)
│  ├─ Core/
│  │  ├─ Ids.h                 ValueTree vocabulary + schema version
│  │  ├─ LockFree.h            TripleBuffer, SpscRing (AbstractFifo), atomicStoreMax
│  │  ├─ Parameters.h          ParamSpec tables + ParamBlock (atomic normalised values)
│  │  ├─ ModuleRegistry.*      typeId -> ModuleTypeInfo (one line per module type)
│  │  └─ StateLayout.*         default patch, module/route factories, migrate & repair
│  ├─ Engine/
│  │  ├─ Module.h              Module / GeneratorModule / ModulatorModule / EffectModule / SplitModule
│  │  ├─ GraphDescription.h    plain-data copy of the ValueTree structure
│  │  ├─ EngineSnapshot.h      immutable compiled graph + SnapshotExchange
│  │  ├─ GraphCompiler.*       owns modules, compiles snapshots, deferred freeing
│  │  ├─ StateController.*     ValueTree listener + editing API (undoable)
│  │  ├─ VoiceManager.*        16-voice pool, poly/mono/legato, glide, sustain, stealing
│  │  ├─ SynthEngine.*         real-time render loop
│  │  └─ FxRack.*              serial chain + recursive parallel splits
│  ├─ Modulation/
│  │  ├─ ModSources.h          fixed sources + route address strings
│  │  ├─ BreakpointShape.*     drawable curve maths, table render, grid snap
│  │  ├─ LfoModule.*           Free / Trigger / Envelope / Loop, Hz or BPM sync
│  │  └─ ModulationEngine.*    control-rate routing + UI feedback
│  ├─ Generators/PrimitiveOscillator.*   PolyBLEP reference generator
│  ├─ Fx/CoreFx.*              ParallelSplit, UtilityFx
│  └─ Analysis/AnalysisBridge.h  scope ring + pitch tag, peak/RMS meters
└─ Tests/EngineTests.cpp       headless tests (incl. zero-allocation check of processBlock)
```

## Threads and ownership

| Thread | Owns / does |
|---|---|
| Message | `ValueTree` document, `StateController`, UndoManager. Edits become either a live value write or a coalesced rebuild. |
| Host prepare thread | `prepareToPlay` / `releaseResources`: re-prepares modules, installs a snapshot directly (no callback running). |
| Audio | `SynthEngine::process`. Reads one `EngineSnapshot*` per block. Never locks, allocates or frees. |

`GraphCompiler` methods take a `CriticalSection`, which is only ever contended by the message and prepare threads, never by the audio thread.

## Data flow for an edit

1. **Value edits** (`MPARAM value`, `enabled`, route `depth`/`bipolar`, `POINT`s) are written straight to atomics in the live module (`ParamBlock`, `RouteState`) or, for LFO shapes, rendered into a 2049-point table and handed over through a wait-free `TripleBuffer`. There's no rebuild, and the audio thread sees the new value at the next control block.
2. **Structural edits** (add, remove, reorder, retarget a route, change a type) trigger an `AsyncUpdater`. One rebuild per message-loop turn:
   `ValueTree -> GraphDescription -> GraphCompiler::buildSnapshot -> SnapshotExchange::post`.
3. The audio thread calls `SnapshotExchange::acquire()` at the top of each block: one atomic exchange, then it publishes the generation it uses.
4. Every 100 ms the GC timer frees snapshots whose generation is below the active one, and modules or routes retired at or before it. A snapshot the audio thread never picked up is freed straight away.

Modules are keyed by their persistent id, so reordering or adding other modules keeps a module's DSP state (oscillator phases, delay lines, reverb tails). New modules are created and `prepare()`d before they are published.

## ValueTree layout (`schemaVersion = 1`)

```
GRIMAMP schemaVersion
├─ HOST_PARAMS                (APVTS: master, voicing, amp env, OS, macro1..8)
├─ GENERATORS                 order = render order
│   └─ MODULE id type name enabled
│       └─ MPARAM id value    (plain values, readable presets)
├─ MODULATORS
│   └─ MODULE id type="lfo" …
│       ├─ MPARAM …
│       └─ SHAPE gridX gridY
│           └─ POINT x y curve
├─ MOD_ROUTES
│   └─ ROUTE id source target depth bipolar enabled
│        source: "macro:1".."macro:8" | modwheel | pitchbend | aftertouch |
│                velocity | keytrack | ampenv | random | "mod:<moduleId>"
│        target: "<moduleId>/<paramId>"
└─ FX_RACK                    order = processing order
    ├─ MODULE (effect)
    └─ MODULE type="split"
        └─ BRANCH id
            └─ MODULE …       (any depth)
```

`StateLayout::migrateAndRepair` runs on every load. It adds missing sections and MPARAMs, clamps values, re-issues duplicate ids and drops malformed nodes. It keeps modules of unknown types, so a preset from a newer build doesn't lose data.

## Modulation

- Evaluated every **32 samples** at the base rate. Values are normalised: `plain = range.from0to1(clamp(base + Σ source·depth))`.
- Generator parameters are modulated **per voice**. Effect parameters are **global** and follow the newest voice. A free-running LFO is global by nature.
- A route can be set bipolar, which maps a unipolar source to −1…1.
- Feedback for the UI: `ParamBlock::getDisplayNormalised()` (modulation rings), `RouteState::displayAmount`, `LfoModule::getDisplayPhase()` (playhead).
- LFO modes: Free (locked to song position when synced and playing), Trigger, Envelope (one-shot hold), Loop (plays once, then loops `[loopStart, 1)`). Rate is set in Hz or as one of 19 sync divisions (straight, dotted, triplet).

## Render loop (per 32-sample control block)

```
glide -> modulation evaluate
-> oversampler.processSamplesUp(zeros)            (1x/2x/4x/8x, polyphase IIR)
-> for each active voice: for each generator in order:
       renderVoice(ctx{params, earlierGenerators[]}) -> scratch; sum
   amp ADSR at the oversampled rate, velocity scaling
-> modulators advance, finished voices reaped
-> processSamplesDown -> FX rack (splits recurse) -> master gain, NaN guard
-> AnalysisBridge (scope ring + fundamental Hz, peak/RMS)
```

`earlierGenerators` gives each generator the signals of the generators before it, for the same voice and block. Phase 2's FM, PM and AM read their modulator from there, and it already runs at the oversampled rate.

## Phases 2–4: where things landed

| Phase | Where |
|---|---|
| 2 | `Source/Generators/`: `WavetableOscillator`, `PrimitiveOscillator` (sub + cross-mod), `Granulator`, `NoiseFoley`; shared helpers in `GeneratorCommon.h`. Samples, wavetables and IRs are `Resource`s in `ResourceSlot`s, built in `ResourceLibrary` and retired by generation like modules. |
| 3 | `Source/Fx/`: `Distortion` (pre-allocated oversamplers), `Filters` (SVF, formant, comb), `Multiband` (`MultibandSplit` with 3 branches, `OttFx`), `Convolver` (`juce::dsp::Convolution`, non-uniform partitions of 128), `StandardFx` (EQ, compressor, delay, FDN reverb). `FxRenderContext` carries the host BPM. |
| 4 | `Source/UI/`: `WinampLookAndFeel`, `PixelFont`, `Visualisers` (scope, spectrum, meters), `ModuleUi` (module windows, chain view, drop-target knobs), `ModulationUi` (LFO editor, source chips, matrix). |

## Editor tabs and module pictures

- The editor's right side has two tabs: **SYNTH** (the generator chain) and **FX** (the effect chain). Both chains take any number of modules from their `+ ADD` menus; wide chains lay out as a grid read left to right, top to bottom, which is the processing order.
- Every generator and effect window starts with a `ModuleVisual` (`Source/UI/ModuleVisuals.*`). It owns a private *probe* instance of the module, created with the module type's factory, prepared off the audio thread and never put in a snapshot. Oscillator waveforms, noise output, and filter/formant/comb/EQ/delay/reverb responses are rendered by that probe with the current values, so the picture is the real DSP. Distortion, compressor and OTT curves use the same static functions the DSP uses.
- The picture follows modulation: values with an active route are read from `ParamBlock::getDisplayNormalised`. Squares are the knob values, cyan dots where modulation has them now.
- Handles edit two parameters each (x, y) through the ValueTree with undo; frequency parameters use the log axis of the response plots. Shift drags finely, double-click resets.
- `GrimAmpSnapshot` (xvfb-run it on Linux) writes PNGs of both tabs, for layout checks without a DAW.

## Original extension plan

| Phase | Add |
|---|---|
| 2 | `GeneratorModule` subclasses (wavetable, granular, noise/foley), cross-mod params on Primitive, `EffectModule` ZDF SVF / formant / comb. Register each in `ModuleRegistry.cpp`. |
| 3 | Distortion (own oversampling), 3-band LR `SplitModule` (`getRequiredBranchCount() = 3`), OTT, partitioned convolver (IR loads on a background thread, swapped by the same snapshot/TripleBuffer pattern), EQ, compressor, delay, reverb. |
| 4 | `LookAndFeel`, module windows that call the `StateController` API, an oscilloscope reading `AnalysisBridge::readScope` and triggering on `getScopeFundamental()`. |

## Known limits (by design, revisit if needed)

- Module parameters reach host automation through the 8 macros, as in Phase Plant and Vital, because VST3 needs a fixed parameter list.
- Up to 16 voices and up to 8 branches per split. Both are compile-time constants.
- The generator oversampling uses minimum-phase IIR filters, so it reports no latency.
