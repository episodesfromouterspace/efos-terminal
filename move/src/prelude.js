import * as _std from 'std';
import * as _os from 'os';
/* EFOS Terminal on Ableton Move: the web app's own code runs here unchanged where it can.
 * This prelude gives it what a browser would: a small stand-in for the page (elements that only remember
 * their classes, styles and listeners), timers, storage in files, and a 128 x 64 screen buffer.
 * The Move layer at the end (postlude) reads those elements to set the LEDs and turns the Move's pads,
 * knobs and buttons into the same events the web app's controls get. */
const EFOS_DIR = '/data/UserData/schwung/efos';
const performance = { now: () => Date.now() };

/* ---------- timers, run from tick() ---------- */
let _tid = 1;
const _timers = new Map();
function setTimeout(fn, ms) { const id = _tid++; _timers.set(id, { at: Date.now() + (+ms || 0), fn, every: 0 }); return id; }
function setInterval(fn, ms) { const id = _tid++; _timers.set(id, { at: Date.now() + (+ms || 0), fn, every: Math.max(1, +ms || 1) }); return id; }
function clearTimeout(id) { _timers.delete(id); }
const clearInterval = clearTimeout;
let _raf = [];
function requestAnimationFrame(fn) { _raf.push(fn); return _raf.length; }
function _runTimers() {
  const now = Date.now();
  for (const [id, t] of _timers) {
    if (t.at > now) continue;
    if (t.every) t.at = now + t.every; else _timers.delete(id);
    try { t.fn(); } catch (e) { console.log('EFOS timer: ' + e + '\n' + (e && e.stack)); }
  }
  if (_raf.length) { const l = _raf; _raf = []; for (const f of l) try { f(now); } catch (e) { console.log('EFOS frame: ' + e + '\n' + (e && e.stack)); } }
}

/* ---------- storage: one file per key in EFOS_DIR ---------- */
function _store(lazy) {
  const mem = {}, dirty = new Set();
  const file = k => EFOS_DIR + '/' + k.replace(/[^a-zA-Z0-9._-]/g, '_') + '.json';
  const write = k => { try { host_ensure_dir(EFOS_DIR); host_write_file(file(k), mem[k]); } catch (e) { console.log('EFOS save: ' + e); } };
  return {
    getItem(k) { if (!(k in mem)) { let s = null; try { s = host_file_exists(file(k)) ? host_read_file(file(k)) : null; } catch (e) {} mem[k] = s; } return mem[k]; },
    setItem(k, v) { v = String(v); if (mem[k] === v) return; mem[k] = v; if (lazy) dirty.add(k); else write(k); },
    removeItem(k) { mem[k] = null; try { host_write_file(file(k), ''); } catch (e) {} },
    flush() { for (const k of dirty) write(k); dirty.clear(); },
  };
}
/* PRESETS (Lef 10 dec): one readable file per slot in UserLibrary/EFOS/Presets ("01 NAME.json"), written through a .part file and a rename;
   what a save replaces or a delete removes goes to Backup/ first. The index (lengths, loop, song) is _index.json. Names come from the slot files,
   so a lost index loses nothing. The old single file in EFOS_DIR is read once, when the folder has no presets yet, and left where it is. */
const PRE_DIR = '/data/UserData/UserLibrary/EFOS/Presets', PRE_BAK = PRE_DIR + '/Backup', PRE_KEY = 'efs-presets-v1';
const _preSafe = n => String(n || '').replace(/[^A-Za-z0-9 ._+()-]/g, '_').trim().slice(0, 24);
const _preFile = (i, n) => (i + 1 < 10 ? '0' : '') + (i + 1) + ' ' + _preSafe(n) + '.json';
const _mk = d => { try { host_ensure_dir(d); } catch (e) {} try { _os.mkdir(d); } catch (e) {} };
const _putFile = (p, s) => { const t = p + '.part', f = _std.open(t, 'wb'); if (!f) return false; try { f.puts(s); } finally { f.close(); } return _os.rename(t, p) === 0; };
const _preStore = (() => {
  const wrote = {}, files = {};   /* slot -> last string written / its file name */
  const ls = d => { try { const [l, e] = _os.readdir(d); return e ? [] : l.filter(n => n !== '.' && n !== '..'); } catch (e) { return []; } };
  const load = () => {
    const out = { names: [], slots: {} }; let found = 0;
    for (const f of ls(PRE_DIR)) { const m = /^(\d\d) .*\.json$/.exec(f); if (!m) continue;
      let d = null; try { d = JSON.parse(_std.loadFile(PRE_DIR + '/' + f)); } catch (e) {}
      const i = +m[1] - 1; if (!d || typeof d.state !== 'string' || i < 0) { console.log('EFOS presets: cannot read ' + f + ' (left as it is)'); continue; }
      out.names[i] = d.name; out.slots[i] = d.state; wrote[i] = JSON.stringify({ name: d.name, state: d.state }); files[i] = f; found++; }
    let idx = null; try { idx = JSON.parse(_std.loadFile(PRE_DIR + '/_index.json')); } catch (e) {}
    if (idx) for (const k of ['lens', 'main', 'lp', 'song']) if (idx[k] !== undefined) out[k] = idx[k];
    if (!found) { const old = EFOS_DIR + '/' + PRE_KEY + '.json'; let s = null; try { s = _std.loadFile(old); } catch (e) {}
      if (s) { try { const d = JSON.parse(s); if (d && d.names) { _preStore.set(s); return s; } } catch (e) {} } }
    if (!found && !idx) return null;
    for (let i = 0; i < out.names.length; i++) if (out.names[i] === undefined) out.names[i] = null;
    return JSON.stringify(out); };
  const exists = p => { try { return _os.stat(p)[1] === 0; } catch (e) { return false; } };
  const back = f => { if (!exists(PRE_DIR + '/' + f)) return; _mk(PRE_BAK); try { _os.remove(PRE_BAK + '/' + f + '.bak'); } catch (e) {} _os.rename(PRE_DIR + '/' + f, PRE_BAK + '/' + f + '.bak'); };
  const set = v => {
    let d; try { d = JSON.parse(v); } catch (e) { return; }
    if (!d || !Array.isArray(d.names)) return;
    _mk('/data/UserData/UserLibrary/EFOS'); _mk(PRE_DIR);
    const slots = d.slots || {};
    for (let i = 0; i < d.names.length; i++) {
      const nm = d.names[i], st = slots[i];
      if (nm && typeof st === 'string') {
        const body = JSON.stringify({ name: nm, state: st }), f = _preFile(i, nm);
        if (wrote[i] === body && files[i] === f) continue;
        if (files[i] && files[i] !== f) back(files[i]);   /* renamed: the file under the old name goes to Backup */
        else if (files[i] === f && wrote[i]) { _mk(PRE_BAK); _putFile(PRE_BAK + '/' + f + '.bak', wrote[i]); }   /* the version it replaces */
        if (_putFile(PRE_DIR + '/' + f, body)) { wrote[i] = body; files[i] = f; } else console.log('EFOS presets: NOT SAVED ' + f);
      } else if (files[i]) {   /* deleted: the file goes to Backup */
        back(files[i]); delete files[i]; delete wrote[i];
      }
    }
    _putFile(PRE_DIR + '/_index.json', JSON.stringify({ lens: d.lens, main: d.main, lp: d.lp, song: d.song }));
  };
  return { load, set };
})();
/* RADIO STATIONS (Lef 15 dec): the three station pads, one file in UserLibrary/EFOS/Radio; the file a save replaces goes to stations.bak first */
const RAD_DIR = '/data/UserData/UserLibrary/EFOS/Radio', _RADK = 'efs-radio-v1';
const _radStore = {
  load() { let s = null; try { s = _std.loadFile(RAD_DIR + '/stations.json'); } catch (e) {} return s || null; },
  set(v) { _mk('/data/UserData/UserLibrary/EFOS'); _mk(RAD_DIR); let old = null; try { old = _std.loadFile(RAD_DIR + '/stations.json'); } catch (e) {}
    if (old && old !== v) _putFile(RAD_DIR + '/stations.bak', old);
    if (!_putFile(RAD_DIR + '/stations.json', v)) console.log('EFOS radio: NOT SAVED'); },
};
const localStorage = (() => { const base = _store(false);
  return { getItem(k) { if (k === _RADK) { try { return _radStore.load(); } catch (e) { console.log('EFOS radio read: ' + e); return null; } } if (k !== PRE_KEY) return base.getItem(k); let s = null; try { s = _preStore.load(); } catch (e) { console.log('EFOS presets read: ' + e); } return s; },
    setItem(k, v) { if (k === _RADK) { try { _radStore.set(String(v)); } catch (e) { console.log('EFOS radio save: ' + e); } return; } if (k !== PRE_KEY) return base.setItem(k, v); try { _preStore.set(String(v)); } catch (e) { console.log('EFOS presets save: ' + e); } },
    removeItem: k => base.removeItem(k), flush: () => base.flush && base.flush() }; })();
const sessionStorage = _store(true);       /* the autosave: written every few seconds, not every change */

/* ---------- 128 x 64 1-bit screen buffer with the 2D-context calls the web app uses ---------- */
const _fb = new Uint8Array(128 * 64);
let _fbDirty = true;
const _ctx = {
  fillStyle: '#fff', globalCompositeOperation: 'source-over',
  fillRect(x, y, w, h) {
    x = Math.round(x); y = Math.round(y); w = Math.round(w); h = Math.round(h);
    if (w < 0) { x += w; w = -w; } if (h < 0) { y += h; h = -h; }
    const x0 = Math.max(0, x), y0 = Math.max(0, y), x1 = Math.min(128, x + w), y1 = Math.min(64, y + h);
    if (x1 <= x0 || y1 <= y0) return;
    const s = String(this.fillStyle).toLowerCase(), on = !(s === '#000' || s === '#000000' || s === 'black' || s === 'rgb(0,0,0)');
    const xor = this.globalCompositeOperation === 'xor';
    for (let r = y0; r < y1; r++) { const o = r * 128; for (let c = x0; c < x1; c++) _fb[o + c] = xor ? (on ? _fb[o + c] ^ 1 : _fb[o + c]) : (on ? 1 : 0); }
    _fbDirty = true;
  },
  clearRect(x, y, w, h) { const f = this.fillStyle, g = this.globalCompositeOperation; this.fillStyle = '#000'; this.globalCompositeOperation = 'source-over'; this.fillRect(x, y, w, h); this.fillStyle = f; this.globalCompositeOperation = g; },
  save() {}, restore() {}, beginPath() {}, fill() {}, stroke() {}, drawImage() {}, setTransform() {}, scale() {}, translate() {},
};
function _flushScreen() {
  if (!_fbDirty) return; _fbDirty = false;
  clear_screen();
  for (let r = 0; r < 64; r++) {
    const o = r * 128; let c = 0;
    while (c < 128) { if (!_fb[o + c]) { c++; continue; } let e = c; while (e < 128 && _fb[o + e]) e++; fill_rect(c, r, e - c, 1, 1); c = e; }
  }
}

/* ---------- a page that only remembers ---------- */
const _evt = (o) => Object.assign({ preventDefault() {}, stopPropagation() {}, pointerId: 1, pointerType: 'touch', clientX: 0, clientY: 0, buttons: 1, repeat: false, key: '', code: '', shiftKey: false,
  target: { tagName: 'DIV', closest: () => null } }, o || {});
class _El {
  constructor(tag) {
    this.tagName = String(tag || 'div').toUpperCase(); this.children = []; this.ls = {}; this.cls = new Set(); this.attrs = {}; this.dataset = {};
    this.className = ''; this.textContent = ''; this.value = ''; this.files = []; this.tabIndex = -1;
    this.offsetWidth = 0; this.offsetHeight = 0; this.offsetLeft = 0; this.offsetTop = 0; this.clientWidth = 1079; this.clientHeight = 600;
    const st = {}; st.setProperty = (k, v) => { st[k] = v; }; st.removeProperty = k => { delete st[k]; }; st.getPropertyValue = k => st[k] || ''; this.style = st;
    const self = this;
    this.classList = {
      add: (...a) => a.forEach(c => self.cls.add(c)), remove: (...a) => a.forEach(c => self.cls.delete(c)),
      toggle: (c, f) => { const on = f === undefined ? !self.cls.has(c) : !!f; if (on) self.cls.add(c); else self.cls.delete(c); return on; },
      contains: c => self.cls.has(c),
    };
  }
  appendChild(c) { this.children.push(c); return c; }
  append(...c) { c.forEach(x => this.children.push(x)); }
  prepend(c) { this.children.unshift(c); }
  remove() {}
  removeChild(c) { const i = this.children.indexOf(c); if (i >= 0) this.children.splice(i, 1); return c; }
  setAttribute(k, v) { this.attrs[k] = String(v); }
  getAttribute(k) { return k in this.attrs ? this.attrs[k] : null; }
  removeAttribute(k) { delete this.attrs[k]; }
  addEventListener(t, f) { (this.ls[t] = this.ls[t] || []).push(f); }
  removeEventListener(t, f) { const l = this.ls[t]; if (l) { const i = l.indexOf(f); if (i >= 0) l.splice(i, 1); } }
  fire(t, o) { const e = _evt(o); (this.ls[t] || []).slice().forEach(f => f.call(this, e)); if (t === 'click' && this.onclick) this.onclick(e); }
  click() { this.fire('click'); }
  querySelector(q) { return this.children.find(c => c instanceof _El) || null; }
  querySelectorAll() { return []; }
  closest() { return null; }
  contains() { return false; }
  focus() {} blur() {}
  setPointerCapture() {} releasePointerCapture() {}
  getBoundingClientRect() { return { left: 0, top: 0, right: 1, bottom: 1, width: 1, height: 1 }; }
  getContext() { return _ctx; }
  toDataURL() { return ''; }
}
const _ids = {};
const document = {
  body: new _El('body'), documentElement: new _El('html'),
  createElement: t => new _El(t),
  getElementById: id => _ids[id] || (_ids[id] = new _El('div')),
  querySelector: () => null, querySelectorAll: () => [],
  addEventListener() {}, removeEventListener() {},
  hidden: false, visibilityState: 'visible',
};
const window = { addEventListener() {}, removeEventListener() {}, innerWidth: 1079, innerHeight: 600, devicePixelRatio: 1 };
const navigator = {};
class ResizeObserver { constructor() {} observe() {} disconnect() {} }
const URL = { createObjectURL: () => '', revokeObjectURL() {} };
class Blob { constructor() {} }
const PALL = a => a;    /* Promise.all on values that are already there (this runtime runs no promise jobs) */
let _syncDirty = true;   /* set by sync(), see the Move layer */
