
/* ---------- SAMPLE: WAV files (Lef 18 nov) ----------
 * All file work happens here, in the UI process; the DSP (audio thread) only swaps a finished buffer in.
 *  - LOAD (ALGO FILE): a WAV from the Move's own sample folder, picked with the jog (efosFiles.list / load).
 *  - Every new sound in a track's buffer (a recording ends, an OVERDUB stops, a file loads) is written as a WAV to
 *    EFOS_DIR/recordings/<id>.wav and the track remembers <id> (t.smf, t.smn = the name shown). The autosave and every
 *    preset keep that id, so a preset loads its sample again, wherever the preset goes (CLEAN UP, UNDO, SOUNDS ONLY).
 *  - When a track's id differs from what its buffer holds (a preset or the autosave loaded), the WAV is read and sent.
 *  - At start, recordings no state and no preset uses any more are removed.
 * The samples travel to and from the DSP as base64 of 16-bit little-endian (see move/dsp/efos_plugin.c). */
const SM_LIB = '/data/UserData/UserLibrary/Samples', SM_RECS = EFOS_DIR + '/recordings';
const SM_CHUNK = 8192, SM_MAXLEN = 44100 * 16;
const _sm = { have: Array(8).fill(null), ver: Array(8).fill(-1), seen: Array(8).fill(0), job: null, missing: new Set(), gc: false, info: null };
const _B64 = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/', _B64R = new Int16Array(128).fill(-1);
for (let i = 0; i < 64; i++) _B64R[_B64.charCodeAt(i)] = i;
function _b64enc(u8, a, b) {
  let s = '', part = [];
  for (let i = a; i < b; i += 3) {
    const n = b - i, v = u8[i] << 16 | (n > 1 ? u8[i + 1] << 8 : 0) | (n > 2 ? u8[i + 2] : 0);
    part.push(_B64[v >> 18 & 63] + _B64[v >> 12 & 63] + (n > 1 ? _B64[v >> 6 & 63] : '=') + (n > 2 ? _B64[v & 63] : '='));
    if (part.length >= 4096) { s += part.join(''); part = []; }
  }
  return s + part.join('');
}
function _b64dec(str, out, o) {    /* into the Uint8Array out from o; returns the bytes written */
  let acc = 0, bits = 0, k = o;
  for (let i = 0; i < str.length; i++) { const v = _B64R[str.charCodeAt(i) & 127]; if (v < 0) continue; acc = (acc << 6 | v) & 0xffffff; bits += 6; if (bits >= 8) { bits -= 8; out[k++] = acc >> bits & 255; } }
  return k - o;
}
const _smLog = m => { try { console.log('EFOS sample: ' + m); } catch (e) {} };
const _smName = p => String(p).split('/').pop().replace(/\.(wav|sfz)$/i, '').toUpperCase().slice(0, 20);

/* ---------- files ---------- */
function _readFile(path) {
  const f = _std.open(path, 'rb'); if (!f) return null;
  try { f.seek(0, _std.SEEK_END); const n = f.tell(); f.seek(0, _std.SEEK_SET);
    if (!(n > 44) || n > 64 * 1024 * 1024) return null;
    const buf = new ArrayBuffer(n); const got = f.read(buf, 0, n); return got > 44 ? new DataView(buf, 0, got) : null; }
  finally { f.close(); }
}
/* any PCM WAV (8 / 16 / 24 / 32 bit, float 32, mono or more channels) -> mono 16 bit; a rate of 44.1 / 22.05 / 11.025 kHz
   stays as it is (RATE divider 1 / 2 / 4, as EFOS records), any other rate is resampled to 44.1 kHz; at most 16 s of buffer */
function _decodeWav(d) {
  const tag = o => String.fromCharCode(d.getUint8(o), d.getUint8(o + 1), d.getUint8(o + 2), d.getUint8(o + 3));
  if (tag(0) !== 'RIFF' || tag(8) !== 'WAVE') return null;
  let o = 12, fmt = null, data = null;
  while (o + 8 <= d.byteLength) {
    const id = tag(o), n = d.getUint32(o + 4, true), b = o + 8;
    if (id === 'fmt ') { let f = d.getUint16(b, true); if (f === 0xfffe && n >= 26) f = d.getUint16(b + 24, true);
      fmt = { f, ch: d.getUint16(b + 2, true), sr: d.getUint32(b + 4, true), align: d.getUint16(b + 12, true), bits: d.getUint16(b + 14, true) }; }
    else if (id === 'data') { data = { b, n: Math.min(n, d.byteLength - b) }; break; }
    o = b + n + (n & 1);
  }
  if (!fmt || !data || !fmt.ch || !fmt.sr || !fmt.align) return null;
  const by = fmt.bits >> 3, ch = fmt.ch, al = fmt.align, frames = Math.floor(data.n / al);
  if (!(fmt.f === 1 && by >= 1 && by <= 4) && !(fmt.f === 3 && by === 4)) return null;
  const rd = fmt.f === 3 ? (p => d.getFloat32(p, true))
    : by === 2 ? (p => d.getInt16(p, true) / 32768) : by === 1 ? (p => (d.getUint8(p) - 128) / 128)
    : by === 3 ? (p => ((d.getUint8(p + 2) << 24 | d.getUint8(p + 1) << 16 | d.getUint8(p) << 8) >> 8) / 8388608)
    : (p => d.getInt32(p, true) / 2147483648);
  const mono = k => { let s = 0; const p = data.b + k * al; for (let c = 0; c < ch; c++) s += rd(p + c * by); return s / ch; };
  const div = fmt.sr === 44100 ? 1 : fmt.sr === 22050 ? 2 : fmt.sr === 11025 ? 4 : 0;
  const step = div ? 1 : fmt.sr / 44100, len = Math.min(SM_MAXLEN, Math.floor(frames / step));
  const out = new Int16Array(len);
  for (let i = 0; i < len; i++) {
    let x; if (div) x = mono(i); else { const q = i * step, k = Math.floor(q), f = q - k; x = mono(k) + (k + 1 < frames ? (mono(k + 1) - mono(k)) * f : 0); }
    x = x > 1 ? 1 : x < -1 ? -1 : x; out[i] = Math.round(x * 32767);
  }
  return { pcm: out, div: div || 1, step };
}
function _writeWav(path, pcm, div) {
  const n = pcm.length * 2, b = new ArrayBuffer(44 + n), d = new DataView(b), sr = Math.round(44100 / div);
  const put = (o, s) => { for (let i = 0; i < 4; i++) d.setUint8(o + i, s.charCodeAt(i)); };
  put(0, 'RIFF'); d.setUint32(4, 36 + n, true); put(8, 'WAVE'); put(12, 'fmt '); d.setUint32(16, 16, true); d.setUint16(20, 1, true); d.setUint16(22, 1, true);
  d.setUint32(24, sr, true); d.setUint32(28, sr * 2, true); d.setUint16(32, 2, true); d.setUint16(34, 16, true); put(36, 'data'); d.setUint32(40, n, true);
  new Int16Array(b, 44).set(pcm);   /* the Move is little-endian, like WAV */
  try { host_ensure_dir(SM_RECS); } catch (e) {} try { _os.mkdir(SM_RECS); } catch (e) {}
  const tmp = path + '.part', f = _std.open(tmp, 'wb'); if (!f) return false;
  let ok = false; try { ok = f.write(b, 0, b.byteLength) === b.byteLength; } finally { f.close(); }
  if (ok) ok = _os.rename(tmp, path) === 0; else try { _os.remove(tmp); } catch (e) {}
  return ok;
}
const _isDir = p => { try { const [st, err] = _os.stat(p); return !err && (st.mode & _os.S_IFMT) === _os.S_IFDIR; } catch (e) { return false; } };

/* ---------- jobs: one at a time, a little per tick ---------- */
const _smSet = (k, v) => { try { return typeof host_module_set_param_blocking === 'function' ? host_module_set_param_blocking(k, v, 200) !== false : (host_module_set_param(k, v), true); } catch (e) { return false; } };
function _smSendStart(t, pcm, div, after) { _sm.job = { kind: 'send', t, pcm, div, off: 0, after, begun: _smSet('smb', `${t} ${pcm.length} ${div}`) }; }
function _smBar() { const J = _sm.job, p = J && (J.kind === 'send' || J.kind === 'wait') ? (J.kind === 'wait' ? 1 : J.pcm.length ? J.off / J.pcm.length : 0) : null, o = ui.smLoad;
  if (p == null) { if (o) { ui.smLoad = null; draw(); } return; }
  if (!o || Math.abs(o.p - p) >= 0.02 || (p === 1 && o.p !== 1)) { ui.smLoad = { p }; draw(); } }
function _smJob() {
  _smBar();
  const J = _sm.job; if (!J) return;
  if (J.kind === 'send') {
    if (!J.begun) { J.begun = _smSet('smb', `${J.t} ${J.pcm.length} ${J.div}`); return; }
    const u8 = new Uint8Array(J.pcm.buffer, J.pcm.byteOffset, J.pcm.byteLength);
    for (let k = 0; k < 4 && J.off < J.pcm.length; k++) {
      const n = Math.min(SM_CHUNK, J.pcm.length - J.off);
      if (!_smSet('smd', J.off + ' ' + _b64enc(u8, J.off * 2, (J.off + n) * 2))) return;   /* busy: again next tick */
      J.off += n;
    }
    if (J.off < J.pcm.length) return;
    if (!_smSet('smc', '1')) return;
    _sm.job = { kind: 'wait', t: J.t, after: J.after, n: 0 };   /* the next 'smi' shows the new version */
    return;
  }
  if (J.kind === 'save') {
    const t = J.t;
    for (let k = 0; k < 4 && J.off < J.len; k++) {
      let s = null; try { s = host_module_get_param('smx' + t + ':' + J.off); } catch (e) {}
      if (!s) return;
      const got = _b64dec(String(s), J.u8, J.off * 2) >> 1; if (!got) { _sm.job = null; return; }
      J.off += got;
    }
    if (J.off < J.len) return;
    _sm.job = null;
    let v = null; try { v = String(host_module_get_param('smi')).trim().split(/\s+/).map(Number); } catch (e) {}
    if (!v || v[t * 4 + 2] !== J.ver || v[t * 4 + 3]) return;   /* the buffer changed while it was read: the new one is saved instead */
    if (!_writeWav(SM_RECS + '/' + J.id + '.wav', J.pcm, J.div)) { toast('SAMPLE NOT SAVED: DISK?', 2500); _smLog('write failed ' + J.id); }
  }
}
/* a new id for new content in track t's buffer; its old file goes when nothing refers to it any more */
function _smNewId(t) { const d = new Date(), p = n => String(n).padStart(2, '0');
  return `T${t + 1}-${d.getFullYear()}${p(d.getMonth() + 1)}${p(d.getDate())}-${p(d.getHours())}${p(d.getMinutes())}${p(d.getSeconds())}-${Math.floor(Math.random() * 1296).toString(36)}`; }
function _smRefs() {
  const a = [JSON.stringify(tracks)];
  try { Object.values(presets.cache || {}).forEach(s => a.push(String(s))); } catch (e) {}
  try { (ui.undos || []).forEach(s => a.push(s)); (ui.redos || []).forEach(s => a.push(s)); } catch (e) {}
  try { if (ui.preDel && ui.preDel.state) a.push(ui.preDel.state); if (ui.pending) a.push(ui.pending.str); if (ui.loop) a.push(...ui.loop.str); } catch (e) {}
  return a.join('\n');
}
function _smDrop(id) { if (!id || _smRefs().indexOf('"' + id + '"') >= 0) return; try { _os.remove(SM_RECS + '/' + id + '.wav'); } catch (e) {} }
/* at start: recordings nothing refers to are removed (presets and the autosave are read by then) */
function _smGc() {
  if (Object.keys(presets.cache || {}).length < presets.names.filter(Boolean).length) { _smLog('presets not all read: no clean-up'); return; }   /* never remove what a preset might use */
  let names = []; try { const [l, err] = _os.readdir(SM_RECS); if (!err) names = l; } catch (e) {}
  const refs = _smRefs(); let n = 0;
  for (const f of names) { const m = /^(.+)\.wav(\.part)?$/.exec(f); if (!m) continue; if (!m[2] && refs.indexOf('"' + m[1] + '"') >= 0) continue; try { _os.remove(SM_RECS + '/' + f); n++; } catch (e) {} }
  if (n) _smLog('removed ' + n + ' unused recordings');
}
function _smPoll() {
  if (!_sm.gc) { _sm.gc = true; _safe('sample gc', _smGc); }
  let s = null; try { s = host_module_get_param('smi'); } catch (e) {}
  if (!s) return;
  const a = String(s).trim().split(/\s+/).map(Number); if (a.length < 32) return;
  const now = Date.now(), J = _sm.job;
  for (let t = 0; t < 8; t++) {
    const len = a[t * 4], div = a[t * 4 + 1], ver = a[t * 4 + 2], rec = a[t * 4 + 3];
    if (_sm.ver[t] < 0) { _sm.ver[t] = ver; continue; }
    if (ver === _sm.ver[t]) continue;
    if (J && J.kind === 'wait' && J.t === t) {             /* a load arrived */
      _sm.ver[t] = ver; _sm.job = null;
      if (J.after.id) { _sm.have[t] = J.after.id; continue; }   /* from recordings: nothing new to save */
      if (J.after.clear) { _sm.have[t] = null; continue; }      /* INIT emptied it */
    }
    else if (rec || (J && J.t === t)) continue;            /* still recording, or busy with this track */
    else if (!_sm.seen[t]) { _sm.seen[t] = now; continue; }
    else if (now - _sm.seen[t] < 800) continue;            /* REC from an LFO: wait until it settles */
    _sm.seen[t] = 0; _sm.ver[t] = ver;
    const tr = tracks[t], old = tr.smf, id = _smNewId(t);    /* new content: a new recording id, saved as a WAV */
    tr.smf = id; tr.smn = J && J.kind === 'wait' && J.t === t && J.after.name ? J.after.name : null; _sm.have[t] = id;
    _smDrop(old);
    if (len > 0 && (!_sm.job || _sm.job.kind !== 'send')) { const pcm = new Int16Array(len); _sm.job = { kind: 'save', t, id, ver, len, div, off: 0, pcm, u8: new Uint8Array(pcm.buffer) }; }
    render(); return;
  }
  if (_sm.job) return;
  if (ui.smClear && ui.smClear.size) { const t = ui.smClear.values().next().value; ui.smClear.delete(t); if (_sm.have[t] || a[t * 4] > 0) { _smSendStart(t, new Int16Array(0), 1, { clear: true }); return; } }   /* INIT: an empty buffer */
  for (let t = 0; t < 8; t++) {                            /* a preset, UNDO or the autosave asks for another sample: load it */
    const id = tracks[t] && tracks[t].smf;
    if (!id || id === _sm.have[t] || _sm.missing.has(id) || a[t * 4 + 3]) continue;
    const d = _readFile(SM_RECS + '/' + id + '.wav'), w = d && _decodeWav(d);
    if (!w) { _sm.missing.add(id); toast('T' + (t + 1) + ' SAMPLE NOT FOUND', 2500); _smLog('missing ' + id); continue; }
    _smSendStart(t, w.pcm, w.div, { id }); return;
  }
}

/* ---------- ROM player (Lef 9 dec): an .sfz instrument (as Kontakt exports it) in the sample list ----------
   The region nearest to middle C (key 60) is loaded into the track's buffer like a FILE; the loop becomes START / LENGTH with DIR L.FWD, the
   transpose and tune become PITCH and TUNE.S. One sample per instrument (no key switching between regions yet). */
function _sfzKey(v) {
  if (v == null) return null; const n = Number(v); if (!isNaN(n)) return n;
  const m = /^([a-g])([#b]?)(-?\d)$/i.exec(String(v).trim()); if (!m) return null;
  return 12 * (Number(m[3]) + 1) + { c: 0, d: 2, e: 4, f: 5, g: 7, a: 9, b: 11 }[m[1].toLowerCase()] + (m[2] === '#' ? 1 : m[2] === 'b' ? -1 : 0);
}
function _sfzRegions(txt) {
  txt = txt.replace(/\/\/[^\n]*/g, '');
  const re = /<(global|master|group|region|control|curve|effect)>|([A-Za-z_]\w*)=([^\n]*?)(?=\s+[A-Za-z_]\w*=|\r?\n|$)/g;
  let gl = {}, ma = {}, gr = {}, cur = {}; const out = []; let m;
  while ((m = re.exec(txt))) {
    if (m[1]) {
      if (m[1] === 'global') { gl = {}; ma = {}; gr = {}; cur = gl; } else if (m[1] === 'master') { ma = {}; gr = {}; cur = ma; }
      else if (m[1] === 'group') { gr = {}; cur = gr; } else if (m[1] === 'region') { cur = Object.assign({}, gl, ma, gr); out.push(cur); } else cur = {};
      continue; }
    cur[m[2]] = m[3].trim();
  }
  return out;
}
function _loadSfz(t, rel) {
  const dirRel = rel.split('/').slice(0, -1).join('/'), d = _readFile(SM_LIB + '/' + rel);
  if (!d) { toast('CANNOT READ THE SFZ', 2500); return; }
  let txt = ''; for (let i = 0; i < d.byteLength; i++) txt += String.fromCharCode(d.getUint8(i));
  const R = _sfzRegions(txt).filter(r => r.sample);
  if (!R.length) { toast('SFZ HAS NO SAMPLE', 2500); return; }
  const info = r => { const k = _sfzKey(r.key), lo = _sfzKey(r.lokey) ?? k ?? 0, hi = _sfzKey(r.hikey) ?? k ?? 127, c = _sfzKey(r.pitch_keycenter) ?? k ?? 60; return { lo, hi, c }; };
  const score = r => { const q = info(r); return (60 >= q.lo && 60 <= q.hi ? 0 : 1000 + Math.min(Math.abs(60 - q.lo), Math.abs(60 - q.hi))) + Math.abs(60 - q.c); };
  const reg = R.slice().sort((a, b) => score(a) - score(b))[0];
  const sp = (dirRel ? dirRel + '/' : '') + String(reg.sample).replace(/\\/g, '/'), wd = _readFile(SM_LIB + '/' + sp), w = wd && _decodeWav(wd);
  if (!w || !w.pcm.length) { toast('SFZ SAMPLE NOT READABLE', 2500); return; }
  const n = w.pcm.length, S = w.step || 1, num = k => reg[k] != null && !isNaN(Number(reg[k])) ? Number(reg[k]) : null;
  const loop = /^loop_(continuous|sustain)$/.test(reg.loop_mode || '') && num('loop_start') != null && num('loop_end') != null;
  let a = loop ? num('loop_start') : (num('offset') || 0), b = loop ? num('loop_end') + 1 : (num('end') != null ? num('end') + 1 : n * S);
  a = Math.max(0, Math.min(n - 2, Math.round(a / S))); b = Math.max(a + 2, Math.min(n, Math.round(b / S)));
  const ms = x => x * w.div / 44.1, L = ms(n), sv = tracks[t].v.sm || (tracks[t].v.sm = [0, 0, 127, 0, 0, 64, 64, 0, 0, 0, 0, 0, 0, 64, 0, 64, 64, 0]);
  const whole = !loop && a <= 1 && b >= n - 1;
  sv[0] = toV(2, 4); sv[3] = 0; sv[1] = whole ? 0 : Math.min(127, ms(a) / L * 127);
  sv[2] = whole ? 127 : Math.max(0, Math.min(127, 127 * Math.log2(Math.max(1, ms(b - a))) / Math.log2(Math.max(2, L))));
  sv[14] = toV(loop ? 3 : 0, 6);
  const tr = num('transpose') || 0, tu = num('tune') || 0;
  sv[5] = toV(Math.max(-24, Math.min(24, Math.round(tr))) + 24, 49);
  sv[6] = Math.max(0, Math.min(127, Math.round(64 + tu / 100 * 63)));
  _smSendStart(t, w.pcm, w.div, { name: _smName(rel) });
  toast('LOADED: ' + _smName(rel) + (R.length > 1 ? ' (1 OF ' + R.length + ')' : '') + (loop ? ' LOOP' : ''), 2500);
  if (typeof sync === 'function') sync();
}
globalThis.efosFiles = {
  list(rel) {
    const dir = SM_LIB + (rel ? '/' + rel : '');
    let names = [], rerr = 0; try { const [l, err] = _os.readdir(dir); if (!err) names = l; else rerr = err; } catch (e) { rerr = -1; }
    const dirs = [], wavs = [], sfzOn = !(ui && ui.fwt != null), sfzs = new Set(names.filter(n => /\.sfz$/i.test(n)).map(n => n.replace(/\.sfz$/i, '').toLowerCase()));
    for (const n of names) { if (!n || n[0] === '.') continue;
      if (/\.wav$/i.test(n)) wavs.push({ n });
      else if (sfzOn && /\.sfz$/i.test(n)) wavs.push({ n, sfz: true });                     /* ROM player (Lef 9 dec): an .sfz is an instrument */
      else if (_isDir(dir + '/' + n)) { const sm = sfzOn && n.match(/^(.*) samples$/i); if (sm && sfzs.has(sm[1].toLowerCase())) continue; dirs.push({ n, dir: true }); } }   /* the '<name> Samples' folder of an .sfz stays out of the list */
    const by = (x, y) => x.n.toLowerCase() < y.n.toLowerCase() ? -1 : x.n.toLowerCase() > y.n.toLowerCase() ? 1 : 0;
    const sf = wavs.filter(f => f.sfz);   /* a folder with .sfz instruments shows only those, first, then the folders: the .sfz carries the loop / tune data (Lef 9 dec) */
    const out = (sf.length ? sf.sort(by).concat(dirs.sort(by)) : dirs.sort(by).concat(wavs.sort(by))).slice(0, 2000);
    globalThis.efosFiles.raw = out.length ? null : ['IN ' + dir.slice(-18), rerr ? 'READDIR ERROR ' + rerr : names.length + ' ENTRIES'].concat(names.filter(n => n && n[0] !== '.').slice(0, 2));   /* an empty list shows what the folder really holds */
    return out;
  },
  tree(rel) {   /* SHIFT + jog in LOAD: what the Move really sees below this folder, three levels (Lef 9 dec) */
    const R = [], walk = (r, depth) => { let n = [], e = 0; try { const [l, err] = _os.readdir(SM_LIB + (r ? '/' + r : '')); if (err) e = err; else n = l; } catch (x) { e = -1; }
      if (e) { R.push(['ERR ' + e + ' ' + (r || '/').slice(-16), '']); return; }
      for (const f of n.slice().sort()) { if (f === '.' || f === '..') continue; const p = SM_LIB + (r ? '/' + r : '') + '/' + f, d = _isDir(p);
        R.push([(depth ? ' '.repeat(depth) : '') + f.slice(0, 20 - depth), d ? 'D' : 'F']); if (d && depth < 2 && R.length < 60) walk((r ? r + '/' : '') + f, depth + 1); } };
    R.push(['IN ' + (rel || '/').slice(-17), '']); walk(rel || '', 0); return R.slice(0, 80);
  },
  load(t, rel) {
    if (_sm.job) { toast('BUSY, TRY AGAIN', 1500); return; }
    if (/\.sfz$/i.test(rel)) { _loadSfz(t, rel); return; }
    const d = _readFile(SM_LIB + '/' + rel), w = d && _decodeWav(d);
    if (!w || !w.pcm.length) { toast('NOT A WAV EFOS CAN READ', 2500); return; }
    _smSendStart(t, w.pcm, w.div, { name: _smName(rel) });
    toast('LOADED: ' + _smName(rel) + ((w.pcm.length >= SM_MAXLEN) ? ' (FIRST 16 S)' : ''), 2500);
  },
};
/* MENU > BUFFER (Lef 22 nov): keep a recording as a WAV in Samples/Recordings, where LOAD.A / LOAD.B and FILE find it */
const SM_KEEP = SM_LIB + '/Recordings';
const _keepPath = n => SM_KEEP + '/' + n + '.wav';
const _keepFree = n => { let m = n, k = 2; while (_readable(_keepPath(m))) m = n + ' ' + k++; return m; };
const _readable = p => { try { const [st, err] = _os.stat(p); return !err; } catch (e) { return false; } };
function _keepWrite(name, bytes) {
  try { host_ensure_dir(SM_KEEP); } catch (e) {} try { _os.mkdir(SM_KEEP); } catch (e) {}
  const p = _keepPath(name), tmp = p + '.part', f = _std.open(tmp, 'wb'); if (!f) return false;
  let ok = false; try { ok = f.write(bytes, 0, bytes.byteLength) === bytes.byteLength; } finally { f.close(); }
  if (ok) ok = _os.rename(tmp, p) === 0; else try { _os.remove(tmp); } catch (e) {}
  if (ok && globalThis.efosWt) globalThis.efosWt.nameOf('Recordings/' + name + '.wav');   /* in the wavetable list at once */
  return ok;
}
function _keepWav(pcm, div) {
  const n = pcm.length * 2, b = new ArrayBuffer(44 + n), d = new DataView(b), sr = Math.round(44100 / div);
  const put = (o, s) => { for (let i = 0; i < 4; i++) d.setUint8(o + i, s.charCodeAt(i)); };
  put(0, 'RIFF'); d.setUint32(4, 36 + n, true); put(8, 'WAVE'); put(12, 'fmt '); d.setUint32(16, 16, true); d.setUint16(20, 1, true); d.setUint16(22, 1, true);
  d.setUint32(24, sr, true); d.setUint32(28, sr * 2, true); d.setUint16(32, 2, true); d.setUint16(34, 16, true); put(36, 'data'); d.setUint32(40, n, true);
  new Int16Array(b, 44).set(pcm); return b;
}
function _keepJob() {   /* the Sample-button take, read from the core a little per tick */
  const J = _sm.keep; if (!J) return;
  for (let k = 0; k < 4 && J.off < J.len; k++) {
    let s = null; try { s = host_module_get_param('smx8:' + J.off); } catch (e) {}
    if (!s) return;
    const got = _b64dec(String(s), J.u8, J.off * 2) >> 1; if (!got) { _sm.keep = null; toast('NOT SAVED: TAKE CHANGED', 2500); return; }
    J.off += got;
  }
  if (J.off < J.len) return;
  _sm.keep = null;
  if (_keepWrite(J.name, _keepWav(J.pcm, 1))) bigMsg('SAVED', [J.name, '', 'IN SAMPLES/RECORDINGS'], 1800); else toast('NOT SAVED: DISK?', 2500);
  render();
}
globalThis.efosRecs = {
  list() {
    let names = []; try { const [l, err] = _os.readdir(SM_KEEP); if (!err) names = l; } catch (e) {}
    return names.filter(n => /\.wav$/i.test(n) && n[0] !== '.').map(n => n.replace(/\.wav$/i, '')).sort((x, y) => x.toLowerCase() < y.toLowerCase() ? -1 : 1);
  },
  save(src, name) {   /* src 'gen' = the Sample-button take, or a track number */
    if (_sm.keep) { toast('BUSY, TRY AGAIN', 1500); return false; }
    name = _keepFree(name);
    if (src === 'gen') {
      let len = 0; try { len = +String(host_module_get_param('smg')).trim() || 0; } catch (e) {}
      if (len < 64) { toast('NO SAMPLE BUTTON TAKE', 2000); return false; }
      const pcm = new Int16Array(len); _sm.keep = { name, len, off: 0, pcm, u8: new Uint8Array(pcm.buffer) }; toast('SAVING ' + name, 3000); return true;
    }
    const id = tracks[src] && tracks[src].smf, d = id && _readFile(SM_RECS + '/' + id + '.wav');
    if (!d) { toast('T' + (src + 1) + ': STILL SAVING, TRY AGAIN', 2000); return false; }
    if (_keepWrite(name, d.buffer.slice(d.byteOffset, d.byteOffset + d.byteLength))) { bigMsg('SAVED', [name, '', 'IN SAMPLES/RECORDINGS'], 1800); return true; }
    toast('NOT SAVED: DISK?', 2500); return false;
  },
  rename(a, b) {
    if (a === b) return true; b = _keepFree(b);
    const ok = _os.rename(_keepPath(a), _keepPath(b)) === 0;
    if (ok && globalThis.efosWt) globalThis.efosWt.moved('Recordings/' + a + '.wav', 'Recordings/' + b + '.wav');
    return ok ? b : null;
  },
  del(n) { let ok = false; try { ok = _os.remove(_keepPath(n)) === 0; } catch (e) {} if (ok && globalThis.efosWt) globalThis.efosWt.gone('Recordings/' + n + '.wav'); return ok; },
};
let _smN = 0;
const _tickSm = globalThis.tick;
globalThis.tick = function () { _tickSm(); if (++_smN % 3 === 1) _safe('sample', _smPoll); _safe('sample job', _smJob); _safe('keep', _keepJob); };
