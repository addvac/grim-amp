// GRIM//AMP browser engine: a JavaScript port of the plug-in's DSP core,
// running in an AudioWorklet. Control rate = 32 samples, like the plug-in.
const SR0 = typeof sampleRate !== 'undefined' ? sampleRate : 48000;
const TAU = Math.PI * 2;
const N = 2048, MIPS = 9, FRAMES = 32, CTRL = 32, MAXV = 8;

// ---------- FFT (radix-2, in place) ----------
function fft(re, im, inverse) {
  const n = re.length;
  for (let i = 1, j = 0; i < n; i++) {
    let bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) { [re[i], re[j]] = [re[j], re[i]]; [im[i], im[j]] = [im[j], im[i]]; }
  }
  for (let len = 2; len <= n; len <<= 1) {
    const ang = (inverse ? 1 : -1) * TAU / len, wr = Math.cos(ang), wi = Math.sin(ang);
    for (let i = 0; i < n; i += len) {
      let cr = 1, ci = 0;
      for (let k = 0; k < len / 2; k++) {
        const a = i + k, b = a + len / 2;
        const tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
        re[b] = re[a] - tr; im[b] = im[a] - ti; re[a] += tr; im[a] += ti;
        const nr = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = nr;
      }
    }
  }
}

// ---------- band-limited wavetables from harmonic recipes ----------
function makeTable(amp) { // amp(frame 0..1, harmonic) -> amplitude
  const data = new Float32Array(FRAMES * MIPS * (N + 1));
  const re = new Float64Array(N), im = new Float64Array(N);
  for (let f = 0; f < FRAMES; f++) {
    const t = f / (FRAMES - 1);
    const spec = new Float64Array(N / 2);
    for (let h = 1; h < N / 2; h++) spec[h] = amp(t, h);
    let scale = 0;
    for (let m = 0; m < MIPS; m++) {
      const maxH = (N / 2) >> m;
      re.fill(0); im.fill(0);
      for (let h = 1; h < maxH; h++) { im[h] = -spec[h]; im[N - h] = spec[h]; }
      fft(re, im, true);
      if (m === 0) { let pk = 0; for (let i = 0; i < N; i++) pk = Math.max(pk, Math.abs(re[i])); scale = pk > 0 ? 1 / pk : 0; }
      const off = (f * MIPS + m) * (N + 1);
      for (let i = 0; i < N; i++) data[off + i] = re[i] * scale;
      data[off + N] = data[off];
    }
  }
  return data;
}

const P = Math.PI;
const TABLES = [
  makeTable((t, h) => { // Basic: sine -> tri -> saw -> square
    const pos = t * 3, sine = h === 1 ? 1 : 0;
    const tri = h % 2 ? ((h >> 1) % 2 ? -1 : 1) * 8 / (P * P * h * h) : 0;
    const saw = 2 / (P * h), sq = h % 2 ? 4 / (P * h) : 0;
    if (pos < 1) return sine + (tri - sine) * pos;
    if (pos < 2) return tri + (saw - tri) * (pos - 1);
    return saw + (sq - saw) * (pos - 2);
  }),
  makeTable((t, h) => { // Growl: saw through a sweeping double formant
    if (h > 256) return 0;
    const f1 = 2 + 14 * t, f2 = 9 + 40 * t * t;
    const p1 = Math.exp(-0.5 * ((h - f1) / (1 + 0.25 * f1)) ** 2), p2 = 0.6 * Math.exp(-0.5 * ((h - f2) / (2 + 0.2 * f2)) ** 2);
    return (0.25 + 3 * p1 + 3 * p2) / h;
  }),
  makeTable((t, h) => { const w = 0.5 - 0.48 * t; return 4 / (P * h) * Math.sin(P * h * w); }), // Riddim pulse
  makeTable((t, h) => { // Metal comb
    if (h > 400) return 0;
    const sp = 2 + 10 * t, c = 0.5 + 0.5 * Math.cos(TAU * h / sp);
    return c * c / Math.sqrt(h);
  }),
];

function mipFor(freq) {
  let m = 0, harm = N / 2;
  const maxH = SR0 * 0.5 / Math.max(1, freq);
  while (harm > maxH && m < MIPS - 1) { harm /= 2; m++; }
  return m;
}

function warpPhase(w, p, a) {
  switch (w) {
    case 2: { const d = 0.5 - 0.49 * a; return p < d ? 0.5 * p / d : 0.5 + 0.5 * (p - d) / (1 - d); }
    case 3: { const x = 2 * p - 1, e = Math.exp((a * 2 - 1) * 2); return 0.5 * (Math.sign(x) * Math.abs(x) ** e + 1); }
    case 4: { const q = p * (1 + a * 7); return q - Math.floor(q); }
    case 5: { const wd = 1 - 0.95 * a; return p < wd ? p / wd : -1; }
    default: return p;
  }
}
const warpBW = (w, a) => [1, 1 + 4 * a, 0.5 / (0.5 - 0.49 * a), 1 + 2 * Math.abs(a * 2 - 1), 1 + 7 * a, 1 / (1 - 0.95 * a)][w] || 1;

function polyBlep(t, dt) {
  if (t < dt) { t /= dt; return t + t - t * t - 1; }
  if (t > 1 - dt) { t = (t - 1) / dt; return t * t + t + t + 1; }
  return 0;
}
function vaSample(w, t, dt) {
  switch (w) {
    case 0: return Math.sin(TAU * t);
    case 1: return 2 * t - 1 - polyBlep(t, dt);
    case 2: { let t2 = t + 0.5; t2 -= Math.floor(t2); return (t < 0.5 ? 1 : -1) + polyBlep(t, dt) - polyBlep(t2, dt); }
    default: return 1 - 4 * Math.abs(t - 0.5);
  }
}

// master safety limiter: linear to 0.8, then a tanh knee that never passes 1
function softClip(x) { const a = Math.abs(x); return a <= 0.8 ? x : Math.sign(x) * (0.8 + 0.2 * Math.tanh((a - 0.8) / 0.2)); }

// ---------- ZDF state-variable filter ----------
class Svf {
  constructor() { this.ic1 = 0; this.ic2 = 0; this.g = 0; this.k = 2; this.a1 = 1; this.a2 = 0; this.a3 = 0; }
  set(fc, k) {
    const g = Math.tan(Math.PI * Math.min(fc, SR0 * 0.49) / SR0);
    this.g = g; this.k = k; this.a1 = 1 / (1 + g * (g + k)); this.a2 = g * this.a1; this.a3 = g * this.a2;
  }
  run(x) {
    const v3 = x - this.ic2, v1 = this.a1 * this.ic1 + this.a2 * v3, v2 = this.ic2 + this.a2 * this.ic1 + this.a3 * v3;
    this.ic1 = 2 * v1 - this.ic1; this.ic2 = 2 * v2 - this.ic2;
    this.lp = v2; this.bp = v1; this.hp = x - this.k * v1 - v2;
    return v2;
  }
}

// ---------- LFO breakpoint table ----------
const LFO_SIZE = 1024;
function lookup(tab, ph) { ph -= Math.floor(ph); const x = ph * LFO_SIZE, i = x | 0, f = x - i; return tab[i] + (tab[i + 1] - tab[i]) * f; }

// ---------- modulation targets (normalised 0..1 domain) ----------
// per-voice targets come first, then global (FX) targets
const TARGETS = ['pos1', 'warp1', 'pos2', 'warp2', 'fm', 'level2', 'pitch1', 'cutoff', 'res', 'drive', 'combFreq', 'combFb'];
const PER_VOICE = new Set(['pos1', 'warp1', 'pos2', 'warp2', 'fm', 'level2', 'pitch1']);

class Voice {
  constructor() {
    this.active = false; this.gate = false; this.note = 60; this.vel = 1; this.pitch = 60; this.order = 0;
    this.ph1 = new Float64Array(4); this.ph2 = new Float64Array(4); this.sub = 0;
    this.env = 0; this.stage = 0; this.lfoPh = 0; this.mod = {};
    this.rnd = Math.random(); this.noiseEnv = 1;
  }
}

class GrimProcessor extends (typeof AudioWorkletProcessor !== 'undefined' ? AudioWorkletProcessor : class { constructor() { this.port = { onmessage: null, postMessage() {} }; } }) {
  constructor() {
    super();
    this.p = {
      o1type: 0, o1table: 0, o1pos: 0.3, o1warp: 0, o1warpAmt: 0, o1uni: 2, o1det: 0.2, o1level: 0.8, o1coarse: 0, o1wave: 1, o1sub: 0.4,
      o2type: 0, o2table: 1, o2pos: 0.5, o2warp: 0, o2warpAmt: 0, o2uni: 1, o2det: 0.1, o2level: 0, o2coarse: 0, o2wave: 2, o2sub: 0, fm: 0,
      noise: 0, noiseDecay: 60,
      attack: 2, decay: 300, sustain: 1, release: 120, glide: 0, mode: 0, master: -6, bpm: 140,
      lfoMode: 1, lfoSync: 1, lfoDiv: 8, lfoHz: 2,
      distMode: 1, distDrive: 12, distMix: 1, distOn: 1,
      fltMode: 0, cutoff: 1200, res: 0.35, fltDrive: 0.2, fltOn: 1,
      combFreq: 220, combFb: 0.8, combMix: 0, combOn: 0,
      ott: 0.5, ottOn: 1,
      dlyDiv: 11, dlyFb: 0.35, dlyMix: 0.15, dlyOn: 1,
      rvbSize: 0.6, rvbMix: 0.15, rvbOn: 1,
      order: ['dist', 'filter', 'comb', 'ott', 'delay', 'reverb'],
    };
    this.routes = [];
    this.lfoTab = new Float32Array(LFO_SIZE + 1);
    for (let i = 0; i <= LFO_SIZE; i++) this.lfoTab[i] = 1 - i / LFO_SIZE;
    this.voices = Array.from({ length: MAXV }, () => new Voice());
    this.counter = 0; this.lastNote = -1; this.held = [];
    this.freeLfo = 0; this.globalMod = {};
    this.fl = [new Svf(), new Svf()]; this.fl2 = [new Svf(), new Svf()];
    this.combBuf = [new Float32Array(SR0 / 20 + 8 | 0), new Float32Array(SR0 / 20 + 8 | 0)]; this.combW = 0; this.combDamp = [0, 0];
    this.dly = [new Float32Array(SR0 * 4.5 | 0), new Float32Array(SR0 * 4.5 | 0)]; this.dlyW = 0; this.dlyCur = -1; this.dlyDamp = [0, 0];
    this.xo = [[new Svf(), new Svf(), new Svf(), new Svf()], [new Svf(), new Svf(), new Svf(), new Svf()]]; this.ottEnv = [-100, -100, -100];
    const lens = [1557, 1617, 1491, 1422, 1277, 1356, 1188, 1116];
    this.rv = lens.map(l => ({ buf: new Float32Array(l * 2 + 8), w: 0, len: l, damp: 0 }));
    this.ap = [225, 341, 441, 556].map(l => ({ buf: new Float32Array(l + 1), w: 0 }));
    this.dcx = [0, 0]; this.dcy = [0, 0]; this.distLp = [0, 0, 0, 0]; this.prevIn = [0, 0];
    this.scopeHz = 0; this.peak = [0, 0]; this.frame = 0;
    this.port.onmessage = e => this.onMsg(e.data);
  }

  onMsg(m) {
    if (m.t === 'p') this.p[m.k] = m.v;
    else if (m.t === 'on') this.noteOn(m.n, m.v);
    else if (m.t === 'off') this.noteOff(m.n);
    else if (m.t === 'lfo') this.lfoTab = m.tab;
    else if (m.t === 'routes') this.routes = m.routes;
    else if (m.t === 'panic') this.voices.forEach(v => { v.active = v.gate = false; v.env = 0; });
  }

  startVoice(v, note, vel, legato, startPitch) {
    v.note = note; v.vel = vel; v.gate = true; v.order = ++this.counter;
    if (!legato || !v.active) {
      v.pitch = startPitch; v.stage = 1; v.env = 0; v.lfoPh = 0; v.noiseEnv = 1; v.rnd = Math.random();
      for (let u = 0; u < 4; u++) { v.ph1[u] = Math.random(); v.ph2[u] = Math.random(); }
      v.sub = 0;
    }
    v.active = true;
  }
  noteOn(n, vel) {
    const p = this.p, glide = p.glide > 0;
    if (p.mode === 0) {
      let v = this.voices.find(x => !x.active);
      if (!v) v = this.voices.filter(x => !x.gate).sort((a, b) => a.order - b.order)[0] || this.voices.slice().sort((a, b) => a.order - b.order)[0];
      this.startVoice(v, n, vel, false, glide && this.lastNote >= 0 ? this.lastNote : n);
    } else {
      this.held = this.held.filter(x => x !== n); this.held.push(n);
      const v = this.voices[0];
      this.startVoice(v, n, vel, p.mode === 2 && v.active && v.gate, glide && v.active ? v.pitch : n);
    }
    this.lastNote = n;
  }
  noteOff(n) {
    const p = this.p;
    if (p.mode === 0) { for (const v of this.voices) if (v.active && v.gate && v.note === n) { v.gate = false; v.stage = 4; } return; }
    this.held = this.held.filter(x => x !== n);
    const v = this.voices[0];
    if (!v.active || v.note !== n) return;
    if (this.held.length) { const f = this.held[this.held.length - 1]; this.startVoice(v, f, v.vel, p.mode === 2, p.glide > 0 ? v.pitch : f); }
    else { v.gate = false; v.stage = 4; }
  }

  lfoValue(v) {
    const p = this.p;
    if (p.lfoMode === 0) return lookup(this.lfoTab, this.freeLfo);
    if (p.lfoMode === 2) return v.lfoPh >= 1 ? this.lfoTab[LFO_SIZE] : lookup(this.lfoTab, v.lfoPh);
    return lookup(this.lfoTab, v.lfoPh);
  }
  lfoRate() {
    const p = this.p;
    const beats = [32, 16, 8, 4, 3, 2, 4 / 3, 1.5, 1, 2 / 3, 0.75, 0.5, 1 / 3, 0.375, 0.25, 1 / 6, 0.125, 1 / 12, 0.0625][p.lfoDiv] || 1;
    return p.lfoSync ? (p.bpm / 60) / beats : p.lfoHz;
  }

  // modulation offsets for a voice (or null = global from newest voice)
  modFor(v) {
    const out = {};
    for (const r of this.routes) {
      let s = 0;
      if (r.src === 'lfo') s = this.lfoValue(v);
      else if (r.src === 'vel') s = v.vel;
      else if (r.src === 'env') s = v.env;
      else if (r.src === 'rnd') s = v.rnd;
      else if (r.src.startsWith('m')) s = this.p[r.src] || 0;
      if (r.bi) s = s * 2 - 1;
      out[r.tgt] = (out[r.tgt] || 0) + s * r.depth;
    }
    return out;
  }

  renderOsc(i, v, f, nSamp, outL, outR, fmBuf, mod) {
    const p = this.p, pre = 'o' + i, ph = i === 1 ? v.ph1 : v.ph2;
    const level = Math.max(0, Math.min(1, p[pre + 'level'] + (i === 2 ? (mod.level2 || 0) : 0)));
    if (level <= 0) { if (fmBuf) fmBuf.fill(0); return; }
    const type = p[pre + 'type'], coarse = p[pre + 'coarse'] + (i === 1 ? (mod.pitch1 || 0) * 24 : 0);
    const freq = f * 2 ** (coarse / 12);
    const fmAmt = i === 2 ? Math.max(0, Math.min(1, p.fm + (mod.fm || 0))) : 0;
    if (type === 0) {
      const tab = TABLES[p[pre + 'table']] || TABLES[0];
      const pos = Math.max(0, Math.min(1, p[pre + 'pos'] + (mod['pos' + i] || 0)));
      const warp = p[pre + 'warp'], wa = Math.max(0, Math.min(1, p[pre + 'warpAmt'] + (mod['warp' + i] || 0)));
      const uni = p[pre + 'uni'], det = p[pre + 'det'];
      const mip = mipFor(freq * warpBW(warp, wa) * (1 + fmAmt * 4) * 2 ** (det * 0.5 / 12));
      const fp = pos * (FRAMES - 1), fa = Math.min(FRAMES - 1, fp | 0), fb = Math.min(fa + 1, FRAMES - 1), fm = fp - fa;
      const oa = (fa * MIPS + mip) * (N + 1), ob = (fb * MIPS + mip) * (N + 1);
      const norm = level / Math.sqrt(uni);
      for (let u = 0; u < uni; u++) {
        const off = uni === 1 ? 0 : (u / (uni - 1)) * 2 - 1;
        const inc = Math.min(freq * 2 ** (off * det * 0.5 / 12), SR0 * 0.45) / SR0;
        const gl = norm * Math.cos((off * 0.8 + 1) * P / 4) * 1.414, gr = norm * Math.sin((off * 0.8 + 1) * P / 4) * 1.414;
        let q = ph[u];
        for (let k = 0; k < nSamp; k++) {
          let rp = q;
          if (warp === 1) { rp = q + wa * 0.5 * Math.sin(TAU * q); rp -= Math.floor(rp); }
          else if (warp) rp = warpPhase(warp, q, wa);
          let s = 0;
          if (rp >= 0) {
            const x = rp * N, j = x | 0, fr = x - j;
            const a = tab[oa + j] + (tab[oa + j + 1] - tab[oa + j]) * fr;
            const b = tab[ob + j] + (tab[ob + j + 1] - tab[ob + j]) * fr;
            s = a + (b - a) * fm;
          }
          outL[k] += s * gl; outR[k] += s * gr;
          if (fmBuf && u === 0) fmBuf[k] = s;
          const m = fmAmt > 0 && this.fmSrc ? 1 + fmAmt * 8 * this.fmSrc[k] : 1;
          q += inc * m; q -= Math.floor(q);
        }
        ph[u] = q;
      }
    } else {
      const wave = p[pre + 'wave'], subL = p[pre + 'sub'], inc = Math.min(freq, SR0 * 0.45) / SR0;
      let q = ph[0];
      for (let k = 0; k < nSamp; k++) {
        const m = fmAmt > 0 && this.fmSrc ? 1 + fmAmt * 8 * this.fmSrc[k] : 1;
        const dt = Math.max(1e-6, Math.min(0.5, Math.abs(inc * m)));
        let s = vaSample(wave, q, dt) * level;
        if (subL > 0) s += Math.sin(TAU * v.sub) * subL;
        outL[k] += s * 0.707; outR[k] += s * 0.707;
        if (fmBuf) fmBuf[k] = s;
        q += inc * m; q -= Math.floor(q);
        v.sub += inc * 0.5; v.sub -= Math.floor(v.sub);
      }
      ph[0] = q;
    }
  }

  process(inputs, outputs) {
    const out = outputs[0], L = out[0], R = out[1] || out[0], n = L.length, p = this.p;
    L.fill(0); if (R !== L) R.fill(0);
    if (!this.bufL) { this.bufL = new Float32Array(CTRL); this.bufR = new Float32Array(CTRL); this.fmA = new Float32Array(CTRL); this.tmp = new Float32Array(CTRL); this.blk = [new Float32Array(CTRL), new Float32Array(CTRL)]; }
    for (let start = 0; start < n; start += CTRL) {
      const len = Math.min(CTRL, n - start);
      const vL = this.bufL, vR = this.bufR;
      const lfoInc = this.lfoRate() / SR0 * len;
      const active = this.voices.filter(v => v.active).sort((a, b) => a.order - b.order);
      const newest = active[active.length - 1];
      this.globalMod = newest ? this.modFor(newest) : this.modFor(this.voices[0]);
      const blockL = this.blk[0].subarray(0, len), blockR = this.blk[1].subarray(0, len); blockL.fill(0); blockR.fill(0);
      const att = 1 / Math.max(1, p.attack * 0.001 * SR0), dec = (1 - p.sustain) / Math.max(1, p.decay * 0.001 * SR0), rel = 1 / Math.max(1, p.release * 0.001 * SR0);
      const glideCoef = p.glide > 0 ? 1 - Math.exp(-len / (p.glide * 0.001 * SR0)) : 1;
      for (const v of active) {
        v.pitch += (v.note - v.pitch) * glideCoef;
        const f = 440 * 2 ** ((v.pitch - 69) / 12);
        const mod = this.modFor(v);
        vL.fill(0); vR.fill(0);
        this.fmSrc = null;
        this.renderOsc(1, v, f, len, vL, vR, this.fmA, mod);
        this.fmSrc = this.fmA;
        this.renderOsc(2, v, f, len, vL, vR, null, mod);
        const nl = p.noise, nd = p.noiseDecay > 0 ? Math.exp(Math.log(0.001) / (p.noiseDecay * 0.001 * SR0)) : 1;
        for (let k = 0; k < len; k++) {
          if (v.stage === 1) { v.env += att; if (v.env >= 1) { v.env = 1; v.stage = 2; } }
          else if (v.stage === 2) { v.env -= dec; if (v.env <= p.sustain) { v.env = p.sustain; v.stage = 3; } }
          else if (v.stage === 3) v.env = p.sustain;
          else if (v.stage === 4) { v.env -= rel; if (v.env <= 0) { v.env = 0; v.stage = 0; v.active = false; } }
          let nz = 0;
          if (nl > 0) { nz = (Math.random() * 2 - 1) * nl * v.noiseEnv; v.noiseEnv *= nd; }
          const g = v.env * (0.5 + 0.5 * v.vel);
          blockL[k] += (vL[k] + nz) * g; blockR[k] += (vR[k] + nz) * g;
        }
        v.lfoPh += lfoInc;
        if (p.lfoMode === 1) v.lfoPh -= Math.floor(v.lfoPh); else if (p.lfoMode === 2) v.lfoPh = Math.min(v.lfoPh, 1);
      }
      this.freeLfo += lfoInc; this.freeLfo -= Math.floor(this.freeLfo);
      this.scopeHz = newest ? 440 * 2 ** ((newest.pitch - 69) / 12) : 0;
      this.lfoShown = newest ? (p.lfoMode === 0 ? this.freeLfo : Math.min(1, newest.lfoPh)) : this.freeLfo;
      for (const fx of p.order) this.fx(fx, blockL, blockR, len);
      const mg = 10 ** (p.master / 20);
      for (let k = 0; k < len; k++) {
        let l = blockL[k] * mg, r = blockR[k] * mg;
        if (!isFinite(l)) l = 0; if (!isFinite(r)) r = 0;
        l = softClip(l); r = softClip(r);
        L[start + k] = l; if (R !== L) R[start + k] = r;
        this.peak[0] = Math.max(this.peak[0], Math.abs(l)); this.peak[1] = Math.max(this.peak[1], Math.abs(r));
      }
    }
    if (++this.frame % 8 === 0) {
      this.port.postMessage({ t: 'meter', peak: this.peak, hz: this.scopeHz, lfo: this.lfoShown, voices: this.voices.filter(v => v.active).length });
      this.peak = [0, 0];
    }
    return true;
  }

  fx(name, L, R, len) {
    const p = this.p, gm = this.globalMod;
    if (name === 'dist' && p.distOn) {
      const drive = 10 ** ((p.distDrive + (gm.drive || 0) * 36) / 20), mix = p.distMix, mode = p.distMode;
      for (let c = 0; c < 2; c++) {
        const b = c ? R : L;
        for (let k = 0; k < len; k++) {
          const dry = b[k];
          // 2x oversampling: linear upsample, shape both, low-pass, keep every second
          let ySum = 0;
          for (let o = 0; o < 2; o++) {
            const x = (o === 0 ? (this.prevIn[c] + dry) * 0.5 : dry) * drive;
            let y;
            if (mode === 0) y = Math.max(-1, Math.min(1, x));
            else if (mode === 1) y = Math.tanh(x);
            else if (mode === 2) { const t = 0.25 * (x + 1); y = 4 * Math.abs(t - Math.floor(t + 0.5)) - 1; }
            else if (mode === 3) { const lv = 2 ** (Math.max(1, 12 - p.distDrive / 4) - 1); y = Math.round(Math.max(-1, Math.min(1, x)) * lv) / lv; }
            else y = x >= 0 ? 1 - Math.exp(-x) : -0.8 * (1 - Math.exp(x / 0.8));
            this.distLp[c] += 0.6 * (y - this.distLp[c]);
            ySum += this.distLp[c];
          }
          this.prevIn[c] = dry;
          const y = ySum * 0.5;
          const dc = y - this.dcx[c] + 0.995 * this.dcy[c]; this.dcx[c] = y; this.dcy[c] = dc;
          b[k] = dry + (dc * 0.5 - dry) * mix;
        }
      }
    } else if (name === 'filter' && p.fltOn) {
      const nc = Math.max(0, Math.min(1, Math.log(p.cutoff / 20) / Math.log(1000) + (gm.cutoff || 0)));
      const fc = 20 * 1000 ** nc, res = Math.max(0, Math.min(1, p.res + (gm.res || 0)));
      const k = 2 * (1 - 0.995 * res), drv = 1 + p.fltDrive * 9, comp = 1 / Math.tanh(drv), two = p.fltMode >= 4;
      for (let c = 0; c < 2; c++) {
        const b = c ? R : L, s = this.fl[c], s2 = this.fl2[c];
        s.set(fc, two ? Math.max(0.4, k) : k); s2.set(fc, Math.max(0.4, k));
        for (let i = 0; i < len; i++) {
          const x = p.fltDrive > 0 ? Math.tanh(b[i] * drv) * comp : b[i];
          s.run(x);
          let y = [s.lp, s.hp, s.bp, s.lp + s.hp][p.fltMode] ;
          if (p.fltMode === 4) { s2.run(s.lp); y = s2.lp; }
          if (p.fltMode === 5) { s2.run(s.hp); y = s2.hp; }
          b[i] = y;
        }
      }
    } else if (name === 'comb' && p.combOn) {
      const nf = Math.max(0, Math.min(1, Math.log(p.combFreq / 20) / Math.log(250) + (gm.combFreq || 0)));
      const freq = 20 * 250 ** nf, fb = Math.max(0, Math.min(0.99, p.combFb + (gm.combFb || 0)));
      const size = this.combBuf[0].length, d = Math.min(size - 4, SR0 / freq);
      for (let i = 0; i < len; i++) {
        let rp = this.combW - d; if (rp < 0) rp += size;
        const j = rp | 0, f = rp - j, j1 = (j + 1) % size;
        for (let c = 0; c < 2; c++) {
          const b = c ? R : L, buf = this.combBuf[c];
          const del = buf[j] + (buf[j1] - buf[j]) * f;
          this.combDamp[c] = del + (this.combDamp[c] - del) * 0.2;
          const fed = b[i] + fb * this.combDamp[c];
          buf[this.combW] = Math.max(-4, Math.min(4, fed));
          b[i] = b[i] + (fed * (1 - fb * 0.6) - b[i]) * p.combMix;
        }
        this.combW = (this.combW + 1) % size;
      }
    } else if (name === 'ott' && p.ottOn && p.ott > 0) {
      const dT = [-18, -16, -20], uT = [-40.8, -41.8, -40.8], at = [4.8, 2.2, 1.4], rl = [282, 282, 132];
      for (let c = 0; c < 2; c++) { this.xo[c][0].set(88, 1.414); this.xo[c][1].set(88, 1.414); this.xo[c][2].set(2500, 1.414); this.xo[c][3].set(2500, 1.414); }
      for (let i = 0; i < len; i++) {
        const bands = [[0, 0, 0], [0, 0, 0]], pk = [0, 0, 0];
        for (let c = 0; c < 2; c++) {
          const b = c ? R : L, x = this.xo[c];
          x[0].run(b[i]); x[1].run(x[0].lp); const lo = x[1].lp;
          const up = b[i] - lo; x[2].run(up); x[3].run(x[2].lp); const mid = x[3].lp, hi = up - mid;
          bands[c] = [lo, mid, hi];
          for (let q = 0; q < 3; q++) pk[q] = Math.max(pk[q], Math.abs(bands[c][q]));
        }
        const g = [0, 0, 0];
        for (let q = 0; q < 3; q++) {
          const lv = pk[q] > 1e-5 ? 20 * Math.log10(pk[q]) : -100;
          // peak detector: instant attack (no upward-gain spike on note onsets), timed release
          if (lv > this.ottEnv[q]) this.ottEnv[q] = lv + (this.ottEnv[q] - lv) * Math.exp(-1 / (at[q] * 0.0001 * SR0));
          else this.ottEnv[q] = lv + (this.ottEnv[q] - lv) * Math.exp(-1 / (rl[q] * 0.001 * SR0));
          const e = this.ottEnv[q];
          let db = 0;
          if (e > dT[q]) db -= (e - dT[q]) * (1 - 1 / 6);
          else if (e < uT[q] && e > -90) db += Math.min(30, (uT[q] - e) * (1 - 1 / 4.17));
          g[q] = 10 ** ((db + 10) * p.ott / 20);
        }
        L[i] = bands[0][0] * g[0] + bands[0][1] * g[1] + bands[0][2] * g[2];
        R[i] = bands[1][0] * g[0] + bands[1][1] * g[1] + bands[1][2] * g[2];
      }
    } else if (name === 'delay' && p.dlyOn && p.dlyMix > 0) {
      const beats = [32, 16, 8, 4, 3, 2, 4 / 3, 1.5, 1, 2 / 3, 0.75, 0.5, 1 / 3, 0.375, 0.25, 1 / 6, 0.125, 1 / 12, 0.0625][p.dlyDiv] || 0.5;
      const size = this.dly[0].length, target = Math.min(size - 4, beats * 60 / p.bpm * SR0);
      if (this.dlyCur < 0) this.dlyCur = target;
      for (let i = 0; i < len; i++) {
        this.dlyCur += (target - this.dlyCur) * 0.0015;
        let rp = this.dlyW - this.dlyCur; if (rp < 0) rp += size;
        const j = rp | 0, f = rp - j, j1 = (j + 1) % size;
        const d = [0, 1].map(c => { const raw = this.dly[c][j] + (this.dly[c][j1] - this.dly[c][j]) * f; this.dlyDamp[c] = raw + (this.dlyDamp[c] - raw) * 0.3; return this.dlyDamp[c]; });
        this.dly[0][this.dlyW] = 0.5 * (L[i] + R[i]) + d[1] * p.dlyFb;
        this.dly[1][this.dlyW] = d[0] * p.dlyFb;
        L[i] += d[0] * p.dlyMix; R[i] += d[1] * p.dlyMix;
        this.dlyW = (this.dlyW + 1) % size;
      }
    } else if (name === 'reverb' && p.rvbOn && p.rvbMix > 0) {
      const scale = 0.5 + p.rvbSize, decay = 0.5 + p.rvbSize * 6;
      for (let i = 0; i < len; i++) {
        let x = 0.5 * (L[i] + R[i]);
        for (const a of this.ap) { const sz = a.buf.length, r = (a.w + 1) % sz, d = a.buf[r], v = x + 0.6 * d; a.buf[a.w] = v; x = d - 0.6 * v; a.w = r; }
        const outs = new Array(8); let sum = 0;
        for (let l = 0; l < 8; l++) {
          const ln = this.rv[l], sz = ln.buf.length, dl = Math.min(sz - 4, ln.len * scale);
          let rp = ln.w - dl; if (rp < 0) rp += sz;
          const y = ln.buf[rp | 0];
          ln.damp = y + (ln.damp - y) * 0.35;
          outs[l] = ln.damp * 10 ** (-3 * dl / (decay * SR0));
          sum += outs[l];
        }
        const h = sum * 0.25;
        for (let l = 0; l < 8; l++) { const ln = this.rv[l]; ln.buf[ln.w] = outs[l] - h + x * (l % 2 ? -0.35 : 0.35); ln.w = (ln.w + 1) % ln.buf.length; }
        const wl = (outs[0] + outs[2] + outs[4] + outs[6]) * 0.5, wr = (outs[1] + outs[3] + outs[5] + outs[7]) * 0.5;
        L[i] = L[i] * (1 - p.rvbMix) + wl * p.rvbMix; R[i] = R[i] * (1 - p.rvbMix) + wr * p.rvbMix;
      }
    }
  }
}

if (typeof registerProcessor !== 'undefined') registerProcessor('grim-amp', GrimProcessor);
if (typeof module !== 'undefined') module.exports = { GrimProcessor, TABLES };
