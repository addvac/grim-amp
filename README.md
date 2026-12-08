# GRIM//AMP

A modular VST3 synth for riddim, tearout and minatory. Phases 1–4 are in: engine, generators, FX and the Winamp-style UI.

## Build

Requirements: CMake 3.22+, a C++20 compiler (MSVC 2022, Xcode 15+, or GCC 13 / Clang 16 on Linux), and git.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release          # fetches JUCE 9.0.7
cmake --build build --config Release --target GrimAmp_VST3
cmake --build build --config Release --target GrimAmpTests && ctest --test-dir build -C Release
```

- Use a local JUCE checkout: `-DGRIMAMP_JUCE_PATH=/path/to/JUCE`
- Install into the system VST3 folder after building: `-DGRIMAMP_COPY_PLUGIN=ON`
- Windows: `cmake -B build -G "Visual Studio 17 2022"`. macOS: `-G Xcode` works too.

The plug-in is written to `build/GrimAmp_artefacts/Release/VST3/GRIM AMP.vst3`. In Ableton, rescan plug-ins and load it on a MIDI track.

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the design.

## What's in it

- **Generators:** wavetable (FM, phase-distortion, bend, sync and PWM warps, up to 8 unison voices, mip-mapped tables), virtual-analog PolyBLEP with sub, granular (Hann, Tukey, Gaussian windows, 48 grains a voice), noise/foley (white, pink, brown, metallic, crackle, sample). FM, PM and AM cross-mod from earlier generators, run at 1x/2x/4x/8x oversampling.
- **Modulation:** unlimited drawable breakpoint LFOs (free, retrigger, envelope; tempo sync), velocity, envelope and random sources, drag-and-drop mod matrix with mod arcs on every knob.
- **FX:** distortion with 2x/4x/8x oversampling, ZDF SVF, formant, comb, 3-band Linkwitz-Riley split with per-band chains, OTT, partitioned convolver with built-in IRs, EQ, compressor, synced delay, 8-line FDN reverb. Any order, parallel splits nest.
- **UI:** Winamp-style skin with LED-ring knobs, a cycle-locked phosphor scope, spectrum, meters and the matrix panel. SYNTH and FX tabs; any number of oscillators, effects and LFOs from the + menus; every oscillator and effect has a picture of what it does that you can drag to edit.

## Browser version

`web/` holds a JavaScript port of the core voice (two oscillators, noise, ADSR, LFO, matrix and the FX chain) that runs in an AudioWorklet. `web/index.html` is self-contained: open it in a browser to play with the mouse, the computer keyboard (A–K, Z/X for octave) or MIDI. `web/page.html` + `web/dsp.js` are its sources; the build inlines `dsp.js` where `page.html` says `/*DSP*/`. It is a sketchpad for sound design, not a bit-exact copy of the plug-in.
