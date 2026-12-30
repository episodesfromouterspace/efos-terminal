/* ---------- sound: the EFOS core runs as the module's DSP (dsp.so, the same C as the web app) ----------
   The web app sends its whole state after every change; here only the parts that changed go out,
   as text lines, at most once per tick (see the Move layer at the end). */
core = {     /* the generator the page itself uses (the same as efs_euclid in the core) */
  _lo: 0, _hi: 0,
  efs_euclid(k, n, rot) { n = Math.max(1, Math.min(64, n | 0)); k = Math.max(0, Math.min(n, k | 0)); rot = Math.max(0, rot | 0); let lo = 0, hi = 0;
    for (let i = 0; i < n; i++) if (((i + rot) * k) % n < k) { if (i < 32) lo |= 1 << i; else hi |= 1 << (i - 32); } this._lo = lo | 0; this._hi = hi | 0; },
  efs_gen_lo() { return this._lo; }, efs_gen_hi() { return this._hi; },
};
const _sent = new Map(), _outQ = [];
const _f = v => { v = +v; if (!Number.isFinite(v)) return '0'; const s = String(Math.round(v * 1e6) / 1e6); return s.indexOf('e') >= 0 ? v.toFixed(7) : s; };
const _grp = (k, s) => { if (_sent.get(k) !== s) { _sent.set(k, s); _outQ.push(s); } };
const _lane = L => L ? `${L.p} ` + L.v.map(_f).join(' ') : '-1';
function moveSend(m) {
  if (m.state) { const s = m.state;
    _grp('B', 'B ' + _f(s.bpm)); _grp('M', 'M ' + (s.mlen | 0)); _grp('V', 'V ' + _f(s.vol)); _grp('G', 'G ' + s.g.map(_f).join(' '));
    s.tracks.forEach((t, i) => {
      _grp('P' + i, `P ${i} ` + t.p.map(_f).join(' '));
      _grp('R' + i, `R ${i} ` + t.routes.map(v => v | 0).join(' '));
      if (t.md) _grp('D' + i, `D ${i} ` + t.md.map(v => v | 0).join(' '));
      _grp('U' + i, `U ${i} ${t.mute | 0}`);
      _grp('L' + i, `L ${i} ${t.len | 0}`);
      _grp('S' + i, `S ${i} ` + [...t.sw, ...t.gw].map(v => v >>> 0).join(' '));
      _grp('Q' + i, `Q ${i} ` + (t.cond || []).map(v => v | 0).join(' '));
      _grp('W' + i, `LK ${i} ${t.ll | 0}`);
      _grp('O' + i, `O ${i} ` + (t.lm || []).join(' '));   /* TURING+: delay and velocity of the live hits */
      _grp('Y' + i, `Y ${i} ` + (t.prio || []).map(v => v | 0).join(' '));
      _grp('A' + i, `A ${i} ` + [...t.slw, ...t.acw].map(v => v >>> 0).join(' '));
      if (t.notes) _grp('N' + i, `N ${i} ${t.plen | 0} ` + t.notes.map(_f).join(' '));
      { const a = t.scl || []; _grp('C' + i, `C ${i} ${a.length} ` + a.map(_f).join(' ')); }
      if (t.chord) _grp('H' + i, `H ${i} ` + t.chord.map(c => _f(c[0]) + ' ' + _f(c[1])).join(' '));
      for (let k = 0; k < 16; k++) _grp('K' + i + '.' + k, `K ${i} ${k} ` + _lane(t.lock && t.lock[k]));
    });
    if (s.oto) _grp('OT', 'OT ' + (s.oto.m | 0) + (s.oto.c.length ? ' ' + s.oto.c.join(' ') : ''));   /* OTOMAT: the tracks on it, the field */
    _grp('F', 'F ' + (s.fillm | 0)); _grp('LB', 'LB ' + (s.last ? 1 : 0));
    const G = s.glock; if (G) { _grp('GL', 'GL ' + (G.len | 0)); for (let k = 0; k < 16; k++) _grp('GK' + k, `GK ${k} ` + _lane(G.lanes && G.lanes[k])); }
  }
  if (m.reseed) _outQ.push(`rs ${m.reseed[0] | 0} ${m.reseed[1] | 0}`);
  if (m.stut) _outQ.push(`st ${m.stut[0] | 0} ${m.stut[1] | 0}`);
  if (m.cap != null) _outQ.push('cap ' + (m.cap | 0));
  if (m.cev != null) _outQ.push('cev ' + (m.cev[0] | 0) + ' ' + (m.cev[1] | 0) + ' ' + (m.cev[2] | 0));
  if (m.clear) _outQ.push('clr');
  if ('rep' in m) _outQ.push('rep ' + (m.rep | 0));
  if (m.rept) _outQ.push(`rept ${m.rept[0] | 0} ${m.rept[1] | 0}`);
  if (m.swr) _outQ.push('swr');
  if (m.rpt) _outQ.push(`rpt ${m.rpt[0] | 0} ${m.rpt[1] | 0}`);
  if (m.lv) _outQ.push(`lv ${m.lv[0] | 0} ${_f(m.lv[1])} ${_f(m.lv[2])}`);   /* TURING+ pad: track, pressure, quantize */
  if (m.trig) _outQ.push(`trig ${m.trig[0] | 0} ${_f(m.trig[1])}`);
  if (m.prev) _outQ.push(`prev ${m.prev[0] | 0} ${_f(m.prev[1])}`);
  if (m.prevs) _outQ.push(`prevs ${m.prevs[0] | 0} ${m.prevs[1] | 0}`);
  if ('play' in m) _outQ.push('play ' + (m.play | 0));
  if (m.rr) _outQ.push('rr');   /* RADIO: a new random station */
  if (m.rt) _outQ.push('rt ' + String(m.rt[0]).replace(/[\s;]/g, c => c === ';' ? '%3B' : '%20') + ' ' + String(m.rt[1] || '').replace(/[;\n]/g, ' '));   /* RADIO: a saved station (stream url, name) */
  if (m.rq != null) _outQ.push('rq ' + String(m.rq).replace(/[^A-Za-z0-9 .-]/g, ''));   /* RADIO: FIND a station by the words typed */
  if (m.smr) _outQ.push(`smr ${m.smr[0] | 0} ${m.smr[1] | 0}`);   /* SAMPLE: REC on / off */
  if ('prof' in m) _outQ.push('prof ' + (m.prof | 0));   /* MONITOR on / off */
  if ('sms' in m) _outQ.push('sms ' + (m.sms | 0));   /* SAMPLE: record source 0 = input, 1 = master (DATA REC) */
  if (m.sgr) _outQ.push(`sgr ${m.sgr[0] | 0}`);   /* the Sample button: GENERAL buffer on / off */
  if (m.sgt) _outQ.push(`sgt ${m.sgt[0] | 0}`);   /* its take into a SAMPLE track */
  if (m.smp) _outQ.push(`smp ${m.smp[0] | 0} ${m.smp[1] | 0}`);   /* SAMPLE: PLAY on / off */
  if ('co' in m) _outQ.push('co ' + (m.co ? 1 : 0));   /* MIDI clock out */
}
const audio = { ctx: null, ready: true, mode: 'MOVE', send: moveSend, out: null };
function startAudio() {}
setTimeout(() => { if (!restoredState) tracks.forEach(t => { if (t.gen === 0) t.steps = gen(t); }); render(); }, 0);
