/* ---------- the Move layer: pads, knobs and buttons in, LEDs, screen and sound out ---------- */
function sync() { _syncDirty = true; }          /* the web app syncs after every change; here once per tick */

/* Move palette (Schwung constants): bright hue h = 1..25, dark = 63 + 2h, very dark = 64 + 2h */
const _HUE = { 'var(--track-1)': 2, 'var(--track-2)': 3, 'var(--track-3)': 7, 'var(--track-4)': 11, 'var(--track-5)': 14, 'var(--track-6)': 17, 'var(--track-7)': 19, 'var(--track-8)': 23, 'var(--rec)': 1, 'var(--snd4)': 9, 'var(--snd4c)': 5, 'var(--v1a)': 3, 'var(--v1b)': 4, 'var(--v2a)': 11, 'var(--v2b)': 13, 'var(--fillp)': 23 };   /* TRIGGERS row 2: VAR.1 + V1.INT, VAR.2 + V2.INT, FILL (Lef 25 nov) */   /* send pad 4: own colour, another when not the default (Lef 19 nov) */
const WHITE = 120, LGREY = 118, DGREY = 119, VDGREY = 124, BLACK = 0;
function _padCol(bg, op, extra) {
  if (!bg || bg === 'var(--raised)') return BLACK;
  op = op === '' || op == null ? 1 : +op;
  if (bg === 'var(--lit)') return op >= 0.6 ? WHITE : LGREY;
  if (bg === 'var(--ink-muted)') return op >= 0.9 ? LGREY : op >= 0.4 ? DGREY : VDGREY;
  const h = _HUE[bg]; if (!h) return op >= 0.6 ? LGREY : DGREY;
  if (extra === 'sel' || op >= 0.95) return h;
  return op >= 0.4 ? 63 + 2 * h : 64 + 2 * h;
}
/* LED state is sent on change, a few per tick, so the Move's MIDI buffer never overflows */
const _ledWant = new Map(), _ledHave = new Map();
function _led(kind, id, v) { _ledWant.set(kind + id, [kind, id, v]); }
function _ledFlush(max) {
  let n = 0;
  for (const [k, w] of _ledWant) {
    if (_ledHave.get(k) === w[2]) continue;
    try { move_midi_internal_send([w[0] === 'n' ? 0x09 : 0x0b, w[0] === 'n' ? 0x90 : 0xb0, w[1], w[2]]); } catch (e) {}
    _ledHave.set(k, w[2]); if (++n >= max) break;
  }
}
const _BTN = { CAP: 52, REC: 118, LOOP: 58, MUTE: 88, DEL: 119, COPY: 60, UNDO: 56, SHIFT: 49, BACK: 51, MENU: 50, PLAY: 85, RECB: 86, PREV: 62, NEXT: 63, PLUS: 55, MINUS: 54 };
const _CC2BTN = {}; for (const k in _BTN) _CC2BTN[_BTN[k]] = k;
const _RGB_BTN = new Set([118, 85, 86]);
function _leds() {
  const blink = Date.now() % 500 < 250;
  pads.forEach((row, r) => row.forEach((b, c) => {
    const s = b.style; let v = _padCol(s.background, s.opacity, s.outline ? 'sel' : '');
    if (r === 0 && s.outline && v !== BLACK && !_nosel) v = s.background === 'var(--lit)' ? (_HUE[TC(c)] || WHITE) : WHITE;   /* row 1: the selected track white, its own colour on a hit (Lef 13 / 22 nov) */
    if (r === 0 && +s.opacity < 0.4 && !b.cls.has('soloff')) v = s.outline && !_nosel ? LGREY : VDGREY;  /* row 1: a muted track dim grey, whether it has notes or not; the selected one light grey (1.0.8, Lef: a selected track must show, on or off) */
    if (b.cls.has('blink') && !blink) v = BLACK;
    if (b.cls.has('soloff') && !blink) v = r === 0 ? 64 + 2 * (_HUE[TC(c)] || 1) : v;
    _led('n', 68 + (3 - r) * 8 + c, v);
  }));
  steps.forEach((b, i) => {
    const s = b.style, op = s.opacity === '' || s.opacity == null ? 1 : +s.opacity, tc = s['--tc'];
    let v = BLACK;
    if (b.cls.has('head')) v = WHITE;
    else if (b.cls.has('st')) v = _padCol(tc, op);
    else if (op >= 0.9 && tc && tc !== 'var(--lit)') v = VDGREY;
    _led('n', 16 + i, v);
  });
  for (const k in _BTN) { const b = fn[k]; if (!b) continue; const on = b.cls.has('on') || b.cls.has('held');
    _led('c', _BTN[k], _RGB_BTN.has(_BTN[k]) ? (on ? (k === 'PLAY' ? (ui.bpmOn && ui.playing ? WHITE : 11) : k === 'REC' || k === 'RECB' ? 1 : WHITE) : VDGREY) : (on ? 0x7c : 0x10)); }
  pills.forEach((b, i) => _led('c', 43 - i, b.cls.has('on') ? WHITE : VDGREY));
  leds.forEach((b, i) => _led('c', 71 + i, b.cls.has('rec') ? (blink ? WHITE : BLACK) : b.cls.has('on') ? WHITE : BLACK));   /* REC recording: blinks; modulation: steady */
}

/* ---------- no track selected (Lef 18 nov): a pad without a function takes the selection away. The white light goes out,
   the screen shows ---- for the track, and the knobs do nothing; only a SHIFT turn of a knob that sets all tracks works.
   A track pad (row 1) selects again. */
let _nosel = false;
const _padSig = () => { try { return snapAll() + '|' + ui.toast + '|' + ui.toastT + '|' + ui.menu + '|' + ui.cat + '|' + ui.cp + '|' + ui.repeat + '|' + ui.smr + '|' + ui.sel + '|' + ui.fwt + '|' + ui.fdir + '|' + JSON.stringify(ui.pv || null); } catch (e) { return String(Math.random()); } };
{ const turn0 = turn; turn = function (k, d) {
    if (_nosel && typeof k === 'number') { const s = kSpec(k), len = s && s.src && s.src[0] === 'track' && s.src[1] === 1 && s.src[2] === 6;
      if (!(ui.shift && s && (s.all || len) && !s.own)) return; }
    return turn0(k, d); }; }
{ const header0 = header; header = function (l, r) { if (_nosel && !ui.menu) l = String(l).replace(/^T\d\b/, '----'); return header0(l, r); }; }

/* ---------- input ---------- */
const _held = new Set();
function _press(b, down) { if (!b) return; if (down) b.fire('pointerdown'); else { b.fire('pointerup'); b.fire('click'); } }
function _knobTouch(k, on) {
  if (on) { ui.touched = k; ui.held = k; ui.heldM = heldMacro(k);
    if (ui.layer === 'track' && page().key === 'mod' && typeof k === 'number') { if (ui.shift && k >= 5) ui.modEnv = true; else { ui.modEnv = false; ui.modSrc = k >> 1; } }
    ui.toast = null; touchT = Infinity; render(); }
  else { ui.held = null; ui.heldM = null; touchT = performance.now(); if (ui.dp) destNow(); render(); }   /* a destination you turned to: let go = picked at once */
}
const _rel = v => v < 64 ? v : v - 128;
globalThis.onMidiMessageInternal = function (d) { _safe('input', () => _input(d)); };
function _input(d) {
  const st = d[0] & 0xf0, a = d[1], v = d[2];
  /* only a real action wakes the screensaver: a pad, step or button going down, or a turn; touches, releases and pressure don't */
  const real = (st === 0x90 && v > 0 && a >= 10) || (st === 0xb0 && ((a >= 71 && a <= 79) || a === 14 ? _rel(v) !== 0 : v >= 64));
  if (ui.saver) { if (real) { ui.lastIn = performance.now(); saverWake(); } return; }
  if (real || st === 0x90 || st === 0x80) ui.lastIn = performance.now();
  if (st === 0x90 || st === 0x80) {
    const on = st === 0x90 && v > 0;
    if (a >= 68 && a <= 99) { const i = a - 68, r = 3 - (i >> 3), c = i & 7, b = pads[r][c];
      if (r === 0) { if (on) _nosel = false; _press(b, on); return; }
      if (on) { ui.padVel = Math.max(1, v) / 127; const sig = _padSig(); _press(b, true); b._sig = sig; b._chg = _padSig() !== sig; }
      else { _press(b, false); if (b._sig != null && !b._chg && !ui.shift && _padSig() === b._sig) { _nosel = true; render(); } b._sig = null; }   /* a pad without a function: no track selected (Lef 18 nov) */
    }
    else if (a >= 16 && a <= 31) { const b = steps[a - 16]; if (on) b.fire('pointerdown'); else { b.fire('pointerup'); b.fire('click'); } }
    else if (a <= 7) _knobTouch(a, on && v >= 64);
    else if (a === 8) { if (on && v >= 1 && ui.shift) tapTempo(); }   /* master volume touch: SHIFT + touch = TAP TEMPO (1.0.28) */
    else if (a === 9 && !on) {}      /* jog touch */
    return;
  }
  if (st === 0xb0) {
    if (a >= 71 && a <= 78) { const dd = _rel(v); if (dd) turn(a - 71, dd); return; }
    if (a === 79) { const dd = _rel(v); if (dd) { volume = Math.max(0, Math.min(127, volume + dd)); _grp('V', 'V ' + _f(volume / 127)); ui.touched = 'vol'; touchT = performance.now(); _volDraw = true; } return; }   /* VOLUME: straight to the DSP, drawn once per tick (fast turns no longer queue up) */
    if (a === 14) { const dd = _rel(v); if (dd) turn('jog', dd); return; }
    if (a === 3) { if (v < 64) return; if (ui.delHeld && !ui.menu) jogPress(); else if (ui.menu) jogPress();   /* DEL + jog press = TEMPO LOCK (1.0.39) */ else if (ui.capHeld) capOpen(); else if (condOk()) condOpen(); else {   /* a held step: TRIG CONDITIONS (Lef 29 nov) */ _press(fn.MENU, true); _press(fn.MENU, false); if (ui.menu === 'main') { const e = MENU_ITEMS.indexOf('ENGINE'); if (e >= 0) { ui.mi = e; jogPress(); } } } return; }   /* jog press: in a menu = choose, else straight to MENU > ENGINE of the selected track (Lef 13 nov) */
    if (a >= 40 && a <= 43) { if (v >= 64) _press(pills[43 - a], true); else _press(pills[43 - a], false); return; }
    if (a === 51) {                  /* Back: closes EFOS's own menu step by step; no menu open = park EFOS (Shift + Back = quit, by the host) */
      if (v < 64) return;
      if (ui.menu || ui.loop) { fn.BACK.click(); return; }   /* < stops the PRESET LOOPER first (Lef 19 nov) */
      try { if (typeof host_suspend_overtake === 'function') host_suspend_overtake(); } catch (e) {}
      return;
    }
    const k = _CC2BTN[a]; if (k) { const on = v >= 64; if (on === _held.has(a)) return; if (on) _held.add(a); else _held.delete(a); _press(fn[k], on); }
  }
}
/* MIDI CONTROLLER on USB-A (Lef 19 nov): MENU > MIDI > CONTROLLER. CC and notes go to ctlMidi(); SysEx comes in pieces
   and is put back together (F0 .. F7), only to hear the E16's ACK on ENTER REMOTE MODE (Schwung docs/E16_REMOTE.md) */
let _sx = null;
const _E16_ACK = [0xf0, 0x00, 0x21, 0x5b, 0x02, 0x01, 0x06, 0x53];
function _sxByte(b) {
  if (b === 0xf0) { _sx = [b]; return; }
  if (!_sx) return;
  if (b === 0xf7) { const m = _sx; _sx = null; if (m.length >= 8 && _E16_ACK.every((x, i) => m[i] === x)) { if (!ui.ctlE16) { ui.ctlE16 = true; toast('E16 CONNECTED', 1500); } _ctlSeen = Date.now(); } return; }
  if (b >= 0x80) { _sx = null; return; }
  if (_sx.length < 64) _sx.push(b);
}
/* TEST (Lef 6 dec): Schwung may call another name for USB-A MIDI: count calls of plausible names (MENU > VERSION > POWER TEST lists them) */
const _ALT = ['onMidiMessage', 'onMidiIn', 'onMidi', 'onExternalMidi', 'onUsbMidi', 'onMidiMessageUsb', 'onMidiMessageAny'], _altN = {};
_ALT.forEach(n => { if (typeof globalThis[n] !== 'function') globalThis[n] = function (d) { _altN[n] = (_altN[n] || 0) + 1; try { if (d && d.length) monRaw(d); } catch (e) {} }; });
globalThis.onMidiMessageExternal = function (d) { _safe('midi ext', () => {
  if (!d || !d.length) return;
  monRaw(d);                                                /* the MIDI IN monitor shows what arrives, parsed or not */
  if (d.length === 4 && d[0] < 16 && d[1] >= 0x80) d = [d[1], d[2], d[3]];   /* a USB-MIDI packet (cable / code index first): the plain message */
  const s = d[0];
  if (s === 0xf0 || (_sx && s < 0x80) || (_sx && s === 0xf7)) { for (let i = 0; i < d.length; i++) { if (d[i] >= 0xf8) continue; _sxByte(d[i]); } return; }
  monPush(s, d[1] | 0, d[2] | 0);                           /* the MIDI IN monitor in MENU > MIDI */
  if (s >= 0xf0) return;                                    /* clock and the like: the DSP reads them */
  _sx = null; ctlMidi(s, d[1] | 0, d[2] | 0);
}); };
/* the handshake: DEVICE AUTO or E16 asks every 2 s while nothing answers, every 10 s once it did (a pulled cable = SEARCHING again) */
let _ctlAsk = 0, _ctlSeen = 0;
function _ctlHand() {
  const C = ctlSet(), now = Date.now();
  if (!(C.dev === 0 || C.dev === 2)) { ui.ctlE16 = false; return; }
  if (ui.ctlE16 && now - _ctlSeen > 25000) ui.ctlE16 = false;
  if (now - _ctlAsk < (ui.ctlE16 ? 10000 : 2000)) return;
  _ctlAsk = now;
  if (typeof move_midi_external_send === 'function') move_midi_external_send([0x04, 0xf0, 0x00, 0x21, 0x04, 0x5b, 0x02, 0x01, 0x07, 0x06, 0x55, 0xf7]);
}

/* ---------- the loop ---------- */
let _mis = 0, _wT = 0, _n = 0, _last = { g: -2, k: '' }, _lastSave = 0, _cpuT = 0, _batT = -1e9;
/* Battery: Linux power_supply, the first supply of type Battery with a capacity. None found: null (no battery on the screen). */
function _rd(f) { try { const h = _std.open(f, 'r'); if (!h) return null; const t = h.readAsString(); h.close(); return String(t).trim(); } catch (e) { return null; } }
/* the battery from what Move itself passes on (host_get_move_info), if it has a field for it: a level 0..1 or 0..100 */
function _moveBat() {
  const i = _moveInfo(); if (!i) return null; let p = null, chg = false;
  for (const k in i) { const v = i[k];
    if (/charg/i.test(k)) { if (v === true || v === 1 || /^(charging|full|1|true)$/i.test(String(v))) chg = true; continue; }
    if (/bat/i.test(k) && !/charg|volt|temp|health/i.test(k) && typeof v === 'number' && isFinite(v) && v >= 0) p = v <= 1 && !/percent/i.test(k) ? Math.round(v * 100) : Math.round(Math.min(100, v)); }
  return p == null ? null : { p, chg };
}
function _battery() {
  { const m = _moveBat(); if (m) return m; }
  const D = '/sys/class/power_supply'; let l = null; try { l = _os.readdir(D)[0]; } catch (e) {} if (!l) return null;
  let best = null;
  for (const n of l) { if (n[0] === '.') continue; const c = _rd(D + '/' + n + '/capacity'); if (c == null || isNaN(+c)) continue;
    const ty = _rd(D + '/' + n + '/type'), st = _rd(D + '/' + n + '/status') || '';
    const b = { p: Math.max(0, Math.min(100, Math.round(+c))), chg: /^(charging|full)$/i.test(st) };
    if (ty === 'Battery') return b; if (!best) best = b; }
  if (!best) for (const n of l) { if (n[0] === '.') continue; if (_rd(D + '/' + n + '/online') === '1' && /mains|usb|ac/i.test(_rd(D + '/' + n + '/type') || '')) return { p: null, chg: false, ac: true }; }   /* no battery level, but the adapter is in */
  return best;
}
/* MENU > VERSION (test, Lef 19 nov): which power / battery files does this Move have? Rows of [name, value] */
/* MONITOR: share of the audio time per part, since the last second; also written to monitor.txt for sending */
globalThis.efosMonitor = function () {
  let r = null; try { r = host_module_get_param('prof'); } catch (e) {} if (!r) return null;
  const a = String(r).trim().split(/\s+/).map(Number); if (a.length < 30 || !(a[1] > 0)) return null;
  const P = _last.prof, cur = a.slice(1); _last.prof = cur; if (!P || cur[0] <= P[0]) return [['MEASURING', '...']];
  const d = cur.map((v, i) => v - P[i]), blocks = d[0], avail = blocks * 128 / 44100 * a[0], pc = x => (x / avail * 100);
  const L = []; for (let i = 0; i < 8; i++) { const e = ENGINES[tracks[i].eng] || '?'; L.push(['T' + (i + 1) + ' ' + e, pc(d[1 + i * 3])], ['T' + (i + 1) + ' FX', pc(d[2 + i * 3])], ['T' + (i + 1) + ' STRIP/STUT', pc(d[3 + i * 3])]); }
  L.push(['MASTER FX', pc(d[25])], ['SENDS A+B', pc(d[26])], ['COMP', pc(d[27])]);
  const tot = pc(d[28]), sum = L.reduce((x, y) => x + y[1], 0); L.push(['SEQ/OTHER', Math.max(0, tot - sum)]);
  L.sort((x, y) => y[1] - x[1]);
  const R = [['AUDIO LOAD', tot.toFixed(1) + '%']].concat(L.map(x => [x[0], x[1].toFixed(1) + '%']));
  try { host_ensure_dir(EFOS_DIR); host_write_file(EFOS_DIR + '/monitor.txt', 'EFOS MONITOR ' + (typeof EFOS_VERSION === 'string' ? EFOS_VERSION : '') + '\n' + R.map(x => x[0] + '\t' + x[1]).join('\n') + '\n'); } catch (e) {}
  return R;
};
globalThis.efosPower = function () {
  const R = [], ls = d => { try { const r = _os.readdir(d); return r && r[0] ? r[0].filter(n => n[0] !== '.').sort() : null; } catch (e) { return null; } }, U = v => String(v == null ? '-' : v).toUpperCase().slice(0, 14);
  const D = '/sys/class/power_supply', ps = ls(D);
  if (!ps) R.push(['POWER_SUPPLY', 'NO FOLDER']); else if (!ps.length) R.push(['POWER_SUPPLY', 'EMPTY']);
  else for (const n of ps) { R.push([U(n), '']); for (const f of ['type', 'online', 'status', 'capacity', 'voltage_now', 'present']) { const v = _rd(D + '/' + n + '/' + f); if (v != null) R.push([' ' + U(f), U(v)]); } }
  for (const h of ls('/sys/class/hwmon') || []) R.push(['HWMON ' + U(h), U(_rd('/sys/class/hwmon/' + h + '/name'))]);
  for (const h of ls('/sys/bus/iio/devices') || []) R.push(['IIO ' + U(h), U(_rd('/sys/bus/iio/devices/' + h + '/name'))]);
  for (const c of ls('/sys/class') || []) if (/bat|pow|charg|fuel|adc|pmic|gauge|regul/i.test(c)) R.push(['CLASS', U(c)]);
  { const i = _moveInfo(); if (!i) R.push(['MOVE INFO', 'NONE']); else { R.push(['MOVE INFO', '']); for (const k in i) { const v = i[k]; R.push([' ' + U(k), U(typeof v === 'object' ? JSON.stringify(v) : v)]); } } }   /* what Move passes on: looking for its battery (Lef 25 nov) */
  R.push(['MIDI TEST', ''], [' UI EXT CALLS', String(ui.monN || 0)]); for (const n of _ALT) R.push([' ' + U(n), String(_altN[n] || 0)]);   /* where USB-A MIDI arrives, if anywhere */
  try { const fn = Object.getOwnPropertyNames(globalThis).filter(k => /midi|usb|extern|shadow|^host_|^move_/i.test(k)).sort(); R.push(['HOST NAMES', String(fn.length)]); for (const k of fn) R.push([' ' + U(k), typeof globalThis[k] === 'function' ? 'FN' : typeof globalThis[k] === 'object' ? 'OBJ' : String(globalThis[k]).slice(0, 8)]); } catch (e) { R.push(['HOST NAMES', 'ERR']); }
  R.unshift(['TICKS / S', String(_dg.tps)], ['PRESET LOAD', _dg.apply + ' MS'], ['LOAD > CORE', _dg.total + ' MS'], ['SCREEN DRAW', _dg.draw + ' MS'], ...Object.keys(_tmS).sort((a, b) => _tmS[b] - _tmS[a]).map(k => [k, _tmS[k] + ' MS/S']), ['CHANGE > SCREEN', _dg.lag + ' MS']);   /* timing: where a song change waits (Lef 20 nov) */
  { let c = null; try { c = host_module_get_param('fxcpu'); } catch (e) {}   /* CPU of one slot of each effect (Lef 20 nov) */
    const a = c ? String(c).trim().split(/\s+/).map(Number) : [];
    if (a.length) { const F = [['FX CPU, 1 SLOT', '% CORE']]; FX_LIB.forEach(i => { if (a[i] != null) F.push([' ' + FX[i][0], (a[i] / 1000).toFixed(2) + '%']); }); R.splice(4, 0, ...F); } }
  return R;
};
function _poll() {
  let s = null; try { s = host_module_get_param('pos'); } catch (e) {}
  if (!s) return;
  const a = String(s).trim().split(/\s+/).map(Number); if (a.length < 31) return;
  const g = a[0], pos = a.slice(1, 9), loops = a.slice(9, 17), ppos = a.slice(17, 25), hits = a[25], gr = a[26] / 100, play = a[27], ext = a[28], ebpm = a[29] / 10, cpu = a[30] / 1000, fxn = a.length >= 39 ? a.slice(31, 39) : null;
  const cs = (ext ? 1 : 0) | (play ? 2 : 0);
  if (a.length >= 55 && a[50] !== _last.lv) { if (_last.lv != null) fromCore({ lv: [a[51], a[52], a[53], a[54]] }); _last.lv = a[50]; }   /* TURING+: a live hit was written (track, step, delay, velocity) */
  if (a.length >= 40 && a[39] !== _last.smr) { _last.smr = a[39]; fromCore({ smr: a[39] }); }   /* SAMPLE: tracks recording */
  if (a.length >= 41 && a[40] !== _last.sg) { _last.sg = a[40]; fromCore({ sg: a[40] }); }   /* GENERAL buffer */
  if (a.length >= 42) { _last.opk = Math.max(_last.opk || 0, a[41] / 1000); if (a.length >= 50) { const q = _last.tpk || (_last.tpk = [0, 0, 0, 0, 0, 0, 0, 0]); for (let i = 0; i < 8; i++) q[i] = Math.max(q[i], a[42 + i] / 1000); } const t = Date.now(); if (t - (_last.opkT || 0) > 80) { _last.opkT = t; const d = { opk: _last.opk }; if (_last.tpk) { d.tpk = _last.tpk; _last.tpk = null; } fromCore(d); _last.opk = 0; } }   /* OUT meter, ~12 times a second */
  const fk = fxn ? fxn.join() : ''; if (fk !== _last.fk) { _last.fk = fk; fromCore({ fxn }); }
  if (g !== _last.g || hits || cs !== _last.cs) { _last.g = g; _last.cs = cs; fromCore({ g, pos, loops, ppos, hits, gr, cs, bn: ebpm }); }
  if (!ext && !!play !== !!ui.playing) { if (++_mis > 10) { _mis = 0; setPlaying(!!play, false); } } else _mis = 0;   /* PLAY's light always tells what the sound does */
  const now = Date.now();
  if (now - _wT > 90 && tracks[ui.sel] && tracks[ui.sel].eng === SAMPLE) { _wT = now; let w = null; try { w = host_module_get_param('wave' + ui.sel); } catch (e) {}   /* SAMPLE: the wave on the screen */
    if (w) { const q = String(w).trim().split(' '); if (q.length >= 6) { const pk = []; for (let i = 0; i < 128; i++) pk.push(Math.max(0, (q[5].charCodeAt(i) || 48) - 48));
      const k = q.slice(0, 5).join() + q[5]; if (k !== _last.w || ui.sel !== _last.wt) { _last.w = k; _last.wt = ui.sel; fromCore({ smw: { t: ui.sel, st: +q[0], fill: +q[1], ms: +q[2], tms: +q[3], pp: +q[4], pk } }); } } }
  }
  if (now - _cpuT > 500) { _cpuT = now; fromCore({ cpu });
    if (now - _batT > 10000) { _batT = now; const b = _battery(); if (JSON.stringify(b) !== _last.bat) { _last.bat = JSON.stringify(b); fromCore({ bat: b }); } }   /* MENU: battery, every 10 s */
    { let g = 0; try { g = typeof host_speaker_active === 'function' && host_speaker_active() && !(typeof host_line_in_connected === 'function' && host_line_in_connected()) ? 1 : 0; } catch (e) {}   /* speaker on + internal mic: no MIC monitor */
      if (g !== _last.smg) { _last.smg = g; _outQ.push('smg ' + g); fromCore({ smg: g }); } }
    { let r = null; try { r = host_module_get_param('radio'); } catch (e) {} if (r && String(r) !== _last.radio) { _last.radio = String(r); fromCore({ radio: _last.radio }); } }   /* RADIO state and station */
    if (tracks.some(smRadio)) { let u = null; try { u = host_module_get_param('radiou'); } catch (e) {} u = u ? String(u) : ''; if (u !== _last.radiou) { _last.radiou = u; fromCore({ radiou: u }); } }   /* the url of the station that plays (SAVE on a station pad) */
    if (ui.mon && ui.menu !== 'power') { ui.mon = 0; _outQ.push('prof 0'); }   /* MONITOR: leaving the screen stops the measuring */
    if (ui.mon && now - (_last.mn || 0) > 1000) { _last.mn = now; const R = globalThis.efosMonitor(); if (R) { ui.pw = R; render(); } }
    if (ui.menu === 'radres') { let r = null; try { r = host_module_get_param('radres'); } catch (e) {} if (r != null && String(r) !== _last.radres) { _last.radres = String(r); fromCore({ radres: _last.radres }); } }   /* SEARCH STATION: the list */
    if (ui.menu === 'midimon' && now - (_last.mm || 0) > 120) { _last.mm = now; let m = null; try { m = host_module_get_param('midmon'); } catch (e) {} if (m) monDsp(String(m)); }   /* the DSP's own count, by source */
    if (ui.menu === 'midi') { let m = null; try { m = host_module_get_param('mco'); } catch (e) {} const q = m ? String(m).trim().split(/\s+/) : null;
      const v = !q ? 'NO DSP' : q[0] !== '1' ? 'NO HOST FN' : q[1] + ' OK ' + q[2] + ' X'; if (v !== ui.mco) { ui.mco = v; render(); } } }
}
function _send() {
  if (_syncDirty) { _syncDirty = false; try { syncNow(); } catch (e) { console.log('EFOS sync: ' + e + '\n' + (e && e.stack)); } }
  if (_outQ.length) { let s = _outQ.join('\n'); _outQ.length = 0; if (ui.stage) s = 'STG\n' + s;
    try { if (typeof host_module_set_param_blocking === 'function') host_module_set_param_blocking('cmd', s, 200); else host_module_set_param('cmd', s); } catch (e) { console.log('EFOS send: ' + e); } }
  ui.stage = false;
  if (ui.ldT0) { const x = Date.now() - ui.ldT0; ui.ldT0 = 0; ui.loadMs = ui.loadMs ? Math.round(ui.loadMs * .5 + x * .5) : x; _dg.total = x; }   /* a preset load, from the start of the apply to the core having it: when this nears a 16th, the bar line starts one 16th early (preTick, 1.0.3) */
}
/* Make room: when EFOS opens while Move's own set is playing on its own clock, Move's transport is stopped
   (a Play press sent to Move). When Move follows an external MIDI clock, it keeps running: EFOS follows it. */
function _moveInfo() { try { const i = typeof host_get_move_info === 'function' ? host_get_move_info() : null; return i && i.valid ? i : null; } catch (e) { return null; } }
/* Move's Play button is a toggle, and Move's status lags behind a press. So EFOS presses only when Move has said
   'playing' on two checks in a row, and only once until Move says 'stopped' again:
   a stale status can then never start Move's set instead of stopping it. */
let _stopT = 0, _stopN = 0, _seenPlay = 0;
function _stopMove() {
  const i = _moveInfo(); if (!i || i.midiClockSync === 1 || i.midiClockSync === true) { _seenPlay = 0; return false; }
  if (!i.valid || i.playing !== 1) { if (i.valid && i.playing === 0) _stopN = 0; _seenPlay = 0; return false; }   /* 255 = unknown: never press */
  if (++_seenPlay < 2 || _stopN >= 1 || (_stopT && Date.now() - _stopT < 4000)) return false;
  try { move_midi_inject_to_move([0x0b, 0xb0, 85, 127]); setTimeout(() => { try { move_midi_inject_to_move([0x0b, 0xb0, 85, 0]); } catch (e) {} }, 60); } catch (e) { return false; }
  _stopT = Date.now(); _stopN++; _seenPlay = 0; return true;
}
/* Clock: EFOS follows the clock Move passes on only when Move follows an external MIDI clock (MIDI sync).
   Move's own clock (its set, its tempo) is ignored, so EFOS's own TEMPO leads. Checked every second. */
let _ck = -1;
function _clockFollow() {
  const i = _moveInfo(); const on = set.clkIn === 1 ? 1 : set.clkIn === 2 ? 0 : !i || i.midiClockSync == null ? 1 : (i.midiClockSync === 1 || i.midiClockSync === true ? 1 : 0);   /* MENU > MIDI > CLOCK IN: AUTO, EXT (always), INT (never) */
  if (on !== _ck) { _ck = on; _outQ.push('ck ' + on); }
}
globalThis.init = function () {
  try { host_set_refresh_rate(30); } catch (e) {}
  _ledHave.clear(); _sent.clear(); _syncDirty = true;
  ui.playing = false; _outQ.push('play 0');   /* a (re)loaded EFOS starts stopped */
  _ck = -1; _clockFollow(); _stopMove();
  _outQ.push('co ' + (set.clkOut ? 1 : 0));   /* MIDI clock out, as set in MENU > MIDI */
  try { saverStart('INTRO', true); } catch (e) {}   /* the start-up animation, once; any press or turn skips it */
};
globalThis.onResume = function () { _ledHave.clear(); _fbDirty = true; render(); };
globalThis.onUnload = function () { try { saveState(); sessionStorage.flush(); } catch (e) {} try { moveSend({ play: 0 }); _send(); } catch (e) {} };
/* live-safe: an error in one part is logged and the loop goes on (an error thrown out of tick() ends the module) */
const _safe = (name, f) => { try { f(); } catch (e) { console.log('EFOS ' + name + ': ' + e + '\n' + (e && e.stack)); } };
let _volDraw = false;
globalThis.tick = function () {
  _n++;
  _safe('blink', blinkTick);   /* the beat counter (1.0.54) */
  _safe('timers', _runTimers);
  _safe('send', _send);
  if (_volDraw) { _volDraw = false; _safe('vol', render); }
  if (ui.saver && _n % 3 === 0) _safe('saver', () => { _fbDirty = true; draw(); });   /* the saver is also drawn from the tick: one failed frame cannot leave the screen black (Lef 6 dec) */
  _safe('poll', _poll);   /* every tick: a track hit reaches its pad light without waiting (Lef 24 nov) */
  if (_n % 30 === 15) _safe('controller', _ctlHand);
  if (_n % 30 === 0) { _safe('clock', _clockFollow); _safe('stopmove', _stopMove); }   /* Move's own set never plays under EFOS */
  if (_n % 4 === 0 || ui.ledNow) { ui.ledNow = 0; _safe('leds', _leds); }   /* a hit or its end: the lights at once */
  _safe('ledflush', () => _ledFlush(16));
  if (_n % 4 === 2) _safe('screen', _flushScreen);
  const now = Date.now(); if (now - _lastSave > 10000) { _lastSave = now; _safe('save', () => sessionStorage.flush()); }
};

/* the Move leaves out what needs a browser's file picker or a mouse: MENU LOAD / SAVE / MOUSE-OVER, PRESETS EXPORT / IMPORT (Lef 20 nov) */
MENU_ITEMS = MENU_ALL.filter(n => n !== 'LOAD' && n !== 'SAVE' && n !== 'MOUSE-OVER');
PRE_HIDE = new Set([EXP_A, IMP_A]);

/* timing for MENU > VERSION (Lef 20 nov: the screen follows a preset change half a bar late): ticks per second, how long a
   preset load and a screen draw take, and how long from the load to the screen on the Move. A preset change also flushes
   the screen in the same tick instead of waiting for the next screen tick. */
const _dg = { tps: 0, total: 0, apply: 0, draw: 0, lag: 0, n: 0, t0: Date.now(), at: 0 };
/* where the time of a tick goes (1.0.26): ms per second spent in each part, shown in MENU > VERSION */
const _nowT = () => { try { return _os.now(); } catch (e) { return Date.now(); } };
const _tm = {}, _tmS = {};
function _wrapT(name, f) { return function () { const t = _nowT(); try { return f.apply(this, arguments); } finally { _tm[name] = (_tm[name] || 0) + _nowT() - t; } }; }
_poll = _wrapT('POLL', _poll); _leds = _wrapT('LEDS', _leds); _send = _wrapT('SEND', _send); _flushScreen = _wrapT('SCREEN FLUSH', _flushScreen); _ctlHand = _wrapT('CONTROLLER', _ctlHand); _ledFlush = _wrapT('LED FLUSH', _ledFlush);
{ const tick0 = globalThis.tick; globalThis.tick = function () { _dg.n++; const now = Date.now(); if (now - _dg.t0 >= 1000) { _dg.tps = Math.round(_dg.n * 1000 / (now - _dg.t0)); _dg.n = 0; _dg.t0 = now; for (const k in _tm) { _tmS[k] = Math.round(_tm[k]); _tm[k] = 0; } } const t = _nowT(); try { tick0(); } finally { _tm['TICK TOTAL'] = (_tm['TICK TOTAL'] || 0) + _nowT() - t; } }; }
{ const pa0 = preApply; preApply = function (m, str, q) { const t = Date.now(); if (ui.playing) ui.ldT0 = t; try { return pa0(m, str, q); } finally { _dg.apply = Date.now() - t; _dg.at = Date.now(); } }; }
{ const d0 = draw; draw = function () { const t = Date.now(); try { return d0(); } finally { _dg.draw = Date.now() - t; } }; }
{ const la0 = loopApply; loopApply = function () { const t = Date.now(); la0(); _safe('screen now', () => { _fbDirty = true; _flushScreen(); _dg.lag = Date.now() - t; }); }; }
