// GRIM//AMP module specs, shared by the page and the audio engine.
var GRIM = (() => {
  const pct = v => Math.round(v * 100) + '%';
  const hz = v => v < 1000 ? (v < 10 ? v.toFixed(2) : Math.round(v)) + 'Hz' : (v / 1000).toFixed(v < 10000 ? 2 : 1) + 'k';
  const ms = v => v < 1000 ? (v < 10 ? v.toFixed(1) : Math.round(v)) + 'ms' : (v / 1000).toFixed(2) + 's';
  const db = v => (v > 0 ? '+' : '') + v.toFixed(1) + 'dB';
  const st = v => (v > 0 ? '+' : '') + v + 'st', ct = v => (v > 0 ? '+' : '') + Math.round(v) + 'ct';
  const pan = v => Math.abs(v) < 0.01 ? 'C' : (v < 0 ? 'L' : 'R') + Math.round(Math.abs(v) * 100);
  const rat = v => v >= 19.9 ? '∞:1' : v.toFixed(1) + ':1', bi = v => (v > 0 ? '+' : '') + Math.round(v * 100);
  const K = (l, min, max, d, f, o = {}) => ({ l, min, max, d, f, ...o });
  const C = (l, ch, d, o = {}) => ({ l, ch, d, ...o });
  const DIVS = ['8 bar', '4 bar', '2 bar', '1 bar', '1/2.', '1/2', '1/2T', '1/4.', '1/4', '1/4T', '1/8.', '1/8', '1/8T', '1/16.', '1/16', '1/16T', '1/32', '1/32T', '1/64'];
  const BEATS = [32, 16, 8, 4, 3, 2, 4 / 3, 1.5, 1, 2 / 3, 0.75, 0.5, 1 / 3, 0.375, 0.25, 1 / 6, 0.125, 1 / 12, 0.0625];
  const TABLES = ['Basic shapes', 'Growl', 'Riddim pulse', 'Metal comb', 'Vowel', 'Harsh saw'];
  const common = () => ({
    uni: K('Unison', 1, 8, 1, v => v + 'v', { int: 1 }), det: K('Detune', 0, 1, 0.2, pct, { m: 1 }),
    coarse: K('Coarse', -36, 36, 0, st, { int: 1, m: 1 }), fine: K('Fine', -100, 100, 0, ct, { m: 1 }),
    fm: K('FM ←', 0, 1, 0, pct, { m: 1 }), level: K('Level', 0, 1, 0.75, pct, { m: 1 }), pan: K('Pan', -1, 1, 0, pan, { m: 1 }),
  });
  const OSC = {
    wt: { name: 'Wavetable', p: { table: C('Table', TABLES, 0), warp: C('Warp', ['None', 'FM', 'Phase dist', 'Bend', 'Sync', 'PWM', 'Mirror'], 0), pos: K('Position', 0, 1, 0.3, pct, { m: 1 }), warpAmt: K('Warp', 0, 1, 0, pct, { m: 1 }), ...common() }, h: [{ x: 'pos', y: 'warpAmt' }] },
    va: { name: 'Analog', p: { wave: C('Wave', ['Sine', 'Saw', 'Square', 'Triangle'], 1), pw: K('Width', 0.05, 0.95, 0.5, pct, { m: 1 }), sub: K('Sub', 0, 1, 0, pct, { m: 1 }), ...common() }, h: [{ x: 'pw', y: 'sub' }] },
    noise: { name: 'Noise', p: { color: C('Colour', ['White', 'Pink', 'Brown', 'Metal', 'Crackle'], 0), tone: K('Tone', 0, 1, 0.5, pct, { m: 1 }), decay: K('Decay', 0, 2000, 0, v => v ? ms(v) : 'hold', { pw: 2 }), level: K('Level', 0, 1, 0.3, pct, { m: 1 }), pan: K('Pan', -1, 1, 0, pan, { m: 1 }) }, h: [{ x: 'tone', y: 'level' }] },
  };
  const FX = {
    dist: { name: 'Distortion', p: { mode: C('Mode', ['Hard clip', 'Tanh', 'Wavefold', 'Bitcrush', 'Asym tube', 'Sine fold'], 1), drive: K('Drive', 0, 36, 12, db, { m: 1 }), bias: K('Bias', -1, 1, 0, bi, { m: 1 }), mix: K('Mix', 0, 1, 1, pct, { m: 1 }) }, h: [{ x: 'bias', y: 'drive' }] },
    filter: { name: 'Filter', p: { mode: C('Mode', ['LP 12', 'HP 12', 'Band', 'Notch', 'LP 24', 'HP 24'], 0), cutoff: K('Cutoff', 20, 20000, 1200, hz, { log: 1, m: 1 }), res: K('Reso', 0, 1, 0.35, pct, { m: 1 }), drive: K('Drive', 0, 1, 0.2, pct, { m: 1 }), mix: K('Mix', 0, 1, 1, pct, { m: 1 }) }, h: [{ x: 'cutoff', y: 'res' }] },
    comb: { name: 'Comb', p: { freq: K('Freq', 20, 5000, 220, hz, { log: 1, m: 1 }), fb: K('Feedbk', 0, 0.99, 0.8, pct, { m: 1 }), damp: K('Damp', 0, 1, 0.2, pct, { m: 1 }), mix: K('Mix', 0, 1, 0.4, pct, { m: 1 }) }, h: [{ x: 'freq', y: 'fb' }] },
    formant: { name: 'Formant', p: { vowel: K('Vowel', 0, 1, 0.25, v => 'AEIOU'[Math.min(4, Math.round(v * 4))] + Math.round(v * 100), { m: 1 }), shift: K('Shift', -12, 12, 0, st, { int: 1, m: 1 }), res: K('Reso', 0, 1, 0.6, pct, { m: 1 }), mix: K('Mix', 0, 1, 0.7, pct, { m: 1 }) }, h: [{ x: 'vowel', y: 'res' }] },
    ott: { name: 'OTT', p: { depth: K('Depth', 0, 1, 0.6, pct, { m: 1 }), time: K('Time', 0, 1, 0.3, pct), up: K('Upward', 0, 1, 1, pct, { m: 1 }), down: K('Downwd', 0, 1, 1, pct, { m: 1 }), gain: K('Gain', -12, 12, 0, db) }, h: [{ x: 'down', y: 'up' }] },
    eq: { name: 'EQ', p: { lowF: K('Low F', 20, 600, 90, hz, { log: 1 }), lowG: K('Low', -18, 18, 0, db, { m: 1 }), midF: K('Mid F', 100, 10000, 1000, hz, { log: 1, m: 1 }), midG: K('Mid', -18, 18, 0, db, { m: 1 }), midQ: K('Mid Q', 0.3, 10, 1, v => v.toFixed(1), { log: 1 }), highF: K('High F', 1000, 18000, 6000, hz, { log: 1 }), highG: K('High', -18, 18, 0, db, { m: 1 }) }, h: [{ x: 'lowF', y: 'lowG' }, { x: 'midF', y: 'midG' }, { x: 'highF', y: 'highG' }] },
    comp: { name: 'Compressor', p: { thresh: K('Thresh', -48, 0, -18, db, { m: 1 }), ratio: K('Ratio', 1, 20, 4, rat, { log: 1 }), attack: K('Attack', 0.1, 100, 5, ms, { log: 1 }), release: K('Release', 10, 1000, 120, ms, { log: 1 }), gain: K('Makeup', 0, 24, 4, db, { m: 1 }) }, h: [{ x: 'thresh', y: 'ratio' }] },
    delay: { name: 'Delay', p: { div: C('Time', DIVS, 11), mode: C('Mode', ['Stereo', 'Ping-pong'], 1), fb: K('Feedbk', 0, 0.95, 0.35, pct, { m: 1 }), damp: K('Damp', 0, 1, 0.3, pct), mix: K('Mix', 0, 1, 0.2, pct, { m: 1 }) }, h: [{ x: 'mix', y: 'fb' }] },
    reverb: { name: 'Reverb', p: { size: K('Size', 0, 1, 0.6, pct, { m: 1 }), damp: K('Damp', 0, 1, 0.35, pct), pre: K('Predly', 0, 120, 10, ms), width: K('Width', 0, 1, 1, pct), mix: K('Mix', 0, 1, 0.2, pct, { m: 1 }) }, h: [{ x: 'size', y: 'mix' }] },
    chorus: { name: 'Chorus', p: { rate: K('Rate', 0.05, 8, 0.8, hz, { log: 1, m: 1 }), depth: K('Depth', 0, 1, 0.5, pct, { m: 1 }), delay: K('Delay', 2, 30, 12, ms), fb: K('Feedbk', 0, 0.9, 0.2, pct), mix: K('Mix', 0, 1, 0.5, pct, { m: 1 }) }, h: [{ x: 'rate', y: 'depth' }] },
    utility: { name: 'Utility', p: { gain: K('Gain', -24, 12, 0, db, { m: 1 }), width: K('Width', 0, 2, 1, pct, { m: 1 }), pan: K('Pan', -1, 1, 0, pan, { m: 1 }), bass: C('Bass', ['Stereo', 'Mono <120Hz'], 0) }, h: [{ x: 'pan', y: 'gain' }] },
  };
  const LFO = { mode: C('Trigger', ['Free', 'Retrig', 'Envelope'], 1), sync: C('Rate', ['Hertz', 'Tempo sync'], 1), div: C('Division', DIVS, 8), hz: K('Hz', 0.05, 20, 2, hz, { log: 1 }) };
  const G = {
    mode: C('Voice', ['Poly', 'Mono', 'Legato'], 0), glide: K('Glide', 0, 1000, 0, ms, { pw: 2 }),
    attack: K('Attack', 0, 3000, 2, ms, { pw: 3 }), decay: K('Decay', 1, 3000, 300, ms, { pw: 3 }), sustain: K('Sustain', 0, 1, 1, pct), release: K('Release', 1, 4000, 120, ms, { pw: 3 }),
    master: K('Master', -36, 6, -6, db), bpm: K('BPM', 60, 200, 140, v => v, { int: 1 }),
    m1: K('Macro1', 0, 1, 0, pct), m2: K('Macro2', 0, 1, 0, pct), m3: K('Macro3', 0, 1, 0, pct), m4: K('Macro4', 0, 1, 0, pct),
  };
  const toN = (s, v) => s.ch ? v / Math.max(1, s.ch.length - 1) : s.log ? Math.log(v / s.min) / Math.log(s.max / s.min) : ((v - s.min) / (s.max - s.min)) ** (1 / (s.pw || 1));
  const fromN = (s, n) => { n = Math.max(0, Math.min(1, n)); if (s.ch) return Math.round(n * (s.ch.length - 1)); const v = s.log ? s.min * (s.max / s.min) ** n : s.min + (s.max - s.min) * n ** (s.pw || 1); return s.int ? Math.round(v) : v; };
  const defaults = specs => { const o = {}; for (const k in specs) o[k] = specs[k].d; return o; };
  return { OSC, FX, LFO, G, DIVS, BEATS, TABLES, toN, fromN, defaults };
})();
