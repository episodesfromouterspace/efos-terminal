
/* ---------- WAVETABLE / WT DRUM: WAV files as tables (Lef 20 nov) ----------
 * File work only here, in the UI process (Schwung rule); the DSP gets finished frames (move/dsp/efos_plugin.c wtb / wtd / wte / wtx).
 *  - At start the whole list is read: first the Wavetables folder, then every other WAV of the Samples folder (subfolders too).
 *  - A table is loaded only when a track picks it (RAM): into a free core slot (4..18) and a free part of the core's 1024-frame pool;
 *    when there is no room, the table that was used longest ago and that no track uses goes.
 *  - Frames are 2048 samples (Serum); a 'clm ' chunk (<!>N) gives another frame size, each frame is then resampled to 2048.
 *    Shorter than 2048 (or up to 4096 and not a multiple of 2048) = a single cycle, resampled to one frame of 2048. At most 256 frames.
 *  - Until a table is in the core, the track plays SIN>SAW. */
const WT_DIR = SM_LIB + '/Wavetables', WT_FN = 2048, WT_POOL = 1024, WT_MAXFR = 256, WT_WAIT = 300;
/* have: name -> {slot, off, frames, used}; req: name -> time it was asked for. A table loads only when a track still uses it
   WT_WAIT ms after it was asked for, so turning TBL past names loads nothing on the way (Lef 20 nov) */
const _wt = { path: new Map(), have: new Map(), req: new Map(), job: null, listed: false, bad: new Set() };
function _wtList() {
  const out = [], seen = new Set();
  const add = (name, path) => { let n = name, k = 2; while (seen.has(n) || WT_BUILT.includes(n) || n === WT_BUF) n = name.slice(0, 17) + '~' + k++; seen.add(n); out.push(n); _wt.path.set(n, path); };
  const walk = (dir, depth, skip) => {
    if (out.length >= 2000) return;
    let names = []; try { const [l, err] = _os.readdir(dir); if (!err) names = l; } catch (e) {}
    names = names.filter(n => n && n[0] !== '.').sort((x, y) => x.toLowerCase() < y.toLowerCase() ? -1 : 1);
    for (const n of names) if (/\.wav$/i.test(n) && out.length < 2000) add(_smName(n), dir + '/' + n);
    if (depth < 4) for (const n of names) if (!/\.wav$/i.test(n) && dir + '/' + n !== skip && _isDir(dir + '/' + n)) walk(dir + '/' + n, depth + 1, skip);
  };
  walk(WT_DIR, 0, null);                 /* the Wavetables folder first */
  walk(SM_LIB, 0, WT_DIR);               /* then any WAV of the Samples folder (Lef 20 nov) */
  return out;
}
/* the frame size from Serum's 'clm ' chunk ("<!>2048 ..."), or 0 */
function _wtClm(d) {
  const tag = o => String.fromCharCode(d.getUint8(o), d.getUint8(o + 1), d.getUint8(o + 2), d.getUint8(o + 3));
  let o = 12;
  while (o + 8 <= d.byteLength) {
    const id = tag(o), n = d.getUint32(o + 4, true), b = o + 8;
    if (id === 'clm ') { let s = ''; for (let i = 0; i < Math.min(n, 32) && b + i < d.byteLength; i++) s += String.fromCharCode(d.getUint8(b + i)); const m = /<!>\s*(\d+)/.exec(s); return m ? +m[1] : 0; }
    if (id === 'data') return 0;
    o = b + n + (n & 1);
  }
  return 0;
}
/* a WAV -> Int16Array of frames x 2048, or null */
function _wtFrames(path) {
  const d = _readFile(path), w = d && _decodeWav(d); if (!w || w.pcm.length < 16) return null;
  const x = w.pcm, L = x.length, clm = _wtClm(d);
  let fs = clm >= 16 && clm <= 65536 ? clm : WT_FN, nf;
  if (!clm && (L < WT_FN || (L <= 2 * WT_FN && L % WT_FN))) { fs = L; nf = 1; }   /* a single cycle */
  else nf = Math.min(WT_MAXFR, Math.floor(L / fs));
  if (nf < 1) { fs = L; nf = 1; }
  const out = new Int16Array(nf * WT_FN);
  for (let f = 0; f < nf; f++) {
    const b = f * fs;
    if (fs === WT_FN) { out.set(x.subarray(b, b + WT_FN), f * WT_FN); continue; }
    for (let i = 0; i < WT_FN; i++) { const q = i * fs / WT_FN, k = Math.floor(q), u = q - k, a = x[b + k], c = x[b + (k + 1) % fs]; out[f * WT_FN + i] = Math.round(a + (c - a) * u); }
  }
  return { pcm: out, frames: nf };
}
const _wtInUse = () => { const s = new Set(); try { tracks.forEach(t => { if (wtE(t)) wtn(t).forEach(n => s.add(n)); }); } catch (e) {} return s; };
/* a free slot and a free part of the pool for n frames; evicts tables no track uses, the oldest first */
function _wtPlace(n) {
  const use = _wtInUse();
  for (;;) {
    const taken = [..._wt.have.values()], slots = new Set(taken.map(h => h.slot));
    let slot = -1; for (let s = 4; s < WT_SLOTS - 1; s++) if (!slots.has(s)) { slot = s; break; }
    let off = -1;
    if (slot >= 0) { const r = taken.map(h => [h.off, h.off + h.frames]).sort((a, b) => a[0] - b[0]); let p = 0;
      for (const [a, b] of r) { if (a - p >= n) break; p = Math.max(p, b); } if (WT_POOL - p >= n) off = p; }
    if (slot >= 0 && off >= 0) return { slot, off };
    let old = null; for (const [k, h] of _wt.have) if (!use.has(k) && (!old || h.used < _wt.have.get(old).used)) old = k;
    if (!old) return null;
    _smSet('wtx', String(_wt.have.get(old).slot)); _wt.have.delete(old);
  }
}
function _wtListOnce() { if (!_wt.listed) { _wt.listed = true; _safe('wt list', () => { wtFiles = _wtList(); _smLog(wtFiles.length + ' wavetable files'); }); } }
function _wtJob() {
  _wtListOnce();
  let J = _wt.job;
  if (J && !_wtInUse().has(J.name)) { _wt.job = J = null; }   /* no track wants it any more: stop, its slot stays free */
  if (!J) {
    const use = _wtInUse(), now = Date.now(); let name = null;
    for (const [n, at] of _wt.req) {
      if (!use.has(n) || _wt.have.has(n) || _wt.bad.has(n)) { _wt.req.delete(n); continue; }
      if (now - at >= WT_WAIT) { name = n; break; }
    }
    if (!name) return;
    _wt.req.delete(name);
    const path = _wt.path.get(name), w = path && _wtFrames(path);
    if (!w) { _wt.bad.add(name); toast('NOT A WAV EFOS CAN READ', 2000); return; }
    const at = _wtPlace(w.frames);
    if (!at) { _wt.bad.add(name); toast('WAVETABLE MEMORY FULL', 2500); return; }
    _wt.job = { name, pcm: w.pcm, frames: w.frames, slot: at.slot, off: at.off, pos: 0, begun: _smSet('wtb', `${at.slot} ${w.frames} ${at.off}`) };
    return;
  }
  if (!J.begun) { J.begun = _smSet('wtb', `${J.slot} ${J.frames} ${J.off}`); return; }
  const u8 = new Uint8Array(J.pcm.buffer, J.pcm.byteOffset, J.pcm.byteLength);
  for (let k = 0; k < 4 && J.pos < J.pcm.length; k++) {
    const n = Math.min(SM_CHUNK, J.pcm.length - J.pos);
    if (!_smSet('wtd', J.pos + ' ' + _b64enc(u8, J.pos * 2, (J.pos + n) * 2))) return;
    J.pos += n;
  }
  if (J.pos < J.pcm.length) return;
  if (!_smSet('wte', '1')) return;
  _wt.have.set(J.name, { slot: J.slot, off: J.off, frames: J.frames, used: Date.now() });
  _wt.job = null; sync();
}
const _wtSlotBase = wtSlotFor;
wtSlotFor = n => {
  if (WT_BUILT.includes(n) || n === WT_BUF) return _wtSlotBase(n);
  const h = _wt.have.get(n); if (h) { h.used = Date.now(); return h.slot; }
  if (_wt.path.has(n) && !_wt.bad.has(n) && !_wt.req.has(n) && !(_wt.job && _wt.job.name === n)) _wt.req.set(n, Date.now());
  return 0;
};
/* for LOAD.A / LOAD.B: the path of a table under the Samples folder, the list name of a file (added when it is past the first 2000),
   and "load this one now" */
globalThis.efosWt = {
  pathOf(n) { _wtListOnce(); const p = _wt.path.get(n); return p && p.startsWith(SM_LIB + '/') ? p.slice(SM_LIB.length + 1) : null; },
  nameOf(rel) {
    _wtListOnce(); const full = SM_LIB + '/' + rel;
    for (const [k, p] of _wt.path) if (p === full) return k;
    const base = _smName(rel.split('/').pop()); let n = base, k = 2;
    while (_wt.path.has(n) || WT_BUILT.includes(n) || n === WT_BUF) n = base.slice(0, 17) + '~' + k++;
    _wt.path.set(n, full); wtFiles.push(n); return n;
  },
  moved(a, b) {   /* a file in Recordings was renamed: the list shows the new name, a track on the old name keeps playing it */
    _wtListOnce(); const fa = SM_LIB + '/' + a, fb = SM_LIB + '/' + b;
    for (const [k, p] of _wt.path) if (p === fa) { _wt.path.set(k, fb); const i = wtFiles.indexOf(k); if (i >= 0) wtFiles.splice(i, 1); }
    const base = _smName(b.split('/').pop()); let n = base, k = 2;
    while (_wt.path.has(n) || WT_BUILT.includes(n) || n === WT_BUF) n = base.slice(0, 17) + '~' + k++;
    _wt.path.set(n, fb); wtFiles.push(n);
  },
  gone(rel) { _wtListOnce(); const f = SM_LIB + '/' + rel; for (const [k, p] of _wt.path) if (p === f) { const i = wtFiles.indexOf(k); if (i >= 0) wtFiles.splice(i, 1); } },
  now(n) { if (!_wt.have.has(n) && !(_wt.job && _wt.job.name === n)) { _wt.bad.delete(n); _wt.req.set(n, 0); } },
};
const _tickWt = globalThis.tick;
globalThis.tick = function () { _tickWt(); if (!_sm.job) _safe('wavetable', _wtJob); };
