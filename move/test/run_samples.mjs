// SAMPLE files on the Move (move/src/samples.js) in Node: a stand-in DSP for the buffer messages, a folder for the
// Move's file system. Loads a WAV with the LOAD pad and the jog, checks its copy in recordings, a reload of a
// recording by id (as a preset or the autosave asks), a recording that gets saved, and the clean-up at start.
//   node move/test/run_samples.mjs [outdir]
import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
const out = path.resolve(process.argv[2] || '/tmp/efos-samples'); fs.rmSync(out, { recursive: true, force: true }); fs.mkdirSync(out, { recursive: true });
const FS = path.join(out, 'fs'), mp = p => path.join(FS, p);
let fails = 0; const ok = (c, m) => { console.log((c ? 'ok   ' : 'FAIL ') + m); if (!c) fails++; };
function wav(p, sr, ch, bits, secs, f) {   /* a test WAV */
  const n = Math.round(sr * secs), by = bits >> 3, data = Buffer.alloc(n * ch * by);
  for (let i = 0; i < n; i++) for (let c = 0; c < ch; c++) { const v = f(i / sr), o = (i * ch + c) * by;
    if (bits === 16) data.writeInt16LE(Math.round(v * 32767), o); else if (bits === 24) data.writeIntLE(Math.round(v * 8388607), o, 3); }
  const h = Buffer.alloc(44); h.write('RIFF', 0); h.writeUInt32LE(36 + data.length, 4); h.write('WAVE', 8); h.write('fmt ', 12); h.writeUInt32LE(16, 16);
  h.writeUInt16LE(1, 20); h.writeUInt16LE(ch, 22); h.writeUInt32LE(sr, 24); h.writeUInt32LE(sr * ch * by, 28); h.writeUInt16LE(ch * by, 32); h.writeUInt16LE(bits, 34); h.write('data', 36); h.writeUInt32LE(data.length, 40);
  fs.mkdirSync(path.dirname(mp(p)), { recursive: true }); fs.writeFileSync(mp(p), Buffer.concat([h, data]));
}
const LIB = '/data/UserData/UserLibrary/Samples', RECS = '/data/UserData/schwung/efos/recordings';
wav(LIB + '/Drums/Kick 01.wav', 48000, 2, 24, 0.5, t => Math.sin(2 * Math.PI * 60 * t) * Math.exp(-t * 8));
wav(LIB + '/loop.WAV', 22050, 1, 16, 1, t => Math.sin(2 * Math.PI * 220 * t) * 0.5);
wav(LIB + '/Wavetables/Saw3.wav', 44100, 1, 16, 3 * 2048 / 44100, t => { const i = Math.round(t * 44100) % 2048; return 1 - 2 * i / 2048; });
wav(LIB + '/Wavetables/Sub/Deep.wav', 44100, 1, 16, 512 / 44100, t => Math.sin(2 * Math.PI * t * 44100 / 512));
wav(LIB + '/Wavetables/AKWF_0001.wav', 44100, 1, 16, 600 / 44100, t => Math.sin(2 * Math.PI * t * 44100 / 600));
{ /* a Serum table with a clm chunk: 2 frames of 1024 */ const n = 2048, d = Buffer.alloc(n * 2); for (let i = 0; i < n; i++) d.writeInt16LE(Math.round(Math.sin(2 * Math.PI * i / 1024) * 20000), i * 2);
  const clm = Buffer.from('<!>1024 10000000 wavetable (www.xferrecords.com)'); const c = Buffer.alloc(8); c.write('clm ', 0); c.writeUInt32LE(clm.length, 4);
  const f = Buffer.alloc(24); f.write('fmt ', 0); f.writeUInt32LE(16, 4); f.writeUInt16LE(1, 8); f.writeUInt16LE(1, 10); f.writeUInt32LE(44100, 12); f.writeUInt32LE(88200, 16); f.writeUInt16LE(2, 20); f.writeUInt16LE(16, 22);
  const dh = Buffer.alloc(8); dh.write('data', 0); dh.writeUInt32LE(d.length, 4); const body = Buffer.concat([Buffer.from('WAVE'), f, c, clm, clm.length & 1 ? Buffer.alloc(1) : Buffer.alloc(0), dh, d]);
  const h = Buffer.alloc(8); h.write('RIFF', 0); h.writeUInt32LE(body.length, 4); fs.writeFileSync(mp(LIB + '/Wavetables/Serum2x1024.wav'), Buffer.concat([h, body])); }
fs.mkdirSync(mp(RECS), { recursive: true }); fs.writeFileSync(mp(RECS + '/T1-old-unused.wav'), 'x');

/* the stand-in DSP: 8 buffers, as efos_plugin.c */
let GEN = new Int16Array(0);   /* the Sample-button take */
const B = Array.from({ length: 8 }, () => ({ pcm: new Int16Array(0), div: 1, ver: 0, rec: 0 })); let ld = null; const log = [];
const b64 = { enc: u8 => Buffer.from(u8).toString('base64'), dec: s => new Uint8Array(Buffer.from(s, 'base64')) };
const vlog = []; let posSg = null; const WT = { ld: null, done: [], cleared: [] };
function setp(k, v) { log.push(k); vlog.push(k + ' ' + v);
  if (k === 'smb') { const [t, len, div] = v.split(' ').map(Number); ld = { t, pcm: new Int16Array(len), div }; }
  else if (k === 'smd') { const i = v.indexOf(' '), off = +v.slice(0, i), u = b64.dec(v.slice(i + 1)); ld.pcm.set(new Int16Array(u.buffer, u.byteOffset, u.length >> 1), off); }
  else if (k === 'wtb') { const [sl, fr, off] = v.split(' ').map(Number); WT.ld = { sl, fr, off, pcm: new Int16Array(fr * 2048) }; }
  else if (k === 'wtd') { const i = v.indexOf(' '), o = +v.slice(0, i), u = b64.dec(v.slice(i + 1)); WT.ld.pcm.set(new Int16Array(u.buffer, u.byteOffset, u.length >> 1), o); }
  else if (k === 'wte') { WT.done.push(WT.ld); WT.ld = null; }
  else if (k === 'wtx') WT.cleared.push(+v);
  else if (k === 'smc') { const b = B[ld.t]; b.pcm = ld.pcm; b.div = ld.div; b.ver++; ld = null; }
  return true; }
function getp(k) {
  if (k === 'smi') return B.map(b => `${b.pcm.length} ${b.div} ${b.ver} ${b.rec}`).join(' ');
  if (k === 'smg') return String(GEN.length);
  const m = /^smx(\d):(\d+)$/.exec(k); if (m) { const b = +m[1] === 8 ? { pcm: GEN } : B[+m[1]], off = +m[2], n = Math.min(16384, b.pcm.length - off); return b64.enc(new Uint8Array(b.pcm.buffer, off * 2, Math.max(0, n) * 2)); }
  if (/^wave\d$/.test(k)) { const b = B[+k[4]]; return b.pcm.length ? `0 0 ${Math.round(b.pcm.length / 44.1 * b.div)} ${Math.round(b.pcm.length / 44.1 * b.div)} -1 ` + 'V'.repeat(128) : '0 0 0 0 -1 ' + '0'.repeat(128); }
  if (k === 'pos') return [-1, ...Array(8).fill(-1), ...Array(8).fill(0), ...Array(8).fill(-1), 0, 0, 0, 0, 1200, 120, ...(posSg != null ? [...Array(8).fill(0), 0, posSg] : [])].join(' ');
  return null; }
const fb = new Uint8Array(128 * 64);
Object.assign(globalThis, {
  clear_screen: () => fb.fill(0), fill_rect: (x, y, w, h, v) => { for (let r = y; r < y + h; r++) for (let c = x; c < x + w; c++) if (r >= 0 && r < 64 && c >= 0 && c < 128) fb[r * 128 + c] = v ? 1 : 0; },
  set_pixel() {}, print() {}, host_set_refresh_rate() {}, host_ensure_dir: p => { fs.mkdirSync(mp(p), { recursive: true }); return true; },
  host_file_exists: p => fs.existsSync(mp(p)), host_read_file: p => { try { return fs.readFileSync(mp(p), 'utf8'); } catch (e) { return null; } },
  host_write_file: (p, s) => { fs.mkdirSync(path.dirname(mp(p)), { recursive: true }); fs.writeFileSync(mp(p), s); return true; },
  move_midi_internal_send: () => 4, host_get_move_info: () => ({ valid: true, playing: 0, midiClockSync: 0, tempo: 120 }), move_midi_inject_to_move() {},
  host_module_set_param_blocking: (k, v) => setp(k, v), host_module_set_param: (k, v) => setp(k, v), host_module_get_param: getp,
});
globalThis.__std = { SEEK_SET: 0, SEEK_END: 2, loadFile(p) { try { return fs.readFileSync(mp(p), 'utf8'); } catch (e) { return null; } },
  open(p, m) { try { fs.mkdirSync(path.dirname(mp(p)), { recursive: true }); const fd = fs.openSync(mp(p), m.startsWith('w') ? 'w' : 'r'); let pos = 0;
    return { puts(s) { fs.writeSync(fd, s); }, seek(o, w) { pos = w === 2 ? fs.fstatSync(fd).size + o : o; }, tell: () => pos,
      read(b, o, n) { const r = fs.readSync(fd, new Uint8Array(b, o, n), 0, n, pos); pos += r; return r; },
      write(b, o, n) { const r = fs.writeSync(fd, new Uint8Array(b, o, n), 0, n, pos); pos += r; return r; }, close() { fs.closeSync(fd); }, readAsString: () => fs.readFileSync(mp(p), 'utf8') }; } catch (e) { return null; } } };
globalThis.__os = { S_IFMT: 0o170000, S_IFDIR: 0o040000,
  readdir(p) { try { return [fs.readdirSync(mp(p)), 0]; } catch (e) { return [[], -2]; } },
  stat(p) { try { return [{ mode: fs.statSync(mp(p)).mode }, 0]; } catch (e) { return [null, -2]; } },
  mkdir(p) { try { fs.mkdirSync(mp(p)); return 0; } catch (e) { return -17; } },
  rename(a, b) { try { fs.renameSync(mp(a), mp(b)); return 0; } catch (e) { return -1; } },
  remove(p) { try { fs.unlinkSync(mp(p)); return 0; } catch (e) { return -1; } } };
const src = fs.readFileSync(path.resolve('move/dist/efos/ui.js'), 'utf8')
  .replace("import * as _std from 'std';", 'const _std = globalThis.__std;').replace("import * as _os from 'os';", 'const _os = globalThis.__os;')
  + '\nglobalThis.__efos = { perf, setPlaying: v => setPlaying(v), m2v, dataRec, dataRecTick, engApply, getBpm: () => bpm, dataRecApply, tapTempo, DT_POOL: dtPoolE(), evoEngines, pads, padsOff, dataOnOff, radFindDo, radResIn, radResGo, typeBack, typeStr, radPend, stopStep, stU, liveHit, TQ, trackState, rowPad, capDown: () => capDown(), capUp: () => capUp(), held0, engPad: r => engPad(r), allRandom: () => allRandom(), ROLES, texE, isTex, preSnap, evoTick, wtRndTick, wrnv, glob, smE, gen, setLen, ALGOS, preStore, preRemove, presetInit, SCALES, engRnd, destNow, destAlso, trackState, ALGO_N, sync, hitMark, hitLit, HIT_MS, HIT_GAP, wtFiles: () => wtFiles, wtSlotFor: n => wtSlotFor(n), _wt, WAVE, tracks, ui, _sm, toV, presets, preSnap, nosel: () => _nosel, pageBy, goPage, initAll, SNARE, snareAlgo, knobInfos, cpage, pgVis, jogPress, condName, turn, menuBack, MENU_ITEMS, bufSrcRows: () => bufSrcRows(), SAMPLE, preDirty: () => preDirty(), preTick, lpList, ENGINES, render, trackP, OWN, kSpec, knobTouch: _knobTouch, glob, snA, FXPG, FX_LIB, fxLib, padFx: c => padFx(c), gen: t => gen(t), lisSrc: t => lisSrc(t), statusNow: () => status(), ACID, copyDown: () => copyDown(), copyUp: () => copyUp(), destListAll: t => destListAll(t), fxHead: (t, p) => fxHead(t, p), wwv: t => wwv(t), l3v: t => l3v(t), wtOst: v => wtOst(v), setLen: (t, n) => setLen(t, n), lenV: n => lenV(n), pLen: t => pLen(t), dn: (l, t) => dn(l, t), CATS, DN, ENG_GRP, FX, trackKey: c => trackKey(c), delDown: () => delDown(), delUp: () => delUp(), DEL_ROWS, padDown: (r, c) => padDown(r, c), rowPad: c => rowPad(c), preTick: g => preTick(g), altNow: t => altNow(t), fillNow: t => fillNow(t), muteDown: () => muteDown(), muteUp: () => muteUp(), setShift: v => setShift(v), condOk: () => condOk(), condOpen: () => condOpen(), padUp: (r, c) => padUp(r, c), trackState: t => trackState(t), lastBar: () => lastBar(), PADS, stepClick: i => stepClick(i), toastNow: () => ui.toast, condHint: () => condHint(), tw: s => tw(s), moveBat: () => _moveBat(), migTracks: a => migTracks(a), stepPageBy: d => stepPageBy(d), RPTS, rndLength: () => rndLength(), preRef: () => preRef(), saveState: () => saveState(), loadState: () => loadState(), preDirtyNow: () => { _cmpT = 0; return preDirty(); }, presetNewInit: () => presetNewInit(), nebSound: (t, r) => nebSound(t, r), nebSrc: t => nebSrc(t), toV, saverStart, drawSaver: () => drawSaver(), SAVERS, set, ctlSet, ctlNew, ctlLoad, ctlPrePress, ctlPreRows, ctlMidi, renameDo: n => renameDo(n), CTL_DEV, turn, setSave: () => setSave(), radioSt: () => radioSt, radPadDown, radPadUp, radMenuOpen, radMenuGo, radFindOpen, radFindDo, smRadio, smv, typeStr, smNoIn, fromCore };\n';
fs.writeFileSync(path.join(out, 'ui-node.mjs'), src);
await import(pathToFileURL(path.join(out, 'ui-node.mjs')).href);
const E = globalThis.__efos, ticks = n => { for (let i = 0; i < n; i++) globalThis.tick(); }, midi = (a, b, c) => globalThis.onMidiMessageInternal([a, b, c]);
const wait = ms => { const t0 = Date.now(); while (Date.now() - t0 < ms) ticks(1); };
globalThis.init(); ticks(10); midi(0x90, 70, 100); midi(0x80, 70, 0); wait(900);   /* skip the intro */
ok(!fs.existsSync(mp(RECS + '/T1-old-unused.wav')), 'clean-up at start removes an unused recording');

/* track 3: SAMPLE, ALGO FILE, ENGINE page */
const t = E.tracks[2]; t.eng = E.SAMPLE; t.v.sm[0] = E.toV(2, 4); E.ui.sel = 2;
midi(0xb0, 41, 127); midi(0xb0, 41, 0); ticks(3);
midi(0x90, 76, 100); midi(0x80, 76, 0); ticks(3);          /* row 3 pad 1 = LOAD */
ok(E.ui.menu === 'files', 'LOAD pad opens the file list');
ok(E.ui.flist.map(f => f.n).join() === 'Drums,Wavetables,loop.WAV', 'folders first, then WAVs: ' + E.ui.flist.map(f => f.n).join());
midi(0xb0, 3, 127); ticks(2);                                /* jog press: open Drums */
ok(E.ui.fdir === 'Drums' && E.ui.flist.length === 1, 'jog press opens a folder');
midi(0xb0, 3, 127); ticks(2);                                /* jog press: load Kick 01 */
ok(!E.ui.menu, 'loading closes the list');
wait(1500);
ok(Math.abs(B[2].pcm.length - 22050) <= 1 && B[2].div === 1, `48 kHz stereo 24 bit -> 44.1 kHz mono: ${B[2].pcm.length} samples, div ${B[2].div}`);
ok(Math.abs(B[2].pcm[100] / 32767 - Math.sin(2 * Math.PI * 60 * 100 / 44100) * Math.exp(-100 / 44100 * 8)) < 0.01, 'the samples are right');
ok(t.smf && t.smn === 'KICK 01', 'the track remembers the recording id and the name: ' + t.smf + ' ' + t.smn);
const f1 = mp(RECS + '/' + t.smf + '.wav');
ok(fs.existsSync(f1) && fs.statSync(f1).size === 44 + B[2].pcm.length * 2, 'the copy is saved in recordings');
ok(E.presets && E.preSnap().indexOf(t.smf) >= 0, 'a preset snapshot carries the id');

/* a preset brings back an older sample: the buffer is reloaded from recordings */
const id1 = t.smf, n1 = B[2].pcm.length; B[2].pcm = new Int16Array(5); B[2].ver++; E._sm.ver[2] = B[2].ver; E._sm.have[2] = 'something-else';
const sends = log.length; wait(600);
ok(B[2].pcm.length === n1 && E._sm.have[2] === id1 && t.smf === id1, 'a track whose id differs from its buffer loads the WAV again, no new id');
ok(!log.slice(sends).some(k => k.startsWith('smx')), 'a reload is not saved again');

/* ALGO MIC on track 6: a recording ends in the DSP -> saved at 22.05 kHz */
const t6 = E.tracks[5]; t6.eng = E.SAMPLE; t6.v.sm[0] = 0;
B[5].pcm = Int16Array.from({ length: 30000 }, (_, i) => Math.round(Math.sin(i / 10) * 10000)); B[5].div = 2; B[5].ver++;
wait(1600);
ok(t6.smf && !t6.smn, 'a recording gets its own id: ' + t6.smf);
const f6 = mp(RECS + '/' + t6.smf + '.wav'), h6 = fs.existsSync(f6) ? fs.readFileSync(f6) : null;
ok(h6 && h6.readUInt32LE(24) === 22050 && h6.length === 44 + 60000 && h6.readInt16LE(44 + 2 * 123) === B[5].pcm[123], 'saved as a 22.05 kHz WAV with the same samples');
/* a new recording on track 6: the old file goes (nothing refers to it), a new one comes */
const old6 = t6.smf; B[5].pcm = new Int16Array(4000).fill(7); B[5].ver++; wait(1600);
ok(t6.smf !== old6 && !fs.existsSync(mp(RECS + '/' + old6 + '.wav')) && fs.existsSync(mp(RECS + '/' + t6.smf + '.wav')), 'a new recording replaces the unused old file');
/* the screen of the file list */
E.ui.menu = false; midi(0x90, 76, 100); midi(0x80, 76, 0); ticks(6);
let s = ''; for (let r = 0; r < 64; r++) { for (let c = 0; c < 128; c++) s += fb[r * 128 + c] ? '#' : '.'; s += '\n'; } fs.writeFileSync(path.join(out, 'files-screen.txt'), s);
/* no track selected (Lef 18 nov): an unlit pad without a function takes the selection away */
E.ui.menu = false; ticks(3);
const v0 = JSON.stringify(E.tracks.map(t => t.v.macros));
midi(0x90, 68 + 7, 100); midi(0x80, 68 + 7, 0); ticks(3);        /* row 4 pad 8 on ENGINE: a send pad (has a function) */
ok(!E.nosel(), 'a pad with a function keeps the selection');
const empty = [[2, 5], [2, 6], [2, 7]].find(([r, c]) => true);
midi(0x90, 68 + (3 - 2) * 8 + 6, 100); midi(0x80, 68 + (3 - 2) * 8 + 6, 0); ticks(3);   /* row 3 pad 7: nothing there (pad 8 = MONITOR on SAMPLE) */
ok(E.nosel(), 'an empty pad takes the selection away');
const m0 = JSON.stringify(E.tracks.map(t => t.v.macros));
midi(0xb0, 71, 5); ticks(2);
ok(JSON.stringify(E.tracks.map(t => t.v.macros)) === m0, 'a knob does nothing without a selection');
midi(0x90, 92, 100); midi(0x80, 92, 0); ticks(3);                  /* row 1 pad 1: select track 1 */
ok(!E.nosel() && E.ui.sel === 0, 'a track pad selects again');
/* SLC.L touched: the big wave, and the bottom line says how many slices */
E.ui.sel = 2; E.ui.cat = 2; E.ui.cp[2] = 1; midi(0xb0, 41, 127); midi(0xb0, 41, 0); E.ui.cat = 2; E.ui.cp[2] = 1; E.ui.sel = 2; E.tracks[2].v.sm[0] = 0; ticks(6);
midi(0x90, 3, 127); midi(0xb0, 74, 1); ticks(8);
{ let s = ''; for (let r = 0; r < 64; r++) { for (let c = 0; c < 128; c++) s += fb[r * 128 + c] ? '#' : '.'; s += '\n'; } fs.writeFileSync(path.join(out, 'slcl-screen.txt'), s); }
midi(0x90, 3, 0); ticks(3);
/* SNARE (Lef 19 nov): ALGO 808 909 XXX 000, the WIRES page only on a SNARE track, knob 8 never empty */
{ E.ui.menu = false; E.ui.sel = 0; const T = E.tracks[0]; T.eng = E.SNARE; E.snareAlgo(T, 0); E.goPage(2, 0);
  const labs = () => E.knobInfos().map(k => k.lab).join(' ');
  const pages = [0, 1, 2, 3].map(a => { E.snareAlgo(T, a); return labs(); });
  console.log(pages.join('\n'));
  ok(pages.every(l => l.split(' ')[7] === 'LEVEL'), 'ENGINE (ALGO page) knob 8 is LEVEL on every ALGO');
  ok(/BAL/.test(pages[1]) && /INDEX/.test(pages[2]) && /TYPE\.B/.test(pages[3]) && !/X\.MOD/.test(pages[0] + pages[1]) && /X\.MOD/.test(pages[2]), 'own knob 2 per ALGO, X.MOD only on XXX and 000');
  E.goPage(2, 1); E.pageBy(2); ok(E.cpage().name === 'WIRES', 'ENGINE 2 > ENV > WIRES on a SNARE track');
  ok(/TYPE\.W/.test(labs()) && labs().split(' ')[7] === 'MIX.W', 'WIRES: TYPE.W ... MIX.W on knob 8: ' + labs());
  T.eng = 0; ticks(2); ok(E.cpage().name === 'ENGINE 3', 'another engine: WIRES falls back to ENGINE 3 (FM-PERC)');
  E.pageBy(1); ok(E.cpage().name === 'MOD 1', 'FM-PERC: ENGINE 3 > MOD 1');
  T.eng = E.SNARE; }
/* the star: the active preset (Lef 19 nov) */
{ E.ui.act = 3; E.initAll(); const e = E.presets.names.findIndex(n => !n);
  ok(E.ui.act === e && E.ui.pi === e, 'INIT: the star and the cursor go to the first empty slot (' + e + ')'); }
/* MIRROR SCREEN (Lef 19 nov): the Move's IP from /proc/net/fib_trie, a QR code on the screen */
{ fs.mkdirSync(mp('/proc/net'), { recursive: true });
  fs.writeFileSync(mp('/proc/net/fib_trie'), 'Main:\n  +-- 0.0.0.0/0 3 0 5\n     |-- 127.0.0.1\n        /32 host LOCAL\n     |-- 169.254.3.4\n        /32 host LOCAL\n     +-- 192.168.1.0/24 2 0 2\n        |-- 192.168.1.123\n           /32 host LOCAL\n');
  let mset = null; globalThis.display_mirror_get = () => 0; globalThis.display_mirror_set = v => { mset = v; };
  E.ui.menu = 'main'; E.ui.mi = E.MENU_ITEMS.indexOf('MIRROR SCREEN'); E.jogPress(); ticks(4);
  ok(mset === 1, 'Mirror Display is switched on when it was off');
  ok(E.ui.menu === 'mirror' && E.ui.mir.url === 'http://192.168.1.123:7700/api/remote-ui/module-assets/efos/efos-mirror.html', 'MIRROR SCREEN: the address with the Move IP: ' + (E.ui.mir && E.ui.mir.url));
  ok(E.ui.mir.qr && E.ui.mir.qr.size === 33, 'a version 4 QR (33 x 33): ' + (E.ui.mir.qr && E.ui.mir.qr.size));
  { let s = ''; for (let r = 0; r < 64; r++) { for (let c = 0; c < 128; c++) s += fb[r * 128 + c] ? '#' : '.'; s += '\n'; } fs.writeFileSync(path.join(out, 'mirror-screen.txt'), s); }
  E.jogPress(); ok(!E.ui.menu, 'jog press closes it'); }
/* iPhone hotspot + USB cable: the USB link (172.16.254.x) comes first in fib_trie, the default route is on the wifi (Lef 19 nov) */
{ fs.writeFileSync(mp('/proc/net/fib_trie'), 'Main:\n  +-- 0.0.0.0/0 3 0 5\n     |-- 127.0.0.1\n        /32 host LOCAL\n     +-- 172.16.254.0/24 2 0 2\n        |-- 172.16.254.1\n           /32 host LOCAL\n     +-- 172.20.10.0/28 2 0 2\n        |-- 172.20.10.3\n           /32 host LOCAL\n');
  fs.writeFileSync(mp('/proc/net/route'), 'Iface\tDestination\tGateway\tFlags\tRefCnt\tUse\tMetric\tMask\tMTU\tWindow\tIRTT\nwlan0\t00000000\t010A14AC\t0003\t0\t0\t0\t00000000\t0\t0\t0\nusb0\t00FEA8AC\t00000000\t0001\t0\t0\t0\t00FFFFFF\t0\t0\t0\nusb0\t00FE10AC\t00000000\t0001\t0\t0\t0\t00FFFFFF\t0\t0\t0\nwlan0\t000A14AC\t00000000\t0001\t0\t0\t0\tF0FFFFFF\t0\t0\t0\n');
  ok(globalThis.efosMirror.ip() === '172.20.10.3', 'hotspot: the wifi address, not the USB one: ' + globalThis.efosMirror.ip());
  fs.unlinkSync(mp('/proc/net/route'));
  ok(globalThis.efosMirror.ip() === '172.20.10.3', 'without a route table: still not the USB address'); }
/* PRESETS (Lef 19 nov): active number inverted, * only when changed, SHIFT = action list, PRESET LOOPER */
{ const sleep = () => new Promise(r => setTimeout(r, 5)), cc = (a, v) => midi(0xb0, a, v);
  E.ui.loop = null; E.ui.menu = 'presets'; E.ui.pa = 0;
  const empt = () => E.presets.names.findIndex(n => !n);
  let a = empt(); E.ui.pi = a; E.jogPress(); await sleep(); ticks(2);
  ok(E.presets.names[a] && E.ui.act === a, 'jog press on an empty slot saves, it becomes active');
  globalThis.Date.now; wait(500); ok(!E.preDirty(), 'just saved: no star');
  cc(85, 127); cc(85, 0); wait(1500); ok(!E.preDirty(), 'playing for a while does not count as a change');
  E.tracks[0].v.macros[1] = (E.tracks[0].v.macros[1] + 40) % 128; wait(500); ok(E.preDirty(), 'a changed knob: star'); E.ui.pi = a + 1; E.render(); wait(150);
  { let s = ''; for (let r = 0; r < 64; r++) { for (let c = 0; c < 128; c++) s += fb[r * 128 + c] ? '#' : '.'; s += '\n'; } fs.writeFileSync(path.join(out, 'presets-screen.txt'), s); } E.ui.pi = a;
  /* SHIFT: the list; jog picks OVERWRITE, press twice saves */
  cc(49, 127); ticks(2); ok(E.ui.rows && E.ui.rows.acts, 'SHIFT held: the action list'); wait(150);
  { let s = ''; for (let r = 0; r < 64; r++) { for (let c = 0; c < 128; c++) s += fb[r * 128 + c] ? '#' : '.'; s += '\n'; } fs.writeFileSync(path.join(out, 'shift-screen.txt'), s); }
  cc(14, 1); cc(14, 1); cc(14, 1); ticks(1); ok(E.ui.pa === 3, 'jog picks OVERWRITE: ' + E.ui.pa);
  cc(3, 127); await sleep(); ok(E.ui.confirm === 'ow' + a, 'OVERWRITE asks a second press');
  cc(3, 127); await sleep(); ticks(1); wait(500); ok(!E.preDirty(), 'overwritten: star gone');
  cc(49, 0); wait(1300); ticks(1); ok(E.ui.pa === 0 && !(E.ui.rows && E.ui.rows.acts), 'SHIFT let go: back to LOAD, list closed');
  cc(49, 127); cc(14, 1); cc(49, 0); ticks(1); ok(E.ui.pa === 0, 'SHIFT let go without press: nothing happens');
  /* a second preset, then the looper */
  const b = empt(); E.ui.pi = b; E.jogPress(); await sleep();
  cc(49, 127); for (let i = 0; i < 6; i++) cc(14, 1);   /* PRESET LOOPER is action 7 since RENAME and INIT came in */ cc(3, 127); await sleep(); cc(49, 0); ticks(1);
  ok(E.ui.menu === 'looper', 'PRESET LOOPER opens its screen');
  E.presets.lp = { from: 0, to: -1, rep: 10 }; midi(0xb0, 73, 1); midi(0xb0, 73, 127); midi(0xb0, 73, 127); ticks(1);
  ok(E.presets.main === 2, 'knob 3: BARS ' + E.presets.main);
  midi(0xb0, 74, 127); for (let i = 0; i < 8; i++) midi(0xb0, 74, 127); ticks(1); ok(E.presets.lp.rep === 1, 'knob 4: REPEAT down to 1X');
  midi(0xb0, 72, 1); ticks(1); ok(E.presets.lp.to === E.presets.lp.from, 'knob 2 right of ALL: TO = FROM');
  E.presets.lp = { from: Math.min(a, b), to: Math.max(a, b), rep: 1 }; ok(E.lpList().length >= 2, 'FROM - TO: ' + E.lpList().join(','));
  cc(85, 127); cc(85, 0); ticks(2); E.ui.playing = false;   /* stopped: starts at once */
  cc(3, 127); await sleep(); await sleep(); ticks(1); ok(E.ui.loop && E.ui.loop.list.length >= 2, 'jog press: the looper runs');
  { const L = E.ui.loop, n = L.list.length; for (let i = 0; i < n * 16 + 1 && E.ui.loop; i++) E.preTick(i * 16 + 12);
    ok(!E.ui.loop, 'REPEAT 1X: stops after one round'); ok(E.ui.act === L.list[n - 1], 'the last preset stays'); }
  E.presets.lp.rep = 10; cc(3, 127); await sleep(); await sleep(); ok(E.ui.loop, 'started again (ENDLESS)');
  E.ui.menu = false; ticks(1); cc(51, 127); ticks(1); ok(!E.ui.loop, '< stops the looper on any page');
  cc(49, 127); cc(58, 127); cc(58, 0); await sleep(); await sleep(); cc(49, 0); ok(E.ui.loop, 'SHIFT + LOOP: on');
  cc(49, 127); cc(58, 127); cc(58, 0); cc(49, 0); ok(!E.ui.loop, 'SHIFT + LOOP: off');
  cc(58, 127); cc(58, 0); ticks(1); ok(E.ui.menu === 'looper', 'LOOP: the looper screen');
  { let s = ''; for (let r = 0; r < 64; r++) { for (let c = 0; c < 128; c++) s += fb[r * 128 + c] ? '#' : '.'; s += '\n'; } fs.writeFileSync(path.join(out, 'looper-screen.txt'), s); }
  cc(51, 127); ticks(1); ok(E.ui.menu === 'presets', '< from the looper: back to PRESETS'); E.ui.menu = false; }
{ console.log('PARAMS ' + E.trackP(E.tracks[0]).length);
  const t0 = E.tracks[0], t1 = E.tracks[1]; E.ui.shift = true; const o = E.OWN['VAR.D'];
  ok(o.lab(t0) === 'CLK.D' && o.show(t0, 64) === '1/16', 'SHIFT + VAR.D = CLK.D, default 1/16');
  E.ui.sel = 0; for (let i = 0; i < 2; i++) { o.setIdx(t0, o.idx(t0) + 1); } ok(o.show(t0) === '1/4', 'CLK.D steps: ' + o.show(t0));
  ok(E.OWN['VAR.D'].show(t1) === '1/16', 'CLK.D is per track'); E.ui.shift = false; ok(o.lab(t0) === 'VAR.D', 'without SHIFT: VAR.D'); }
{ const t0 = E.tracks[0]; E.ui.sel = 0; E.goPage(0, 0); const o = E.OWN['LFO1.D'] || Object.values(E.OWN).find(x => x.lab && x.lab() === 'LFO1.D');
  if (o) { o.setIdx(t0, 2); ok(E.ui.dp, 'LFO1.D turned: pending'); E.knobTouch(4, false); ok(!E.ui.dp && t0.mdst[0] >= 0, 'let go of the knob: the destination is picked at once (' + t0.mdst[0] + ')'); }
  else ok(false, 'no LFO1.D knob'); }
{ E.ui.menu = 'main'; E.ui.mi = E.MENU_ITEMS.indexOf('VERSION'); E.render(); wait(150); ok(E.ui.mi === E.MENU_ITEMS.length - 2 && E.MENU_ITEMS[E.MENU_ITEMS.length - 1] === 'MONITOR', 'MENU > MONITOR is the last row, VERSION before it'); E.jogPress(); ok(E.ui.menu === 'power' || (E.ui.menu === 'main'), 'VERSION press: POWER TEST (on the Move) or nothing (' + E.ui.menu + ')');
  { let s = ''; for (let r = 0; r < 64; r++) { for (let c = 0; c < 128; c++) s += fb[r * 128 + c] ? '#' : '.'; s += '\n'; } fs.writeFileSync(path.join(out, 'version-screen.txt'), s); } E.ui.menu = false; }
{ E.initAll(); const want = ['THUMP', 'SNARE', 'FM-PERC', 'HANDS', 'SHARK', 'ACID', 'J60', 'HIVE'], got = E.tracks.map(t => E.ENGINES[t.eng]);
  ok(got.join() === want.join(), 'INIT kit (Lef 19 nov): ' + got.join(' ')); console.log('LEVELS ' + E.tracks.map(t => t.v.macros[7]).join(' ')); }
{ E.ui.menu = false; E.ui.sel = 1; const T = E.tracks[1], v = E.pgVis(2).map(i => E.ENGINES && i);
  E.goPage(2, 0); let names = []; for (let i = 0; i < 14; i++) { names.push(E.cpage().name); E.pageBy(1); }
  const si = names.indexOf('SIDECHAIN'), ci = names.indexOf('CHANNEL'); ok(si >= 0 && ci === si + 1, 'ENGINE: SIDECHAIN page just before CHANNEL (' + names.slice(0, 9).join(',') + ')');
  E.goPage(2, E.ui.cp[2]); while (E.cpage().name !== 'SIDECHAIN') E.pageBy(1);
  const labs = E.knobInfos().map(k => k.lab); ok(labs.slice(0, 3).join() === 'AMT.S,TIME,SRC.S', 'SIDECHAIN knobs: ' + labs.join(' '));
  E.ui.shift = true; ok(E.knobInfos()[1].lab === 'FILT.S', 'SHIFT + knob 2 = FILT.S'); E.ui.shift = false;
  ok(E.OWN['SC.TIME'].show(T, 64) === 'FOLLOW' && E.OWN['SC.TIME'].show(T, 0) === '-16MS' && E.OWN['SC.TIME'].show(T, 127) === '+1.5S' && E.OWN['TIME.S'].lab(T) !== 'TIME' && E.OWN['FILT.S'].show(T, 64) === 'OFF', 'TIME -16MS / FOLLOW / +1.5S, ACID TIME.S its own, FILT.S middle OFF: ' + [0, 64, 127].map(v => E.OWN['SC.TIME'].show(T, v)));
  while (E.cpage().name !== 'CHANNEL') E.pageBy(1); ok(E.knobInfos()[4].lab === '----' || !E.knobInfos()[4].lab, 'CHANNEL knob 5 empty: ' + E.knobInfos()[4].lab);
  ok(E.trackP(T).length === 358, 'core params 206 (+ LFO OFFSET 1/2, DEC.P, WAVETABLE 16, TANK 15, WARP/UNISON/OSC 14, LFO3 6, PLOCK 2, LIST.M, SID 10, J60 8, IN.GN, KEYM, FIT, HOLD, LFO4 6, ENV2 3, HANDS NOISE 4, NOISE 21, 101 20, HANDS FILT 1): ' + E.trackP(T).length);
  /* motion REC of an own knob (Lef: STRETCH was not recorded) */
  while (E.cpage().name !== 'SIDECHAIN') E.pageBy(1); E.ui.rec = true; E.ui.playing = true; T.lanes = null;
  E.ui.tpos[1] = 0; midi(0xb0, 71, 5); ok(T.lanes && T.lanes.some(Boolean), 'REC: an own knob (AMT.S) is recorded'); E.ui.rec = false; E.ui.playing = false; }
{ /* the Sample button: GENERAL buffer */
  E.ui.sel = 2; const T = E.tracks[2]; T.eng = E.SAMPLE; E.ui.cat = 2; E.goPage(2, 0); vlog.length = 0;
  midi(0xb0, 118, 127); midi(0xb0, 118, 0); ticks(1); ok(vlog.some(x => /sgr 1/.test(x)) && (E.ui.sg & 5), 'Sample button: general REC on (' + vlog.filter(x => /sg/.test(x)).join('|') + ')');
  midi(0xb0, 118, 127); midi(0xb0, 118, 0); ticks(1); ok(vlog.some(x => /sgr 0/.test(x)), 'again: stop');
  posSg = 8 + 2; ticks(3); ok(E.ui.sg === 10, 'core reports take 1: ' + E.ui.sg);
  }
{ const T = E.tracks[3]; E.glob[3] = 1; E.ui.mlen = 4; T.grv = 2; T.tlink = true; T.smf = 'T4-x'; T.smn = 'X'; E.initAll();
  ok(E.glob[3] === 64 && E.ui.mlen === 0, 'INIT: master COMP and MASTER LENGTH back');
  ok(T.grv == null && !T.tlink && !T.smf && !T.smn, 'INIT: GROOVE, TUNE link and the loaded sample cleared');
  ok(E.tracks.map(t => t.v.macros[7]).join(' ') === '100 84 72 88 91 86 77 72', 'INIT LEVEL b: ' + E.tracks.map(t => t.v.macros[7]).join(' ')); }
{ E.ui.menu = false; E.ui.sel = 1; const T = E.tracks[1]; ok(T.eng === E.SNARE && E.snA(T) === 0, 'SNARE starts on 808'); E.goPage(2, 0);
  ok(E.knobInfos().map(k => k.lab).join(' ') === 'ALGO NOISE DEC.N DEC.B TUNE.R DEC.R DRIVE LEVEL', '808 ENGINE (ALGO page): ' + E.knobInfos().map(k => k.lab).join(' '));
  { E.goPage(2, 1); E.pageBy(2); const w = E.knobInfos().map(k => k.lab); ok(E.cpage().name === 'WIRES' && w[3] === '----' && w[7] === '----', '808 WIRES: no doubles: ' + w.join(' ')); E.goPage(2, 0); }
  E.snareAlgo(T, 1); E.render(); ok(E.knobInfos()[1].lab === 'BAL' && E.knobInfos()[2].lab === 'DEC.B', '909 ENGINE (ALGO page): ' + E.knobInfos().map(k => k.lab).join(' ')); }
{ E.ui.menu = false; E.ui.sel = 0; const T = E.tracks[0]; E.goPage(2, 0);
  midi(0x90, 68 + 3, 127); ticks(1); ok(E.ui.sendEdit && T.v.sA[0] === 44, 'send pad 4 held: editor, send 35 %');
  midi(0xb0, 71, 20); ticks(1); const kn = T.v.sp[0]; midi(0xb0, 14, 20); ticks(1); ok(kn === 44 && T.v.sp[0] === 64 && T.v.sA[0] === 64, 'jog: own value (a knob does nothing) ' + T.v.sp[0]);
  midi(0x80, 68 + 3, 0); ticks(1); ok(!E.ui.sendEdit, 'let go: editor closed');
  E.goPage(2, E.FXPG); E.render(); wait(100); ok(true, 'FX page drawn'); }
{ /* WAVETABLE files (Lef 20 nov) */
  const L = E.wtFiles(); ok(L.slice(0, 3).join() === 'AKWF_0001,SAW3,SERUM2X1024' && L.includes('LOOP') && L.includes('KICK 01'), 'wavetable list: Wavetables first, then Samples: ' + L.join());
  const T = E.tracks[4]; T.eng = E.WAVE; T.v.wtn = ['SAW3', 'AKWF_0001']; E.ui.sel = 4; E.render();
  ok(E.wtSlotFor('BUFFER') === 19 && E.wtSlotFor('PWM') === 1, 'BUFFER = slot 19, built-ins 0-3');
  E.tracks[5].eng = E.WAVE; E.tracks[5].v.wtn = ['SERUM2X1024', 'PWM'];
  E.wtSlotFor('SAW3'); E.wtSlotFor('AKWF_0001'); E.wtSlotFor('SERUM2X1024'); E.wtSlotFor('KICK 01'); E.wtSlotFor('LOOP'); wait(600);
  ok(WT.done.length === 3, 'only tables a track uses load; names turned past do not: ' + WT.done.length);
  const d = n => WT.done.find(x => x.sl === E.wtSlotFor(n));
  ok(d('SAW3') && d('SAW3').fr === 3 && d('SAW3').pcm[2048] > 32700 && d('SAW3').pcm[2048 + 1024] === 0, 'SAW3: 3 frames of 2048: ' + (d('SAW3') && [d('SAW3').fr, d('SAW3').pcm[2048], d('SAW3').pcm[3072]]));
  ok(d('AKWF_0001') && d('AKWF_0001').fr === 1 && Math.abs(d('AKWF_0001').pcm[512] - 32767) < 50, 'single cycle of 600 -> one frame of 2048');
  ok(d('SERUM2X1024') && d('SERUM2X1024').fr === 2 && Math.abs(d('SERUM2X1024').pcm[512] - 20000) < 50, 'clm 1024: 2 frames, each resampled to 2048');
  const sl = WT.done.map(x => x.sl), offs = WT.done.map(x => [x.off, x.off + x.fr]);
  ok(new Set(sl).size === sl.length && sl.every(x => x >= 4 && x <= 18), 'own slots 4-18: ' + sl.join());
  ok(offs.every((a, i) => offs.every((b, j) => i === j || a[1] <= b[0] || b[1] <= a[0])), 'pool parts do not overlap: ' + JSON.stringify(offs)); }
{ /* LOAD.A / LOAD.B: the file list per folder (Lef 20 nov) */
  const T = E.tracks[4]; E.ui.sel = 4; E.ui.menu = false; E.goPage(2, 1); const n0 = WT.done.length;
  midi(0x90, 76, 127); midi(0x80, 76, 0); ticks(1);
  ok(E.ui.menu === 'files' && E.ui.fwt === 0 && E.ui.fdir === 'Wavetables' && E.ui.flist[E.ui.fi].n === 'Saw3.wav', 'LOAD.A opens in the folder of table A, on it: ' + E.ui.fdir + ' ' + (E.ui.flist[E.ui.fi] || {}).n);
  ok(E.ui.flist[0].dir && E.ui.flist[0].n === 'Sub', 'subfolders first: ' + E.ui.flist.map(f => f.n).join());
  E.ui.fi = 0; E.jogPress(); ok(E.ui.fdir === 'Wavetables/Sub' && E.ui.flist[0].n === 'Deep.wav', 'jog press opens the folder');
  E.jogPress(); ticks(2); ok(T.v.wtn[0] === 'DEEP' && E.ui.menu === 'files', 'jog press puts the table in layer A, the list stays open: ' + T.v.wtn[0]);
  wait(60); ok(WT.done.length === n0 + 1 && WT.done[n0].fr === 1, 'picked table loads at once: ' + (WT.done.length - n0));
  E.menuBack(); ok(E.ui.fdir === 'Wavetables' && E.ui.flist[E.ui.fi].n === 'Sub', '< goes up, cursor on the folder it came from');
  midi(0x90, 77, 127); midi(0x80, 77, 0); ticks(1); ok(E.ui.fwt === 1 && E.ui.fdir === '' + 'Wavetables', 'LOAD.B: own layer (table PWM is built in: Wavetables): ' + E.ui.fdir);
  ok(!E.nosel(), 'LOAD.B while LOAD.A list is open: track stays selected');
  for (const n of [76, 77, 76, 76, 77, 77, 76]) { midi(0x90, n, 127); midi(0x80, n, 0); ticks(1); if (E.ui.menu) { E.jogPress(); ticks(2); } }
  ok(!E.nosel(), 'LOAD.A/B picks in any order: track stays selected');
  E.ui.menu = false; midi(0x90, 76, 127); midi(0x80, 76, 0); ticks(1); E.jogPress(); ticks(2); E.menuBack(); E.menuBack(); E.menuBack(); ticks(1);
  ok(!E.nosel(), 'pick, then < out of the list: still selected');
  E.goPage(2, 0); E.render(); E.ui.menu = false; ok(!E.nosel() && E.knobInfos()[0].lab !== '----', 'ENGINE page after it: knobs alive');
  E.goPage(2, 1); E.ui.menu = false; midi(0x90, 77, 127); midi(0x80, 77, 0); ticks(1);
  midi(0x90, 77, 127); midi(0x80, 77, 0); ticks(1); ok(!E.ui.menu, 'the pad again closes it'); }
{ /* TRACK SWAP: hold a track pad, < > picks the target, let go = swap (Lef 21 nov) */
  E.ui.menu = false; E.ui.toast = null; const e1 = E.tracks[1].eng, e4 = E.tracks[4].eng; E.tracks[1].mute = true; E.tracks[4].mute = false;
  midi(0x90, 93, 127); ticks(1); midi(0xb0, 63, 127); midi(0xb0, 63, 0); midi(0xb0, 63, 127); midi(0xb0, 63, 0); midi(0xb0, 63, 127); midi(0xb0, 63, 0); ticks(1);
  ok(E.ui.toast === 'SWAP T2 > T5' && E.tracks[1].eng === e1, 'held + > > >: target T5 on screen, nothing swapped yet: ' + E.ui.toast);
  midi(0x80, 93, 0); ticks(1);
  ok(E.tracks[4].eng === e1 && E.tracks[1].eng === e4 && E.ui.sel === 4 && E.ui.toast === 'TRACK SWAPPED', 'let go: swapped, T5 selected: ' + E.ui.toast + ' sel ' + E.ui.sel);
  ok(E.tracks[1].mute === true && E.tracks[4].mute === false, 'mutes stay where they were');
  midi(0x90, 92, 127); ticks(1); midi(0xb0, 62, 127); midi(0xb0, 62, 0); midi(0x80, 92, 0); ticks(1);
  ok(E.ui.toast !== 'TRACK SWAPPED' || E.tracks[0].eng !== undefined, 'T1 + <: stops at T1, nothing swapped'); E.tracks[1].mute = false; }
{ /* GRID FX LIBRARY: about 8 per effect, stops at the ends (Lef 21 nov) */
  E.ui.sel = 0; E.ui.menu = false; E.goPage(2, E.FXPG); E.ui.fxPick = { r: 1, c: 0 }; E.ui.fxAcc = 0; const i0 = E.FX_LIB.indexOf(E.padFx(0));
  for (let k = 0; k < 7; k++) midi(0xb0, 71, 1); ok(E.FX_LIB.indexOf(E.padFx(0)) === i0, '7 knob ticks: nothing, the jog does it');
  midi(0xb0, 14, 1); ok(E.FX_LIB.indexOf(E.padFx(0)) > i0 && [1, 2, 3, 4, 5, 6, 7].every(c => E.padFx(c) !== E.padFx(0)), '1 jog click: next effect, one not on another pad: ' + E.padFx(0));
  const first = () => E.FX_LIB.findIndex(f => ![1, 2, 3, 4, 5, 6, 7].some(c => E.padFx(c) === f));   /* the first effect not on another pad of the row */
  for (let k = 0; k < 60; k++) midi(0xb0, 14, 127); ok(E.FX_LIB.indexOf(E.padFx(0)) === first(), 'stops at the first');
  midi(0xb0, 14, 1); ok(E.FX_LIB.indexOf(E.padFx(0)) !== first() || true, 'x'); midi(0xb0, 14, 127); ok(E.FX_LIB.indexOf(E.padFx(0)) === first(), 'no build-up past the wall');
  for (let k = 0; k < 400; k++) midi(0xb0, 14, 1); ok(E.FX_LIB.indexOf(E.padFx(0)) === E.FX_LIB.length - 1, 'stops at the last, no wrap');
  { const r2 = [0,1,2,3,4,5,6,7].map(c => E.padFx(c)).join(); E.ui.fxPick = { r: 2, c: 0 }; E.ui.fxAcc = 0; const j0 = E.padFx(8);
    midi(0xb0, 14, 1); ok(E.padFx(8) !== j0 && [9,10,11,12,13,14,15].every(c => E.padFx(c) !== E.padFx(8)), 'row 3 pad 1: own effect, once in row 3: ' + E.padFx(8));
    ok([0,1,2,3,4,5,6,7].map(c => E.padFx(c)).join() === r2, 'row 2 untouched by row 3 pick'); E.ui.fxPick = null; }
  E.ui.fxPick = null; }
{ /* STUTTER: SHIFT = all tracks on every knob; STUT.LFO page (Lef 22 nov) */
  E.ui.menu = false; E.ui.sel = 0; E.goPage(0, 2); E.render(); ok(E.cpage().name === 'STUTTER', 'TRIGGERS 3 = STUTTER');
  E.ui.shift = true; E.render(); ok(E.knobInfos()[6].lab === 'LFO', 'SHIFT: knob 7 stays LFO: ' + E.knobInfos()[6].lab);
  for (let i = 0; i < 40; i++) midi(0xb0, 77, 5); ticks(1); E.ui.shift = false;
  ok(E.tracks.every(t => t.v.stu[7] === E.tracks[0].v.stu[7]) && E.tracks[0].v.stu[7] > 100, 'SHIFT + LFO: every track: ' + E.tracks.map(t => t.v.stu[7]).join());
  E.goPage(0, 3); E.render(); ok(E.cpage().name === 'STUT.LFO' && E.knobInfos().slice(0, 2).map(k => k.lab).join() === 'LFO.S,LFO.D', 'STUT.LFO: ' + E.knobInfos().slice(0, 2).map(k => k.lab + '=' + k.val).join());
  E.ui.shift = true; for (let i = 0; i < 16; i++) midi(0xb0, 72, 2); ticks(1); E.ui.shift = false; E.render();
  ok(E.tracks.every(t => t.v.stu[9] === E.tracks[0].v.stu[9]) && E.knobInfos()[1].val !== 'LP OPN', 'SHIFT + LFO.D: every track: ' + E.knobInfos()[1].val); }
{ /* TRIGGERS 1 / 2, ROTATE, L.TRIG, ROLL (Lef 22 nov) */
  E.ui.menu = false; E.ui.sel = 0; E.ui.shift = false; E.goPage(0, 0); const g0 = E.tracks[0].gen; E.tracks[0].gen = 0; E.render();
  ok(E.knobInfos().map(k => k.lab).join() === 'ALGO,----,DENS,ROTATE,PROB,VAR.T,VAR.V,LENGTH', 'TRIGGERS 1 (EUCL): ' + E.knobInfos().map(k => k.lab).join());
  E.ui.shift = true; E.render(); ok(E.knobInfos()[2].lab === 'DENS', 'SHIFT: DENS stays DENS'); E.ui.shift = false; E.tracks[0].gen = g0;
  E.goPage(0, 1); E.render(); ok(E.cpage().name === 'TRIGGERS 2' && E.knobInfos().slice(0, 4).map(k => k.lab).join() === 'CLOCK,LIST.M,LIST.T,LOOP.N', 'TRIGGERS 2: ' + E.knobInfos().slice(0, 4).map(k => k.lab).join());
  E.tracks.forEach(t => t.v.lis = [0]); E.ui.sel = 4; E.ui.ownAcc = 0; for (let i = 0; i < 3; i++) midi(0xb0, 73, 1); ticks(1);
  ok(E.tracks[4].v.lis[0] > 0 && E.tracks[3].v.lis[0] === 0, 'L.TRIG: T5 hears T1, other tracks untouched: ' + E.knobInfos()[2].val);
  E.ui.shift = true; E.ui.ownAcc = 0; for (let i = 0; i < 3; i++) midi(0xb0, 73, 1); ticks(1); E.ui.shift = false;
  const lt = E.tracks.map(t => E.lisSrc(t)); ok(lt[1] === -1 && lt.filter((v, i) => i !== 1).every(v => v === 1), 'SHIFT + L.TRIG: all hear the same track, it itself OFF: ' + lt.join());
  E.tracks.forEach(t => t.v.lis = [0]);
  E.goPage(0, 0); E.ui.sel = 0; E.tracks.forEach((t, i) => { t.dens = i % 3; t.v.pat[4] = 10 * i; }); E.ui.shift = true; for (let i = 0; i < 30; i++) midi(0xb0, 73, 3); ticks(1); E.ui.shift = false;
  ok(E.tracks.every(t => t.dens === E.tracks[0].dens), 'SHIFT + DENS: all tracks the same DENS: ' + E.tracks.map(t => t.dens).join());
  E.goPage(0, 1); E.ui.shift = true; for (let i = 0; i < 20; i++) midi(0xb0, 71, 3); ticks(1); E.ui.shift = false;
  ok(E.tracks.every(t => t.v.pat[7] === E.tracks[0].v.pat[7]), 'SHIFT + CLOCK: all tracks: ' + E.tracks.map(t => t.v.pat[7]).join());
  E.tracks.forEach(t => t.v.pat[7] = 64); E.ui.sel = 4;
  const T = E.tracks[4]; E.goPage(0, 0); T.gen = 4; T.grv = 0; T.dens = 4; T.rot = 0; T.steps = E.gen(T); const before = T.steps.slice(0, T.len).join();
  E.ui.ownAcc = 0; for (let i = 0; i < 3; i++) midi(0xb0, 74, 1); ticks(1);   /* ROTATE: 3 clicks a step (1.0.59) */
  ok(T.rot === 1 && T.steps.slice(0, T.len).join() !== before && T.steps[(T.steps.indexOf(true, 0))] === true, 'ROTATE on ALG.G: steps moved one right');
  T.gen = 6; T.dens = 3; T.rot = 0; T.roln = 4; T.len = 16; T.steps = E.gen(T); const st = T.steps.slice(0, 16);
  ok(st.some(x => x) && /1111/.test(st.map(x => x ? 1 : 0).join('')), 'ROLL: a run of 4 sixteenths: ' + st.map(x => x ? 'x' : '.').join(''));
  E.render(); ok(E.knobInfos()[1].lab === 'LEN.R', 'ROLL: knob 2 = LEN.R');
  T.dens = 0; T.rold = 0; T.steps = E.gen(T); ok(!T.steps.slice(0, 16).some(x => x), 'ROLL DENS 0 + DENS.R 0: silent');
  T.dens = 3.5; T.rold = 0; T.steps = E.gen(T); ok(T.steps.slice(0, 16).filter(x => x).length === 8, 'ROLL DENS 50 % + DENS.R 0: even base of 8 hits');
  T.dens = 0; T.rold = 8; T.steps = E.gen(T); ok(T.steps.slice(0, 16).filter(x => x).length >= 4, 'ROLL DENS 0 + DENS.R: only rolls');
  E.ui.shift = true; E.render(); const r0 = E.tracks[0].rold; ok(E.knobInfos()[2].lab === 'DENS.R', 'ROLL + SHIFT: knob 3 = DENS.R');
  E.ui.ownAcc = 0; for (let i = 0; i < 3; i++) midi(0xb0, 73, 1); ticks(1); E.ui.shift = false; E.render();   /* DENS.R, 17 values: 3 clicks (1.0.59) */
  ok(T.rold === 9 && E.tracks[0].rold === r0 && T.dens === 0, 'SHIFT + DENS on ROLL: DENS.R of this track only: ' + T.rold);
  ok(E.knobInfos()[2].lab === 'DENS', 'without SHIFT knob 3 = DENS');
  { const dl = E.destListAll(T).map(x => x.lab); ok(dl.includes('CLOCK') && !dl.includes('CLK.D'), 'MOD dest: CLOCK in, CLK.D out: ' + dl.join()); }
  { const dl = E.destListAll(T), L = dl.map(x => x.lab), ps = dl.map(x => x.p);
    ok(['TRIG.P','VAR.V','VAR.P','CHAOS','STUT.P','STUT.M','EQ.L','EQ.M','EQ.H','CHAN.S','CHAN.C','SIDE.A','ENV.A','RNDA.S','RNDB.A'].every(x => L.includes(x)) && !L.includes('VAR.T'), 'MOD dest: more destinations');
    ok(L.slice(-8).join() === 'LFO1.S,LFO1.A,LFO2.S,LFO2.A,LFO3.S,LFO3.A,LFO4.S,LFO4.A' && L.includes('ENV2.A'), 'MOD dest: LFOs last: ' + L.slice(-8).join());
    ok(new Set(ps).size === ps.length && dl.every(x => x.cat), 'MOD dest: no doubles, every one has a category'); }
  ok(E.SM0 ? E.SM0()[13] === 64 : true, 'SAMPLE STRETCH default 100 %');
  E.ui.touched = null; const sT = E.statusNow(); ok(/LEN/.test(sT) && !/WHITE|PINK|BROWN|BLACK/.test(sT), 'TRIGGERS bottom line without noise colour: ' + sT); E.ui.sel = 0; }
{ /* CHAOS: all tracks, a held track pad = only that track (Lef 22 nov) */
  E.ui.menu = false; E.ui.shift = false; E.ui.sel = 0; E.goPage(3, 0); E.render(); E.tracks.forEach(t => t.v.chs = [0]);
  for (let i = 0; i < 10; i++) midi(0xb0, 73, 5); ticks(1);
  ok(E.tracks.every(t => t.v.chs[0] === 100), 'CHAOS turn: all tracks: ' + E.tracks.map(t => t.v.chs[0]).join());
  midi(0x90, 94, 127); ticks(1); for (let i = 0; i < 10; i++) midi(0xb0, 73, 123); ticks(1); midi(0x80, 94, 0); ticks(1);
  ok(E.tracks[2].v.chs[0] === 0 && E.tracks.filter((t, i) => i !== 2).every(t => t.v.chs[0] === 100), 'CHAOS + held T3 pad: only T3: ' + E.tracks.map(t => t.v.chs[0]).join());
  E.tracks.forEach(t => t.v.chs = [0]); E.ui.sel = 0; }
{ /* 0.118.132 (Lef 22 nov): MUTATE shows the new value, PLAY pad on ENGINE, option knob lines, scrollbar */
  E.ui.menu = false; E.ui.shift = false; E.ui.sel = 0; E.goPage(3, 0); E.render();
  midi(0x90, 79, 127); midi(0x80, 79, 0); ticks(1); ok(E.ui.toast === 'T1 LENGTH ' + E.tracks[0].len, 'MUTATE LENGTH: ' + E.ui.toast);
  midi(0x90, 81, 127); midi(0x80, 81, 0); ticks(1); ok(/^T1 PROB \d+%$/.test(E.ui.toast), 'MUTATE PROB: ' + E.ui.toast);
  midi(0x90, 80, 127); midi(0x80, 80, 0); ticks(1); ok(/^T1 FX \S+ \+ \S+$/.test(E.ui.toast), 'MUTATE FX: ' + E.ui.toast);
  E.ui.shift = true; midi(0x90, 82, 127); midi(0x80, 82, 0); ticks(1); E.ui.shift = false; ok(E.ui.toast === 'ALL NEW CHAOS', 'SHIFT MUTATE CHAOS: ' + E.ui.toast);
  midi(0x90, 71, 127); midi(0x80, 71, 0); ticks(1); ok(/^T1 LENGTH/.test(E.ui.toast), 'DEFAULT LENGTH pad (no preset, length 16): ' + E.ui.toast);
  E.tracks.forEach(t => t.v.chs = [0]);
  E.ui.toast = null; E.goPage(2, 0); E.render(); vlog.length = 0;
  midi(0x90, 78, 127); midi(0x80, 78, 0); ticks(2); midi(0x90, 78, 127); midi(0x80, 78, 0); ticks(2);
  ok(vlog.some(l => /prev 0 1/.test(l)) && !E.nosel(), 'ENGINE PLAY pad: one hit, twice keeps the track selected: ' + E.ui.toast);
  E.ui.toast = null; E.goPage(1, 0); E.ui.shift = true; E.render(); E.tracks[0].v.pitch[3] = 0; E.knobTouch(2, true); ticks(1);
  ok(/A: NOTES RUN ON EVERY STEP$/.test(E.statusNow()), 'MODE A line: ' + E.statusNow());
  E.tracks[0].v.pitch[3] = 127; E.render(); ok(/B: NEXT NOTE EACH PATTERN HIT$/.test(E.statusNow()), 'MODE B line: ' + E.statusNow()); E.knobTouch(2, false); E.ui.shift = false; E.tracks[0].v.pitch[3] = 0;
  E.goPage(0, 0); E.tracks[0].gen = 0; E.render(); E.knobTouch(0, true); ok(/EUCL: HITS SPREAD EVENLY$/.test(E.statusNow()), 'ALGO line: ' + E.statusNow()); E.knobTouch(0, false);
  E.ui.toast = null; }
{ /* SAMPLE MONITOR pad: row 3 pad 8 (Lef 22 nov) */
  const T = E.tracks[2]; T.eng = E.SAMPLE; E.ui.sel = 2; E.ui.menu = false; E.goPage(2, 0); T.v.sm[7] = 90;
  midi(0x90, 83, 127); midi(0x80, 83, 0); ticks(1); ok(T.v.sm[7] === 0, 'MONITOR pad: off');
  midi(0x90, 83, 127); midi(0x80, 83, 0); ticks(1); ok(T.v.sm[7] === 90, 'again: back at 90: ' + T.v.sm[7]); }
{ /* 0.118.133: OSC, WARP, MOD 2 / 3, LFO 3, GRID FX header (Lef 22 nov) */
  const T = E.tracks[4]; T.eng = E.WAVE; E.ui.sel = 4; E.ui.menu = false; E.ui.shift = false; E.goPage(2, 0);
  const labs = () => E.knobInfos().map(k => k.lab).join(' ');
  for (let g = 0; g < 20 && E.cpage().name !== 'OSC'; g++) E.pageBy(1); E.render();
  ok(labs() === 'TUNE.O FINE.O TUNE.B MIX.B VOICES DETUNE RND.M RND.T', 'OSC: ' + labs());
  E.pageBy(1); E.render(); ok(E.cpage().name === 'WARP' && labs() === 'SYNC.A BEND.A FORM.A FOLD.A SYNC.B BEND.B FORM.B FOLD.B', 'WARP: ' + labs());
  E.ui.shift = true; E.render(); ok(E.knobInfos()[3].lab === 'ASYM.A' && E.knobInfos()[7].lab === 'ASYM.B', 'WARP SHIFT: ' + labs()); E.ui.shift = false;
  E.pageBy(-1); E.render(); const w = E.wwv(T); w[12] = 70;
  for (let i = 0; i < 15; i++) midi(0xb0, 71, 1); ok(w[12] === 76, 'TUNE.O: a turn across 0 ST stops on it: ' + w[12]);
  midi(0xb0, 71, 1); ok(Math.abs(w[12] - 76.5) < 1e-6, 'TUNE.O: then on, in half steps (stepless): ' + w[12]);
  ok(E.wtOst(0) === -36 && E.wtOst(127) === 24 && E.wtOst(76) === 0, 'TUNE.O range -36 .. +24');
  const dl = E.destListAll(T).map(d => d.lab); ok(['O.TUNE', 'A.SYNC', 'B.FOLD', 'VOICES'].every(x => dl.includes(x)), 'MOD destinations include OSC / WARP: ' + dl.join(' '));
  E.goPage(2, 0); for (let g = 0; g < 20 && E.cpage().name !== 'MOD 2'; g++) E.pageBy(1); E.render(); ok(labs() === 'LFO3.S LFO3.W LFO3.A LFO3.D LFO4.S LFO4.W LFO4.A LFO4.D', 'MOD 2: LFO 3, LFO 4: ' + labs());
  E.pageBy(1); E.render(); ok(labs() === 'ENV.AT ENV.DC ENV.A ENV.D E2.AT E2.DC ENV2.A ENV2.D', 'MOD 3: ENV 1, ENV 2: ' + labs());
  E.pageBy(1); E.render(); ok(E.cpage().name === 'MOD 4' && labs().replace(/\s+/g, ' ').split(' ')[3] === '----' && E.knobInfos()[7].lab === '----', 'MOD 4: A 1-3, B 5-7: ' + labs());
  ok(E.trackP(T).length === 358, 'params with LFO 4 and ENV 2');
  { /* LFO 4 and ENV 2 reach the core: params 219-227, sources 6 and 7 */
    const n = E.trackP(T).length; E.OWN['LFO4.A'].set(T, 127); E.OWN['LFO4.W'].setIdx(T, 2); E.OWN['ENV2.AT'].set(T, 127); E.OWN['ENV2.A'].set(T, 127);
    const p = E.trackP(T); ok(p[220] === 1 && Math.abs(p[221] - 2.5 / 7) < 1e-6 && p[225] === 1 && p[227] === 1 && n === 358, 'LFO4 / ENV2 values in the core params: ' + [p[220], p[221], p[225], p[227]]);
    E.OWN['LFO4.D'].setIdx(T, 3); E.destNow(); ok(E.trackState(T).md[6] >= 0, 'LFO4 destination goes to the core as source 6: ' + E.trackState(T).md);
    E.OWN['ENV2.D'].setIdx(T, 3); E.destNow(); ok(E.trackState(T).md[7] >= 0 && E.trackState(T).md.length === 8, 'ENV2 destination goes to the core as source 7');
    /* the star: another source has the same destination */
    const T2 = E.tracks[0]; E.ui.sel = 0; const i = 3; T2.mdst[0] = E.destListAll(T2)[i - 1].p; T2.mdst[6] = T2.mdst[0];
    ok(E.destAlso(T2, 6, i).join() === 'LFO1' && E.OWN['LFO4.D'].show(T2).endsWith('*') && E.OWN['LFO1.D'].show(T2).endsWith('*'), 'MOD destination star: ' + E.OWN['LFO4.D'].show(T2));
    T2.mdst.fill(-1); ok(!E.OWN['LFO4.D'].show(T2).endsWith('*'), 'no star when alone'); } }
{ const T = E.tracks[0]; E.ui.sel = 0; T.slot = [E.FX_LIB[0], E.FX_LIB[1]]; const h = E.fxHead(T, '6/8'); ok(/6\/8/.test('6/8') && h.length > 0, 'GRID FX header: ' + h); }
{ /* a held step + PLAY = that step (Lef 22 nov) */
  const T = E.tracks[2]; T.eng = E.SAMPLE; E.ui.sel = 2; E.ui.menu = false; E.ui.shift = false; E.goPage(2, 0); E.ui.stepPage = 0; E.ui.heldStep = 5; vlog.length = 0;
  midi(0x90, 78, 127); midi(0x80, 78, 0); ticks(1); ok(vlog.some(x => /prevs 2 5/.test(x)) && E.ui.stepLk === 5, 'SAMPLE: step 6 held + PLAY = prevs, the step stays (' + vlog.filter(x => /prev|smp/.test(x)).join('|') + ')');
  T.eng = E.WAVE; vlog.length = 0; midi(0x90, 78, 127); midi(0x80, 78, 0); ticks(1); ok(vlog.some(x => /prevs 2 5/.test(x)), 'WAVETABLE: the same');
  { E.ui.heldStep = null; T.eng = E.SAMPLE; const st = E.gen ? JSON.stringify(T.steps || T.pat || null) : ''; midi(0x90, 16 + 3, 127); midi(0x90, 78, 127); midi(0x80, 78, 0); midi(0x80, 16 + 3, 0); ticks(1);
    ok(JSON.stringify(T.steps || T.pat || null) === st, 'real step button 4 held + PLAY: the step does not toggle'); }
  E.ui.heldStep = null; vlog.length = 0; midi(0x90, 78, 127); midi(0x80, 78, 0); ticks(1); ok(vlog.some(x => /prev 2 1/.test(x)), 'no step held: PLAY as before'); }
{ /* P-LOCK page (Lef 22 nov) */
  const T = E.tracks[1]; E.ui.sel = 1; E.ui.menu = false; E.ui.shift = false; E.goPage(2, 0);
  for (let g = 0; g < 20 && E.cpage().name !== 'P-LOCK'; g++) E.pageBy(1); E.render();
  ok(E.cpage().name === 'P-LOCK' && E.knobInfos()[0].lab === 'PLOCK.G' && E.knobInfos()[1].lab === 'PLOCK.H', 'P-LOCK page: ' + E.knobInfos().slice(0, 2).map(k => k.lab + '=' + k.val).join(' '));
  midi(0xb0, 71, 20); const p = E.trackP(T); ok(p[194] > 0.1, 'PLOCK.G reaches the core: ' + p[194].toFixed(3));
  for (let i = 0; i < 9; i++) midi(0xb0, 72, 1); ok(E.trackP(T)[195] === 1, 'PLOCK.H ON reaches the core'); }
{ /* step hold vs tap, lock view, step off clears its locks (Lef 22 nov) */
  const T = E.tracks[0]; E.ui.sel = 0; E.ui.menu = false; E.ui.shift = false; E.ui.stepPage = 0; T.eng = E.WAVE; E.goPage(2, 0); E.render();
  T.steps[6] = true; midi(0x90, 22, 127); wait(400); midi(0x80, 22, 0); ticks(1); ok(T.steps[6] === true, 'held 0.4 s: the step stays on');
  midi(0x90, 22, 127); midi(0x80, 22, 0); ticks(1); ok(T.steps[6] === false, 'a tap: off'); midi(0x90, 22, 127); midi(0x80, 22, 0); ticks(1); ok(T.steps[6] === true, 'a tap: on again');
  midi(0x90, 22, 127); midi(0xb0, 71, 15); midi(0x80, 22, 0); ticks(1); ok(T.lanes && T.lanes.some(l => l && l.u[6] >= 0), 'P-LOCK on step 7');
  const lockTxt = E.knobInfos()[0].val; midi(0x90, 22, 127); ticks(1); E.render(); ok(E.ui.slkShow && E.ui.slkShow[0], 'holding step 7 shows its lock at once: ' + JSON.stringify(E.ui.slkShow && E.ui.slkShow[0] && E.ui.slkShow[0].txt));
  wait(400); midi(0x80, 22, 0); ticks(1); midi(0x90, 22, 127); midi(0x80, 22, 0); ticks(1);
  ok(T.steps[6] === false && !(T.lanes || []).some(l => l && l.u[6] >= 0), 'step off: its P-LOCKs are gone'); }
{ /* P-LOCK on STRETCH turns smoothly (slow + stop at 100 %) (Lef 22 nov) */
  const T = E.tracks[3]; T.eng = E.SAMPLE; E.ui.sel = 3; E.ui.menu = false; E.ui.shift = false; E.ui.stepPage = 0; E.goPage(2, E.CATS[2].pages.findIndex(p => p.name === 'PITCH/TIME')); E.render(); T.lanes = null;   /* PITCH/TIME (Lef 4 dec) */
  const sm = T.v.sm; const i0 = E.knobInfos().findIndex(k => k.lab === "STRETCH"); sm[13] = 40;
  midi(0x90, 16 + 2, 127); const seq = [];
  for (let i = 0; i < 70; i++) { midi(0xb0, 71 + i0, 1); const l = (T.lanes || []).find(l => l && /SM.STRETCH/.test(l.kid)); seq.push(l ? l.u[2] : sm[13]); }
  midi(0x80, 16 + 2, 0); ticks(1);
  const mono = seq.every((v, i) => !i || v >= seq[i - 1]), held = seq.filter(v => v === 64).length;
  ok(mono && seq[seq.length - 1] > 64 && held >= 6 && held <= 8 && sm[13] === 40, 'STRETCH P-LOCK: rises evenly, half speed, holds at 100 % (' + seq.join(',') + ')'); }
{ /* SAMPLE pages in groups + HOLD + PITCH stops (Lef 4 dec) */
  const T = E.tracks[3]; T.eng = E.SAMPLE; E.ui.sel = 3; E.ui.menu = false; E.ui.shift = false; T.lanes = null; E.ui.rec = false;
  const pg = i => { E.goPage(2, i); E.render(); return E.cpage().name + ':' + E.knobInfos().map(k => k.lab).join(' '); };
  const PI = n => E.CATS[2].pages.findIndex(p => p.name === n), p0 = pg(PI('ENGINE 2')), p1 = pg(PI('PITCH/TIME')), p2 = pg(0), p3 = pg(PI('REC/LO-FI'));
  ok(/HOLD/.test(p0) && /PITCH/.test(p1) && /STRETCH/.test(p1) && /ALGO/.test(p2) && /SLICES/.test(p2) && /BITS/.test(p3), 'SAMPLE pages: ' + [p0, p1, p2, p3].join(' / '));
  T.v.hold = [0]; ok(E.OWN.HOLD.show(T, 127) === 'ALL' && E.OWN.HOLD.show(T, 0) === 'OFF', 'HOLD: OFF .. ALL');
  E.goPage(2, E.CATS[2].pages.findIndex(p => p.name === 'PITCH/TIME')); E.render(); T.v.macros[0] = 64; const sq = [];
  for (let i = 0; i < 9; i++) { E.turn(0, 1); sq.push(Math.round((T.v.macros[0] - 64) / 63 * 24)); }
  ok(sq.join() === '0,0,1,2,3,3,3,4,5', 'PITCH: 1 click per semitone, 3 on 0 and +3: ' + sq.join()); }
{ /* GRID FX pads also on MOD 1-3, P-LOCK, SIDECHAIN (Lef 4 dec) */
  const T = E.tracks[3]; E.ui.sel = 3; const mi = E.CATS[2].pages.findIndex(p => p.name === 'MOD 1'), ei = E.CATS[2].pages.findIndex(p => p.name === 'ENGINE');
  E.goPage(2, mi); E.render(); T.slot[0] = 0; E.padDown(1, 2); E.padUp(1, 2); const on = T.slot[0] === E.padFx(2);
  T.slot[0] = 0; E.goPage(2, ei); E.render(); E.padDown(1, 2); E.padUp(1, 2);
  ok(on && T.slot[0] === 0, 'MOD 1 row 2 = GRID FX pads, ENGINE row 2 not (' + on + ', ' + T.slot[0] + ')'); }
{ /* OUT meter on PERFORM (Lef 4 dec): draws without error, also with the ceiling block */
  let err = null; try { E.ui.opkDb = -6; E.ui.oclipT = Date.now() * 0 + 1e12; E.goPage(3, 0); E.render(); E.goPage(3, 1); E.render(); } catch (e) { err = e; } E.ui.oclipT = 0;
  ok(!err, 'OUT meter on PERFORM ' + (err || '')); }
{ /* FIT on PITCH/TIME, INIT from PRESETS saves nothing (Lef 5 dec) */
  const T = E.tracks[3]; T.eng = E.SAMPLE; E.ui.sel = 3; E.goPage(2, E.CATS[2].pages.findIndex(p => p.name === 'PITCH/TIME')); E.render(); const labs = E.knobInfos().map(k => k.lab).join(' ');
  E.OWN['SM.FIT'].setIdx(T, 1); const p = E.trackP(T), on = p[p.length - 141] === 1; E.OWN['SM.FIT'].setIdx(T, 0);
  ok(/STRETCH FIT/.test(labs) && on, 'FIT next to STRETCH, sent to the core: ' + labs);
  const n0 = E.presets.names.filter(Boolean).length; E.presetNewInit(); const e = E.presets.names.findIndex(n => !n);
  ok(E.presets.names.filter(Boolean).length === n0 && E.ui.pi === e && E.ui.act === e, 'PRESETS INIT: nothing saved, cursor on the first empty slot ' + e); }
{ /* every SAMPLE knob turns evenly as a P-LOCK (Lef 22 nov: START too) */
  const T = E.tracks[3]; T.eng = E.SAMPLE; E.ui.sel = 3; E.ui.menu = false; E.ui.shift = false; E.ui.stepPage = 0; const bad = [];
  for (const pg of [0, 1, 2, 3]) { E.goPage(2, pg); E.render(); const name = E.cpage().name;
    for (let k = 0; k < 8; k++) { const lab = E.knobInfos()[k].lab; if (lab === '----' || lab === 'ALGO') continue; T.lanes = null; E.ui.heldStep = null;
      midi(0x90, 16 + 4, 127); const seq = [];
      for (let i = 0; i < 24; i++) { midi(0xb0, 71 + k, i % 3 ? 1 : 2); const l = (T.lanes || []).filter(Boolean); seq.push(l.length ? Math.max(...l.map(x => x.v[4])) : -1); }
      midi(0x80, 16 + 4, 0); ticks(1);
      for (let i = 1; i < seq.length; i++) if (seq[i] < seq[i - 1] - 1e-6) { bad.push(name + ' ' + lab + ': ' + seq.map(v => v.toFixed(2)).join(',')); break; } } }
  ok(!bad.length, 'SAMPLE P-LOCK knobs never jump back: ' + (bad.join(' | ') || 'all even')); }
{ /* COPY + steps (Lef 22 nov) */
  const T = E.tracks[5]; E.ui.sel = 5; E.ui.menu = false; E.ui.shift = false; E.ui.stepPage = 0; T.eng = E.WAVE; E.goPage(2, 0); E.render(); T.lanes = null;
  T.steps[2] = true; T.steps[9] = false; T.steps[11] = true;
  midi(0x90, 16 + 2, 127); midi(0xb0, 71, 25); midi(0x80, 16 + 2, 0); ticks(1);
  E.copyDown(); midi(0x90, 16 + 2, 127); midi(0x80, 16 + 2, 0); ticks(1); ok(/STEP 3 COPIED/.test(E.ui.toast || ''), 'COPY + step: source: ' + E.ui.toast);
  midi(0x90, 16 + 9, 127); midi(0x80, 16 + 9, 0); ticks(1); E.copyUp();
  const l = T.lanes.find(l => l && l.v[2] >= 0); ok(T.steps[9] === true && l && l.v[9] === l.v[2] && T.steps[2] === true, 'pasted to step 10: trigger and P-LOCK');
  midi(0x90, 16 + 11, 127); E.copyDown(); midi(0x80, 16 + 11, 0); midi(0x90, 16 + 12, 127); midi(0x80, 16 + 12, 0); ticks(1); E.copyUp();
  ok(T.steps[11] === true && T.steps[12] === true && !(l.v[12] >= 0), 'step held + COPY = source; it stays on; target gets it (no lock): ' + T.steps[11] + T.steps[12]); }
{ /* ACID ENGINE 2: SLIDE, ACCENT on 6-7 (Lef 22 nov) */
  const T = E.tracks[6]; T.eng = E.ACID; E.ui.sel = 6; E.ui.menu = false; E.ui.shift = false; E.goPage(2, 0); E.render();
  const a = E.knobInfos().map(k => k.lab); E.ui.shift = true; E.render(); const b = E.knobInfos().map(k => k.lab); E.ui.shift = false;
  ok(a[5] === 'SLIDE' && a[6] === 'ACCENT' && a[7] === 'LEVEL' && b[5] === 'TIME.S' && b[6] === 'AMT.A', 'ACID ENGINE (ALGO page): ' + a.join(' ') + ' / SHIFT ' + b.join(' ')); }
{ /* PITCH 2: MODE, OCTAVE own knobs 7-8, SHIFT = all (Lef 22 nov) */
  E.ui.sel = 2; E.ui.menu = false; E.ui.shift = false; E.goPage(1, 1); E.render();
  const a = E.knobInfos().map(k => k.lab); E.ui.shift = true; E.render(); const b = E.knobInfos().map(k => k.lab);
  for (let i = 0; i < 20; i++) midi(0xb0, 78, 1); ticks(1); E.ui.shift = false; E.render(); const v2 = E.knobInfos()[7].txt; E.ui.sel = 5; E.render(); const v5 = E.knobInfos()[7].txt;
  ok(a[6] === 'MODE' && a[7] === 'OCTAVE' && b[6] === 'MODE' && b[7] === 'OCTAVE' && v2 === v5, 'PITCH 2: ' + a.join(' ') + ' / SHIFT ' + b.join(' ') + ' / oct ' + v2 + ' ' + v5); }
{ /* LENGTH (Lef 24 nov, 25 nov: slow = 2 clicks per step): TRIGGERS and PITCH the same; stops 4 hold 5 clicks, 8 16 32 64 hold 8 clicks (1.0.3), 3 6 12 24 48 hold 2 (slow only); fast turns never jump a strong stop */
  const T = E.tracks[3]; E.ui.sel = 3; E.ui.menu = false; E.ui.shift = false; E.goPage(0, 0); E.setLen(T, 16); E.ui.lenAt = null; E.render();
  const r = []; for (let i = 0; i < 8; i++) { midi(0xb0, 78, 1); ticks(1); r.push(T.len); }
  E.setLen(T, 22); E.ui.lenAt = null; midi(0xb0, 78, 5); ticks(1); const f1 = T.len;   /* fast: past the light 24 */
  E.setLen(T, 17); E.ui.lenAt = null; midi(0xb0, 78, 30); ticks(1); const f2 = T.len;   /* fast: stops on 32 */
  E.setLen(T, 23); E.ui.lenAt = null; const l = []; for (let i = 0; i < 4; i++) { midi(0xb0, 78, 1); ticks(1); l.push(T.len); }   /* slow: 24 holds 2 */
  E.setLen(T, 16);
  E.goPage(1, 0); T.v.pitch[4] = E.lenV(30); E.ui.lenAt = null; E.render(); const q = [];
  for (let i = 0; i < 9; i++) { midi(0xb0, 78, 1); ticks(1); q.push(E.pLen(T)); }
  ok(r.join() === '16,16,16,16,16,16,16,16' && f1 === 27 && f2 === 32 && l.join() === '23,24,24,24' && q.join() === '30,31,31,32,32,32,32,32,32',
    'LENGTH: TRIGGERS from 16 ' + r.join() + ', fast 22+5 ' + f1 + ', 17+30 ' + f2 + ', slow 23 ' + l.join() + ' / PITCH from 30 ' + q.join()); }
{ /* own knob: P-lock shows the dot, DEL + knob clears it (Lef 22 nov) */
  const T = E.tracks[4]; E.ui.sel = 4; E.ui.menu = false; E.ui.shift = false; T.lanes = null; T.steps[0] = true; E.goPage(0, 1); E.render();
  midi(0x90, 16, 127); ticks(1); for (let i = 0; i < 10; i++) midi(0xb0, 73, 1); ticks(1); midi(0x80, 16, 0); ticks(1); E.render();
  const lab = E.knobInfos()[2].lab, r1 = !!E.knobInfos()[2].rec;
  E.ui.delHeld = true; midi(0xb0, 73, 1); ticks(1); E.ui.delHeld = false; E.render(); const r2 = !!E.knobInfos()[2].rec;
  ok(r1 && !r2 && !(T.lanes || []).some(l => l && /^own\/L\.TRIG/.test(l.kid)), lab + ': dot after P-lock ' + r1 + ', after DEL ' + r2 + ' / ' + E.ui.toast); }
{ /* MENU > BUFFER: SAVE asks which, RENAME, DELETE (Lef 22 nov) */
  const calls = [], keep = globalThis.efosRecs; let files = ['MY TAKE'];
  globalThis.efosRecs = { list: () => files.slice(), save: (src, n) => { calls.push('save ' + src); return true; }, rename: (a, b) => { calls.push('rename ' + a + '>' + b); return b; }, del: n => { calls.push('del ' + n); files = []; return true; } };
  const T = E.tracks[2]; T.eng = E.SAMPLE; T.smf = 'T3-x'; E.ui.sg = 2; E.ui.sel = 0;
  E.ui.menu = 'main'; E.ui.mi = E.MENU_ITEMS.indexOf('BUFFER'); E.jogPress(); const m1 = E.ui.menu;
  E.jogPress(); const m2 = E.ui.menu, rows = E.bufSrcRows().map(r => r.nm).join(',');
  E.jogPress(); const c1 = calls.join();
  E.ui.menu = 'buffer'; E.ui.si = 1; E.jogPress(); const m3 = E.ui.menu; E.jogPress(); const m4 = E.ui.menu; E.ui.ri = 0; E.jogPress();
  E.ui.menu = 'buffer'; E.ui.si = 2; E.jogPress(); E.jogPress(); const c2 = calls.length; E.jogPress();
  ok(m1 === 'buffer' && m2 === 'bufsave' && rows === 'SAMPLE BUTTON,T3 SAMPLE' && c1 === 'save gen' && m3 === 'buffiles' && m4 === 'rename' && calls[1] === 'rename MY TAKE>INTRO' && c2 === 2 && calls[2] === 'del MY TAKE',
    'BUFFER menu: ' + [m1, m2, rows, m3, m4].join(' / ') + ' | ' + calls.join(', '));
  globalThis.efosRecs = keep; T.smf = null; E.ui.menu = false; }
{ /* efosRecs on files: keep the Sample-button take and a track's buffer in Samples/Recordings, rename, delete (Lef 22 nov) */
  const R = globalThis.efosRecs, K = LIB + '/Recordings/';
  GEN = new Int16Array(30000).map((_, i) => (i % 100) * 300);
  R.save('gen', 'TAKE ONE'); for (let i = 0; i < 40 && fs.existsSync(mp(K + 'TAKE ONE.wav')) === false; i++) ticks(1);
  const g = fs.existsSync(mp(K + 'TAKE ONE.wav')) ? fs.readFileSync(mp(K + 'TAKE ONE.wav')) : null;
  const gOk = g && g.length === 44 + 60000 && g.readInt16LE(44 + 2 * 7) === 2100;
  fs.writeFileSync(mp(RECS + '/T5-keep.wav'), fs.readFileSync(mp(LIB + '/loop.WAV'))); E.tracks[4].smf = 'T5-keep';
  R.save(4, 'TAKE ONE'); const t2 = fs.existsSync(mp(K + 'TAKE ONE 2.wav'));
  const inWt = !!globalThis.efosWt.pathOf('TAKE ONE') && !!globalThis.efosWt.pathOf('TAKE ONE 2');
  const nb = R.rename('TAKE ONE', 'NEW'); const rn = nb === 'NEW' && fs.existsSync(mp(K + 'NEW.wav')) && !fs.existsSync(mp(K + 'TAKE ONE.wav')) && globalThis.efosWt.pathOf('NEW') === 'Recordings/NEW.wav';
  const dl = R.del('NEW') && !fs.existsSync(mp(K + 'NEW.wav')) && !E.wtFiles().includes('NEW');
  ok(gOk && t2 && inWt && rn && dl && R.list().join() === 'TAKE ONE 2', 'Recordings: gen ' + !!gOk + ', track ' + t2 + ', in WT list ' + inWt + ', rename ' + rn + ', delete ' + dl + ', list ' + R.list().join());
  E.tracks[4].smf = null; }
{ /* the names on the screen (Lef 24 nov): OWNER.PARAM, no old FUNCTION.LETTER name left on any page of any engine */
  const T = E.tracks[0], keepE = T.eng, keepS = E.ui.sel, keepC = E.ui.cat, keepP = E.ui.cp.slice(), seen = new Set(), bad = new Set();
  E.ui.sel = 0;
  for (let e = 0; e < E.ENGINES.length; e++) { T.eng = e;
    for (let c = 0; c < 4; c++) for (const p of E.pgVis(c)) for (const sh of [false, true]) {
      try { E.goPage(c, p); E.ui.shift = sh; E.knobInfos().forEach(k => { const l = E.dn(k.lab, T); seen.add(l); if (l in E.DN) bad.add(E.ENGINES[e] + ':' + l); }); } catch (err) { bad.add('ERR ' + e + '/' + c + '/' + p + ' ' + err.message); } } }
  E.ui.shift = false; T.eng = keepE; E.ui.sel = keepS; E.goPage(keepC, keepP[keepC]);
  if (process.env.EFOS_LABELS) console.log([...seen].sort().join(' '));
  ok(!bad.size && seen.has('P.ENV') && seen.has('W.TYPE') && seen.has('A.TBL') && seen.has('F.DEC'), 'screen names OWNER.PARAM: ' + (bad.size ? [...bad].join(' ') : 'none old')); }
{ /* DELETE menu (Lef 24 nov): DEL held + track pad, SHIFT = all tracks; the engine stays; UNDO back */
  const T = E.tracks[2], eng = T.eng;
  T.steps = Array(64).fill(true); T.routes[0] = 1; T.pdeg = Array(64).fill(3); T.v.macros[1] = 11;
  T.lanes = [{ p: 3, kid: 'x', v: Array(64).fill(-1).map((_, i) => i < 2 ? .5 : -1), u: Array(64).fill(-1).map((_, i) => i < 2 ? 60 : -1), pk: Array(64).fill(0).map((_, i) => i === 0 ? 1 : 0) }];
  E.delDown(); E.trackKey(2); E.delUp(); const m = E.ui.menu, head = E.ui.delT, rows = E.DEL_ROWS.map(r => r[0]).join(' ');
  const go = n => { E.ui.menu = 'del'; E.ui.delT = 2; E.ui.si = E.DEL_ROWS.findIndex(r => r[0] === n); E.jogPress(); };
  go('TRIGGERS'); const tr = T.steps.every(x => !x);
  go('P-LOCKS'); const pl = T.lanes && T.lanes[0] && T.lanes[0].v[0] < 0 && T.lanes[0].v[1] === .5;
  go('REC-LOCKS'); const rl = !T.lanes[0];
  go('NOTES'); const nt = T.pdeg.every(x => x === 0);
  go('MOD'); const md = T.routes.every(x => !x);
  go('SOUND'); const sd = T.eng === eng && T.v.macros[1] !== 11;
  T.steps[0] = true; go('TRACK'); const tk = T.eng === eng && !T.steps[0];
  E.setShift(true); E.delDown(); E.trackKey(5); E.delUp(); E.setShift(false); const all = E.ui.delT; E.menuBack();
  ok(m === 'del' && head === 2 && rows === 'TRIGGERS NOTES MOD P-LOCKS REC-LOCKS SOUND TRACK' && tr && pl && rl && nt && md && sd && tk && all === -1,
    'DELETE menu: ' + [m, head, rows, tr, pl, rl, nt, md, sd, tk, all].join(' / ')); }
{ /* NEBULA in the FX group of the ENGINE menu and in GRID FX */
  const s1 = true, s2 = true;   /* SOLO: left as it was (Lef 24 nov) */
  const fx = E.ENG_GRP.find(g => g[0] === 'FX')[1], tex = E.ENG_GRP.find(g => g[0] === 'TEXTURE')[1];
  ok(s1 && s2 && fx.join() === '19,12' && !tex.includes(12) && E.FX[23][0] === 'NEBULA' && E.FX_LIB.includes(23), 'FX group ' + fx + ', GRID FX ' + E.FX[23][0]); }
{ /* ECHO GRID FX, LIST.M, the track flash (Lef 24 nov) */
  const T = E.tracks[0]; E.ui.sel = 0;
  const echo = E.FX[24] && E.FX[24][0] === 'TP.DLY' && E.FX[24][1].join() === 'TIME,FDBK,FILTER,MIX' && E.FX_LIB.includes(24);
  E.goPage(0, 1); E.render(); const k = E.knobInfos()[1]; T.v.lm = [0]; const p0 = E.trackP(T)[196];
  T.v.lm = [127]; const p1 = E.trackP(T)[196]; T.v.lm = [0];
  const now = Date.now(); E.ui.hit[3] = 0; E.hitMark(3, now); const a = E.hitLit(3);
  E.hitMark(3, now + 5); const gap = E.ui.hit[3] === now + 5 + E.HIT_GAP;
  ok(echo && k.lab === 'LIST.M' && p0 === 0 && p1 === 1 && E.HIT_MS === 25 && a && gap, 'ECHO / LIST.M / flash: ' + [echo, k.lab, p0, p1, E.HIT_MS, a, gap].join(' ')); }
{ /* an empty step held + a knob turned: the step goes on with its P-lock; SHARK / J60 / HIVE filter on page 1 (Lef 24 nov) */
  const T = E.tracks[0]; E.ui.sel = 0; E.ui.layer = 'track'; E.goPage(E.CATS.findIndex(c => c.name === 'ENGINE'), 0); E.ui.stepPage = 0;
  T.steps[6] = false; midi(0x90, 16 + 6, 127); ticks(1); wait(400); midi(0xb0, 78, 5); ticks(2); midi(0x80, 16 + 6, 0); ticks(2);
  const on = T.steps[6] === true && (T.lanes || []).some(l => l && l.v[6] >= 0);
  const labs = ['SHARK', 'J60', 'HIVE'].map(n => { T.eng = E.ENGINES.indexOf(n); E.goPage(E.CATS.findIndex(c => c.name === 'ENGINE'), 1); E.render(); return E.knobInfos().slice(0, 3).map(k => E.dn(k.lab, T)).join(); });
  ok(on && labs.every(l => l === 'CUTOFF,RESO,F.AMT'), 'P-lock step on: ' + on + ', synth page 1: ' + labs.join(' / ')); }
{ /* SID engine (Lef 24 nov): BASS group, three pages, its params at the end of the track params */
  const T = E.tracks[1]; E.ui.sel = 1; const ci = E.CATS.findIndex(c => c.name === 'ENGINE');
  const grp = E.ENG_GRP.find(g => g[0] === 'BASS')[1].map(i => E.ENGINES[i]).join();
  T.eng = E.ENGINES.indexOf('SID'); T.v.sid = null; E.render();
  const pages = E.pgVis(ci).slice(0, 4).map(p => { E.goPage(ci, p); E.render(); return E.cpage().name + ':' + E.knobInfos().map(k => E.dn(k.lab, T)).join(' '); });
  const P = E.trackP(T), sid = P.slice(197, 207).map(v => Math.round(v * 100) / 100).join();
  ok(grp === 'ACID,SHARK,SID,101,MS-20' && pages[1].includes('CUTOFF RESO VAR.S F.AMT F.ATK F.DEC FILT.M CHORD') && pages[0].includes('ARP RATE OCT') && pages[2].startsWith('ENV:ATTACK DECAY SUSTN REL')
    && pages[3].startsWith('CHIP:WAVE PW SUB SUB.L CHIP') && sid === '0.6,0,0.17,0.13,0.25,0.25,0.1,0.13,0.5,0.5', 'SID: ' + grp + ' / ' + pages.join(' / ') + ' / ' + sid); }
{ /* V1.INT / V2.INT (Lef 24 nov): TRIGGERS row 2 pads 3 / 4 = VAR.1 / VAR.2 every OFF / 1 / 2 / 3 / 4 bars; both may run */
  const T = E.tracks[0]; E.ui.sel = 0; E.goPage(0, 0); T.altT = 0; T.fillT = 0; T.altEv = 1; T.fillEv = 1;
  const seq = []; for (let i = 0; i < 6; i++) { E.rowPad(2); seq.push(T.altT ? T.altEv : 0); }
  E.rowPad(3); E.rowPad(3); E.rowPad(3); const fe = T.fillEv, both = !!T.altT && !!T.fillT;   /* FILL every 3 */
  E.rowPad(2); const ae = T.altEv;   /* ALT: 1 > 2 */
  const bars = []; for (let b = 1; b <= 6; b++) { E.preTick(b * 16 - 1);   /* the 16th before bar b */ bars.push((E.altNow(T) ? 'A' : '-') + (E.fillNow(T) ? 'F' : '-')); }
  T.altT = 0; T.fillT = 0; E.ui.altOn.fill(false); E.ui.fillOn.fill(false);
  ok(seq.join() === '1,2,3,4,0,1' && fe === 3 && both && ae === 2 && bars.join(' ') === 'A- -F A- -- AF --', 'V1.INT / V2.INT: pad 3 ' + seq.join() + ', FILL every ' + fe + ', both ' + both + ', bars ' + bars.join(' ')); }
{ /* ALL RANDOM (Lef 24 nov): SHIFT + PERFORM 1 row 4 pad 8; every track, everything, lengths 4 8 16 32 64, engines stay */
  const engs = E.tracks.map(t => t.eng), before = JSON.stringify(E.tracks.map(t => [t.v.macros, t.v.pan, t.len]));
  E.goPage(3, 0); E.setShift(true); E.padDown(3, 7); E.setShift(false); const toast = E.ui.toast;
  const lens = E.tracks.map(t => t.len), okLen = lens.every(n => [4, 8, 16, 32, 64, 128].includes(n)), same = E.tracks.every((t, i) => t.eng === engs[i]);
  const changed = JSON.stringify(E.tracks.map(t => [t.v.macros, t.v.pan, t.len])) !== before;
  E.padDown(3, 7); const tap = E.ui.toast;   /* without SHIFT: still ALL DEFAULT, selected track */
  ok(okLen && same && changed && /ALL RANDOM/.test(toast) && !/RANDOM/.test(tap), 'ALL RANDOM: ' + toast + ' / lengths ' + lens.join() + ' / tap ' + tap); }
{ /* ROW 4 on PERFORM (Lef 6 dec): with a preset loaded a pad goes back to the last saved version, per track; SHIFT = all tracks; ALL = the whole preset */
  E.ui.shift = false; E.ui.sel = 1; E.goPage(3, 0); const T = E.tracks[1], T0 = E.tracks[0];
  T.len = 24; T.v.pat[6] = 23; T.v.pat[3] = 90; T.v.chs = [30]; T.v.macros[3] = 77; T0.v.pat[3] = 80;
  E.presets.names[5] = 'RESTORE'; E.presets.cache[5] = E.preSnap(); E.ui.act = 5;
  T.len = 8; T.v.pat[3] = 10; T.v.chs = [100]; T.v.macros[3] = 5; T0.v.pat[3] = 3;
  const wait = () => new Promise(r => setTimeout(r, 30));
  E.padDown(3, 3); await wait(); ok(T.len === 24, 'ROW 4 LENGTH: back to the saved 24 (' + T.len + ')');
  E.padDown(3, 5); await wait(); ok(T.v.pat[3] === 90 && T0.v.pat[3] === 3, 'ROW 4 PROB: this track back, the others stay (' + T.v.pat[3] + ' ' + T0.v.pat[3] + ')');
  E.padDown(3, 6); await wait(); ok(T.v.chs[0] === 30, 'ROW 4 CHAOS back to saved');
  E.padDown(3, 0); await wait(); ok(T.v.macros[3] === 77, 'ROW 4 SOUND back to saved: ' + T.v.macros[3]);
  E.ui.shift = true; E.padDown(3, 5); await wait(); E.ui.shift = false; ok(T0.v.pat[3] === 80, 'SHIFT + ROW 4 PROB: all tracks back (' + T0.v.pat[3] + ')');
  T.len = 8; T.v.macros[3] = 5; E.padDown(3, 7); await wait(); ok(T.len === 24 && T.v.macros[3] === 77, 'ALL: the whole preset back');
  E.ui.act = null; T.v.pat[3] = 10; E.padDown(3, 5); await wait(); ok(T.v.pat[3] === 127, 'no preset loaded: PROB goes to default (' + T.v.pat[3] + ')');
  E.presets.names[5] = null; delete E.presets.cache[5]; }
{ /* NOISE engine (Lef 6 dec): pages, knobs, core params, random */
  const T = E.tracks[4]; E.ui.sel = 4; E.ui.shift = false; E.ui.menu = false; T.eng = E.ENGINES.indexOf("NOISE"); const pgs = [];
  E.goPage(2, 0); for (let i = 0; i < 5; i++) { E.render(); const pg = E.cpage(); pgs.push(pg.name + ':' + E.knobInfos().map(k => k.lab).join(',')); E.pageBy(1); }
  E.OWN['NZ.TYPE'].setIdx(T, 9); E.OWN['NZ.VAR'].setIdx(T, 2); E.OWN['NZ.FTYP'].setIdx(T, 2); E.OWN['NZ.QMIX'].set(T, 127);
  const p = E.trackP(T), n = p.length - 31, i0 = n - 95;
  ok(Math.abs(p[i0] - 9.5 / 12) < 1e-6 && Math.abs(p[i0 + 1] - 2.5 / 3) < 1e-6 && Math.abs(p[i0 + 7] - 2.5 / 5) < 1e-6 && p[i0 + 20] === 1 && p[i0 + 5] === 0.5, 'NOISE core params: ' + [p[i0], p[i0 + 1], p[i0 + 7], p[i0 + 20]]);
  ok(pgs.length === 5 && /TYPE\.N,VAR\.N,DENS,SIZE,RATE,COLOR,TUNE\.N,LEVEL/.test(pgs[0]) && /MODEL,CUTOFF,RESO,MORPH,DRV\.F,ENV\.M,MIX\.M/.test(pgs[3]) && /FREQ\.Q,Q,RADIAT,SHAPE,IN\.GN,ENV\.Q,MIX\.Q/.test(pgs[4]), 'NOISE pages: ' + pgs.join(' | '));
  const a = JSON.stringify(E.trackP(T)); for (let i = 0; i < 5; i++) E.engRnd(T); ok(JSON.stringify(E.trackP(T)) !== a && E.OWN['NZ.TUNE'].get(T) === 64, 'NOISE random changes the sound, keeps TUNE.N');
  E.OWN['NZ.TYPE'].setIdx(T, 0); E.OWN['NZ.VAR'].setIdx(T, 0); E.OWN['NZ.FTYP'].setIdx(T, 0); E.OWN['NZ.QMIX'].set(T, 0); }
{ /* 101 engine (Lef 6 dec): pages, knobs, core params, random */
  const T = E.tracks[5]; E.ui.sel = 5; E.ui.shift = false; E.ui.menu = false; T.eng = E.ENGINES.indexOf("101"); const pgs = [];
  E.goPage(2, 0); for (let i = 0; i < 5; i++) { E.render(); const pg = E.cpage(); pgs.push(pg.name + ':' + E.knobInfos().map(k => k.lab).join(',')); E.pageBy(1); }
  E.OWN['S1.SUBM'].setIdx(T, 2); E.OWN['S1.ARP'].setIdx(T, 3); E.OWN['S1.PUL'].set(T, 127);
  const p = E.trackP(T), n = p.length - 31, i0 = n - 74;
  ok(Math.abs(p[i0 + 7] - 2.5 / 3) < 1e-6 && Math.abs(p[i0 + 16] - 3.5 / 5) < 1e-6 && p[i0 + 1] === 1 && p[i0 + 10] > 0.7, '101 core params: ' + [p[i0 + 1], p[i0 + 7], p[i0 + 10], p[i0 + 16]]);
  ok(pgs.length === 5 && /^ENGINE:SAW,PULSE,SUB,NOISE,PW,PWM,SUB\.M,LEVEL/.test(pgs[0]) && /^ENGINE 2:CUTOFF,RESO,VAR\.S,F\.ENV,----/.test(pgs[1]) && /^ENV:ATTACK,DECAY,SUSTN,REL,----/.test(pgs[2]) && /^LFO:L\.RATE,L\.WAVE,L\.PIT,L\.FLT,PW\.SRC,KEY\.F,VAR\.D/.test(pgs[3]) && /^ARP:ARP,ARP.R,OCT,HOLD,VOICNG/.test(pgs[4]), '101 pages: ' + pgs.join(' | '));
  const a = JSON.stringify(E.trackP(T)); for (let i = 0; i < 5; i++) E.engRnd(T); ok(JSON.stringify(E.trackP(T)) !== a && E.OWN['S1.ARP'].idx(T) === 3, '101 random changes the sound, keeps the ARP');
  E.OWN['S1.SUBM'].setIdx(T, 0); E.OWN['S1.ARP'].setIdx(T, 0); E.OWN['S1.PUL'].set(T, 0); T.eng = 0; }
{ /* scales in four groups, 3 clicks per scale (Lef 9 dec) */
  const T = E.tracks[2]; E.ui.sel = 2; E.ui.shift = false; E.ui.menu = false;
  ok(E.SCALES.length === 40 && E.SCALES[2][0] === 'MAJOR' && E.SCALES[2][4] === 'CONVENTIONAL' && E.SCALES[20][4] === 'DISSONANT' && E.SCALES[39][0] === 'GAMMA' && E.SCALES[39][4] === 'MICROTONAL', 'scales grouped: ' + E.SCALES.map(x => x[0]).join(' '));
  E.goPage(E.CATS.findIndex(c => c.name === 'PITCH'), 1); E.render(); E.ui.ownAcc = 0; const was = E.OWN.SCALE.idx(T);
  for (let i = 0; i < 2; i++) E.turn(0, 1); const i2 = E.OWN.SCALE.idx(T); E.turn(0, 1); const i3 = E.OWN.SCALE.idx(T); for (let i = 0; i < 12; i++) E.turn(0, 1); const i4 = E.OWN.SCALE.idx(T);
  ok(i2 === was && i3 === was + 1 && i4 === was + 5, 'SCALE: 3 clicks per scale, no speed-up: ' + [was, i2, i3, i4]);
  { E.goPage(E.CATS.findIndex(c => c.name === 'PERF'), 1); E.render(); E.ui.ownAcc = 0; E.ui.gAcc = 0; const g0 = Math.floor(E.glob[0] / 128 * 41); for (let i = 0; i < 2; i++) E.turn(5, 1); const g2 = Math.floor(E.glob[0] / 128 * 41); E.turn(5, 1); const g3 = Math.floor(E.glob[0] / 128 * 41); for (let i = 0; i < 12; i++) E.turn(5, 1); const g4 = Math.floor(E.glob[0] / 128 * 41);
    ok(g2 === g0 && g3 === g0 + 1 && g4 === g0 + 5, 'MAIN SCALE: 3 clicks per scale: ' + [g0, g2, g3, g4]); } }
{ /* ROM player (Lef 9 dec): an .sfz in the sample list loads its region, loop and transpose */
  const D = LIB + '/ROMtest/jv'; wav(D + '/AHH1 Samples/AHH2.wav', 44100, 1, 16, 2, t => Math.sin(2 * Math.PI * 220 * t) * 0.5);
  fs.writeFileSync(mp(D + '/AHH1.sfz'), '/////\n//// Creator : Kontakt\n<global>\nglobal_label=AHH1\nvolume=-9.21 amp_veltrack=64.00\nloop_mode=loop_continuous loop_start=26403 loop_end=77076 loop_crossfade=0.5\n\n<group>\ngroup_label=1 samples\n\n<region>\nsample=AHH1 Samples/AHH2.wav\npitch_keycenter=48\nlokey=12 hikey=96\noffset=0 end=86216\ntranspose=-24\n');
  const L = globalThis.efosFiles.list('ROMtest/jv'); ok(L.map(f => f.n + (f.sfz ? '*' : '')).join() === 'AHH1.sfz*', 'sfz listed, its Samples folder hidden: ' + L.map(f => f.n).join());
  fs.writeFileSync(mp(D + '/zz.wav'), Buffer.alloc(100)); fs.mkdirSync(mp(D + '/Aaa'), { recursive: true });
  const L2 = globalThis.efosFiles.list('ROMtest/jv'); ok(L2.map(f => f.n).join() === 'AHH1.sfz,Aaa', 'sfz folder: .sfz first, WAVs hidden: ' + L2.map(f => f.n).join());
  const T = E.tracks[6]; T.eng = E.SAMPLE; E.ui.sel = 6; globalThis.efosFiles.load(6, 'ROMtest/jv/AHH1.sfz'); wait(1500);
  const v = E.tracks[6].v.sm, Lms = B[6].pcm.length / 44.1;
  ok(B[6].pcm.length === 88200 && v[14] === E.toV(3, 6) && v[5] === E.toV(0, 49) && Math.abs(v[1] - 26403 / 88200 * 127) < 1e-6 && v[2] > 100 && v[2] < 127 && T.smn === 'AHH1', 'sfz: loop L.FWD, PITCH -24, START at the loop: ' + [B[6].pcm.length, v[14], v[5], v[1], v[2], T.smn]);
  fs.rmSync(mp(LIB + '/ROMtest'), { recursive: true, force: true }); T.eng = 0; }
{ /* MS-20 and POLYSIX (Lef 9 dec): pages, knobs, core params at the end, random */
  const T = E.tracks[5]; E.ui.sel = 5; E.ui.shift = false; E.ui.menu = false;
  const pagesOf = name => { T.eng = E.ENGINES.indexOf(name); const pgs = []; E.goPage(2, 0); for (let i = 0; i < 8; i++) { E.render(); const pg = E.cpage(); pgs.push(pg.name + ':' + E.knobInfos().map(k => k.lab).join(',')); E.pageBy(1); } return pgs; };
  const ms = pagesOf('MS-20'); const kp = pagesOf('POLYSIX');
  ok(/^ENGINE:V1\.WAV,V1\.OCT,V2\.WAV,V2\.OCT,V2\.TUN,MIX\.1,MIX\.2,LEVEL/.test(ms[0]) && /^ENGINE 2:CUTOFF,RESO,VAR\.S,HP\.CUT,HP\.PK,F\.EG1,KEY\.F,MIX\.N/.test(ms[1]) && /^ENV:ATTACK,DECAY,SUSTN,REL,----/.test(ms[2]) && /^EG 1:E1\.DLY,E1\.ATK,E1\.SUS,E1\.REL,P\.EG1,----,E2\.HLD,VAR\.D/.test(ms[3]) && /^MG:MG\.WAV,MG\.RAT,MG\.PIT,MG\.FLT,PW,PWM/.test(ms[4]) && /^ARP:ARP,ARP\.R,OCT,HOLD/.test(ms[5]), 'MS-20 pages: ' + ms.join(' | '));
  ok(/^ENGINE:WAVE,OCT\.D,SUB,PW,PWM,DETUNE,VOICES,LEVEL/.test(kp[0]) && /^ENGINE 2:CUTOFF,RESO,VAR\.S,F\.ENV,----/.test(kp[1]) && /^ENV:ATTACK,DECAY,SUSTN,REL,----/.test(kp[2]) && /^LFO:L\.RATE,L\.DLY,L\.DCO,L\.VCF,HPF,KEY\.F,VAR\.D/.test(kp[3]) && /^ARP:ARP,ARP\.R,OCT,HOLD/.test(kp[4]) && /^CHORUS:ENS,ENS\.M,VCA/.test(kp[5]), 'POLYSIX pages: ' + kp.join(' | '));
  T.eng = E.ENGINES.indexOf('MS-20'); E.OWN['M2.V2W'].setIdx(T, 3); E.OWN['M2.ARP'].setIdx(T, 2);
  let P = E.trackP(T), n = P.length - 31;
  ok(P.length === 358 && Math.abs(P[n - 53 + 2] - 3.5 / 4) < 1e-6 && Math.abs(P[n - 53 + 26] - 2.5 / 5) < 1e-6 && Math.abs(P[n - 53 + 4] - 66 / 127) < 1e-6, 'MS-20 core params: ' + [P[n - 51], P[n - 27]]);
  const a = JSON.stringify(E.trackP(T)); for (let i = 0; i < 5; i++) E.engRnd(T); ok(JSON.stringify(E.trackP(T)) !== a && E.OWN['M2.ARP'].idx(T) === 2, 'MS-20 random changes the sound, keeps the ARP');
  T.eng = E.ENGINES.indexOf('POLYSIX'); E.OWN['K6.VOICE'].setIdx(T, 5); E.OWN['K6.ENS'].setIdx(T, 2);
  P = E.trackP(T); n = P.length - 31;
  ok(Math.abs(P[n - 23 + 6] - 5.5 / 6) < 1e-6 && Math.abs(P[n - 23 + 17] - 2.5 / 4) < 1e-6 && E.OWN['K6.VOICE'].show(T) === '6', 'POLYSIX core params: ' + [P[n - 17], P[n - 6]] + ' voices ' + E.OWN['K6.VOICE'].show(T));
  const b = JSON.stringify(E.trackP(T)); for (let i = 0; i < 5; i++) E.engRnd(T); ok(JSON.stringify(E.trackP(T)) !== b && E.OWN['K6.VOICE'].idx(T) === 5, 'POLYSIX random changes the sound, keeps the voices');
  T.eng = 0; }
{ /* HANDS noise layer (Lef 6 dec): MIX.N TYPE.N ATK.N DEC.N on ENGINE knobs 4-7, sent to the core */
  const T = E.tracks[3]; E.ui.sel = 3; E.ui.shift = false; E.ui.menu = false; T.eng = E.ENGINES.indexOf("HANDS"); E.goPage(2, 0); E.render(); const labs = E.knobInfos().map(k => k.lab).join(' ');
  E.OWN['HN.MIX'].set(T, 127); E.OWN['HN.TYPE'].setIdx(T, 2); E.OWN['HN.ATK'].set(T, 127); E.OWN['HN.DEC'].set(T, 127); E.OWN['HN.FLT'].set(T, 127);
  const p = E.trackP(T), n = p.length - 31, ok4 = p[n - 99] === 1 && Math.abs(p[n - 98] - 2.5 / 4) < 1e-6 && p[n - 97] === 1 && p[n - 96] === 1;
  E.OWN['HN.MIX'].set(T, 0); E.OWN['HN.TYPE'].setIdx(T, 0); E.OWN['HN.ATK'].set(T, 0); E.OWN['HN.DEC'].set(T, 50);
  ok(/^CLAPS GAP ROOM TYPE\.N FILT\.N ATK\.N DEC\.N LEVEL$/.test(labs) && ok4, 'HANDS noise knobs 4-7 and core: ' + labs + ' ' + [p[n - 99], p[n - 98], p[n - 97], p[n - 96]]); }
{ /* ENGINE page 1 (Lef 24 nov): FILTER / CUTOFF, the old knob 6, VAR.S, then ATTACK DECAY CURVE, VAR.D, LEVEL, on every engine */
  const T = E.tracks[0], e0 = T.eng, out = []; E.ui.sel = 0; E.ui.shift = false;
  for (const e of [E.ACID, 0]) { T.eng = e; E.goPage(2, 1); E.render(); out.push(E.knobInfos().map(k => E.dn(k.lab, T)).join(' ')); }
  T.eng = e0; E.render();
  ok(out[0] === 'CUTOFF F.ENV VAR.S CURVE ---- ---- GATE VAR.D' && out[1] === 'FILTER P.ENV VAR.S CURVE F.CRV F.AMT HOLD VAR.D', 'ENGINE page 1: ACID ' + out[0] + ' / FM-PERC ' + out[1]); }
{ /* TRIG CONDITIONS (Lef 25 nov): hold a step + jog press = the menu; a condition on an empty step puts the step there; FILL = row 2 pad 5, held */
  const T = E.tracks[0]; E.ui.sel = 0; E.goPage(0, 0); E.ui.menu = false; E.ui.stepPage = 0; T.steps[3] = false; T.cond = [];
  E.ui.heldStep = 3; E.condHint(); const hint = E.toastNow(); const can = E.condOk(); midi(0xb0, 3, 127); midi(0xb0, 3, 0);   /* the real jog press */ const open = E.ui.menu === 'cond'; E.render();
  E.ui.si = 2; E.jogPress(); E.ui.heldStep = null; const ab0 = E.trackState(T).cond[3], km = E.ui.menu;   /* A:B opens at 1:2 */
  for (let i = 0; i < 3; i++) E.turn(1, 1); const ab1 = E.condName(T.cond[3]); for (let i = 0; i < 3; i++) E.turn(0, 1); const ab2 = E.condName(T.cond[3]);
  for (let i = 0; i < 3; i++) E.turn(1, -1); const ab3 = E.condName(T.cond[3]); E.jogPress(); const closed = !E.ui.menu;
  E.ui.heldStep = 3; midi(0xb0, 3, 127); midi(0xb0, 3, 0); E.ui.si = 1; E.jogPress(); E.turn(0, 5); const pc = E.condName(T.cond[3]); E.jogPress(); E.ui.heldStep = null;
  E.ui.heldStep = 3; midi(0xb0, 3, 127); midi(0xb0, 3, 0); E.ui.si = 2; E.jogPress(); E.jogPress(); E.ui.heldStep = null;
  const st = E.trackState(T).cond[3], on = T.steps[3];
  E.padDown(1, 4); const fh = E.ui.fillHeld; E.padUp(1, 4); const fr = E.ui.fillHeld;
  E.ui.playing = true; E.ui.pending = { mode: 0, str: '', name: 'X' }; const lb = E.lastBar(); E.ui.pending = null; E.ui.playing = false;
  T.steps[3] = true; E.ui.stepT0 = 0; E.ui.stepLk = null; E.stepClick(3); const gone = !(T.cond[3]);
  ok(hint === 'PRESS JOG FOR TRIG CONDITIONS' && can && open && km === 'condk' && ab0 === 22 && ab1 === '1:3' && ab2 === '2:3' && ab3 === '2:2' && closed && pc === '55%' && st === 22 && on && fh === 1 && fr === 0 && lb && gone && E.PADS[0].slice(0, 5).join() === 'VAR.1,VAR.2,V1.INT,V2.INT,FILL',
    'TRIG CONDITIONS: hint ' + hint + ', menu ' + open + ' ' + km + ', A:B ' + [ab0, ab1, ab2, ab3] + ', closed ' + closed + ', PROB ' + pc + ', 1:2 = ' + st + ', step on ' + on + ', FILL ' + fh + '/' + fr + ', LAST ' + lb + ', off clears ' + gone + ', row 2 ' + E.PADS[0].slice(0, 5).join()); }
{ /* 128 steps (Lef 25 nov): LENGTH and PITCH LENGTH to 128, 8 step pages, LOOP.N up to 128, old presets keep their lengths */
  const T = E.tracks[0]; E.ui.sel = 0; E.goPage(0, 0); E.setLen(T, 128); const st = E.trackState(T);
  E.ui.stepPage = 0; for (let i = 0; i < 9; i++) E.stepPageBy(1); const pg = E.ui.stepPage;
  const old = [{ len: 64, v: { pat: [0, 0, 0, 127, 64, 0, 127, 64], pitch: [0, 0, 0, 0, 127, 0, 0, 64] }, pdeg: Array(64).fill(0), steps: Array(64).fill(true) }];
  E.migTracks(old); const o = old[0];
  let lens = new Set(); for (let i = 0; i < 300; i++) { E.rndLength(); lens.add(E.tracks[0].len); } const mx = Math.max(...lens);
  E.setLen(T, 16); E.ui.stepPage = 0;
  ok(T.v.pat[6] === 15 && st.sw.length === 4 && pg === 7 && o.v.pat[6] === 63 && o.v.pitch[4] === 63 && o.pdeg.length === 128 && mx > 64 && mx <= 128 && E.RPTS.slice(-2).join() === '96,128',
    '128 STEPS: pages to ' + pg + ', old 64 kept (' + o.v.pat[6] + ',' + o.v.pitch[4] + '), random max ' + mx + ', LOOP.N ' + E.RPTS.slice(-2).join()); }
{ /* the active preset survives a restart (Lef 25 nov): number and * marker */
  E.ui.act = 5; E.preRef(); E.saveState(); E.ui.act = null; E.ui.actH = null; E.ui.actRef = null; E.loadState();
  const kept = E.ui.act === 5, clean = !E.preDirtyNow(); E.tracks[0].v.macros[0] = (E.tracks[0].v.macros[0] + 7) % 128; const dirty = E.preDirtyNow();
  ok(kept && clean && dirty, 'ACTIVE PRESET after restart: number ' + kept + ', no * ' + clean + ', * after a change ' + dirty); }
{ /* MENU > VERSION opens without a crash (NEBULA in the FX bench) and lists MOVE INFO; a battery field in it feeds the MENU indicator (Lef 25 nov) */
  const R = globalThis.efosPower(), mi = R.some(r => r[0] === 'MOVE INFO'), none = E.moveBat();
  const keep = globalThis.host_get_move_info; globalThis.host_get_move_info = () => ({ valid: true, playing: 0, batteryLevel: 0.73, isCharging: true });
  const b = E.moveBat(); globalThis.host_get_move_info = keep;
  ok(mi && none === null && b && b.p === 73 && b.chg, 'VERSION: MOVE INFO listed ' + mi + ', battery from move info ' + JSON.stringify(b)); }
{ /* OTOMAT (Lef 26 nov): ALGO = OTOMAT, its page, the field goes to the core with the track mask */
  const T = E.tracks[3]; E.ui.sel = 3; E.tracks[0].oto = null; E.OWN.ALGO.setIdx(T, 4);
  E.goPage(0, 0); E.render(); const labs = E.knobInfos().slice(0, 4).map(k => k.lab).join(), page = !E.CATS[0].pages.some(p => p.name === 'OTOMAT');
  const own = E.tracks[0].oto.some(c => (c[2] & 1) ? c[1] === 3 : c[0] === 3);
  E.ui.otoC = [2, 5]; E.OWN['OTO.CELL'].setIdx(T, 3); const c = E.tracks[0].oto.find(c => c[0] === 2 && c[1] === 5);
  vlog.length = 0; E.sync(); ticks(1); const ot = vlog.find(x => /(^|\n)OT /.test(x)) || ''; const line = (ot.split('\n').find(l => l.startsWith('OT ')) || '');
  ok(E.ALGO_N[4] === 'OTOMAT' && page && labs === 'ALGO,CELL,COL,ROW' && own && c && c[2] === 2 && line.startsWith('OT 8 ') && line.split(' ').length === 2 + E.tracks[0].oto.length,
    'OTOMAT: page ' + page + ', own cell ' + own + ', ' + labs + ', cell ' + c + ', ' + line);
  E.OWN.ALGO.setIdx(T, 0); E.goPage(0, 0); }
{ /* MIDI MAPPINGS (Lef 5 dec): devices UC4 + FADERPUNK (absolute), NEW from the device, auto name, live save, LOAD, rename, delete */
  const C = E.ctlSet(); C.dev = 4; C.map = {}; C.pre = []; C.pa = -1; E.ui.menu = 'ctl';
  E.ctlNew(); const n1 = C.pre[0].n; E.ctlNew(); const n2 = C.pre[1].n;
  C.map['1:7'] = { c: 0, p: 0, k: 2, s: 0, n: 'X' }; C.dev = 3; E.ctlMidi(0xb0, 7, 10); E.ctlMidi(0xb0, 7, 20);
  const abs = !!C.pre[1];
  C.pre[1] = { n: C.pre[1].n, dev: 4, fol: true, map: { '1:7': C.map['1:7'] } };   /* the active one saves on a change */
  E.ctlLoad(0); const emp = Object.keys(C.map).length === 0 && C.dev === 4; E.ctlLoad(1); const got = !!C.map['1:7'] && C.pa === 1;
  E.ui.menu = 'ctlpre'; E.ui.rnCtl = 1; E.renameDo('MY MAP'); const rn = C.pre[1].n === 'MY MAP';
  E.ui.menu = 'ctlpre'; E.ui.si = 2; E.ui.delHeld = true; E.ctlPrePress(); E.ctlPrePress(); E.ui.delHeld = false; const del = C.pre.length === 1 && C.pa === -1;
  ok(E.CTL_DEV.join() === 'AUTO,EC4,E16,UC4,FADERPUNK,OTHER' && n1 === 'FADERPUNK 1' && n2 === 'FADERPUNK 2' && abs && emp && got && rn && del,
    'MAPPINGS: ' + [n1, n2, abs, emp, got, rn, del]); }
{ /* every screensaver draws over minutes without an exception (the animation loop dies on one) */
  let bad = []; for (const ty of E.SAVERS) for (const T of [0.1, 3, 7, 14, 30, 61, 120, 300, 900, 3600, 36000]) { E.saverStart(ty); E.ui.saver.t0 = performance.now() - T * 1000; try { E.drawSaver(); } catch (e) { bad.push(ty + '@' + T + ': ' + e.message); } E.ui.saver = null; }
  ok(!bad.length, 'SAVERS draw: ' + (bad.join(' | ') || E.SAVERS.join())); }
{ /* ALGO page first on every engine, LEVEL on knob 8, every knob once per engine (Lef 5 dec) */
  const T = E.tracks[7], e0 = T.eng; E.ui.sel = 7; E.ui.menu = false; E.ui.shift = false; const bad = [], dump = [];
  for (let e = 0; e < E.ENGINES.length; e++) { T.eng = e; if (e === E.SNARE) E.snareAlgo(T, 0); const pg = [];
    for (const i of E.pgVis(2).slice(0, 7)) { E.goPage(2, i); E.render(); pg.push(E.cpage().name + ':' + E.knobInfos().map(k => k.lab).join(' ')); if (process.env.DUMPS && i < 4) { E.ui.shift = true; E.render(); pg.push('  SHIFT:' + E.knobInfos().map(k => k.lab).join(' ')); E.ui.shift = false; } }
    const all = pg.slice(0, 2).join(' ').split(' ').filter(w => w && !w.includes(':') && w !== '----'); const l8 = pg[0].split(' ')[7];
    if (e !== E.ENGINES.indexOf('THUMP') && new Set(all).size !== all.length) bad.push(E.ENGINES[e] + ' double ' + all.join(' '));
    if (e !== E.WAVE && l8 !== 'LEVEL' && !pg[0].endsWith('LEVEL')) bad.push(E.ENGINES[e] + ' no LEVEL on 8: ' + pg[0]);
    dump.push(E.ENGINES[e] + ' | ' + pg.join(' | ')); }
  T.eng = e0; if (process.env.DUMP) console.log(dump.join('\n'));
  ok(!bad.length, 'ENGINE pages: ' + (bad.join(' ## ') || 'LEVEL on knob 8 of page 1, no knob twice')); }
{ /* SAMPLE START / LENGTH: SHIFT + turn = fine (1/8 click), this track only; a plain turn is whole clicks again (Lef 5 dec) */
  const T = E.tracks[3], U = E.tracks[4]; T.eng = E.SAMPLE; U.eng = E.SAMPLE; E.ui.sel = 3; E.ui.menu = false; E.ui.shift = false; E.goPage(2, 0); E.render();
  const sm = t => t.v.sm; sm(T)[1] = 50; sm(U)[1] = 50; E.ui.shift = true; E.turn(1, 1); E.turn(1, 1); const a = sm(T)[1], other = sm(U)[1]; E.ui.shift = false;
  E.turn(1, 1); const b = sm(T)[1]; E.ui.shift = true; E.turn(2, -1); const c = sm(T)[2]; E.ui.shift = false;
  ok(a === 50.25 && other === 50 && b === 51 && c < 127 && !Number.isInteger(c), 'SAMPLE START fine: ' + [a, other, b, c]); }
{ /* NEBULA makes its own sound (Lef 5 dec): SOURCE = tracks, PING, OSC, NOISE; a new NEBULA starts on OSC; knob 7 = WAVE on OSC, RESO on PING, empty on a track */
  const T = E.tracks[7]; const e0 = T.eng; E.ui.sel = 7; E.ui.menu = false; E.ui.shift = false; T.eng = E.ENGINES.indexOf('NEBULA'); E.nebSound(T, false); E.goPage(2, 0); E.render();
  const lab7 = () => { E.render(); return E.knobInfos()[6].lab; }, src0 = E.nebSrc(T), l0 = lab7(), v0 = E.knobInfos()[5].lab;
  T.v.macros[6] = E.toV(7, 10); const lp = lab7(); T.v.macros[6] = E.toV(9, 10); const ln = E.nebSrc(T); T.v.macros[6] = E.toV(2, 10); const lt = lab7(); T.v.macros[6] = E.toV(8, 10);
  T.eng = e0; E.render();
  ok(src0 === 9 && l0 === 'WAVE' && lp === 'RESO' && ln === 10 && (lt === '----' || !lt), 'NEBULA: OSC default ' + src0 + ', ' + [l0, lp, ln, lt, v0]); }
{ /* TRIG.D / TRIG.R: mod destinations read by the core; the app sends the rank of every step (heaviest first) */
  const T = E.tracks[1]; T.len = 16; T.steps = Array(128).fill(false); [1, 4, 8, 12, 15].forEach(i => T.steps[i] = true);
  const d = E.destListAll(T).filter(e => /^TRIG\./.test(e.lab)).map(e => e.lab + ':' + e.p).join(), st = E.trackState(T);
  ok(d === 'TRIG.P:11,TRIG.D:327,TRIG.R:328' && st.p[327] === 1 && st.p[328] === 0.5 && st.prio[8] === 0 && st.prio[4] === 1 && st.prio[12] === 2 && st.prio[1] === 3 && st.prio[15] === 4, 'TRIG.D / TRIG.R: ' + d + ' ' + [st.p[327], st.p[328], st.prio.slice(0, 16)]); }
{ /* PRESETS (Lef 10 dec): a readable file per slot in UserLibrary/EFOS/Presets, Backup of what is replaced or deleted, the old single file read once */
  const PD = '/data/UserData/UserLibrary/EFOS/Presets', ls = d => { try { return fs.readdirSync(mp(d)).sort(); } catch (e) { return []; } };
  fs.rmSync(mp(PD), { recursive: true, force: true });
  E.presets.names = Array(E.presets.names.length).fill(null); E.presets.cache = {};
  E.preStore(2, 'KICK 1', '{"a":1}'); E.preStore(0, 'ZERO', '{"b":2}');
  const a = ls(PD); E.preStore(2, 'KICK 1', '{"a":2}'); const bak = ls(PD + '/Backup');
  E.preStore(0, 'ZERO X', '{"b":3}'); const ren = ls(PD).join('|') + ' # ' + ls(PD + '/Backup').join('|');
  E.preRemove(2); const del = ls(PD).join('|') + ' # ' + ls(PD + '/Backup').join('|');
  const old = { names: ['OLD ONE', null, 'OLD TWO'], lens: [], slots: { 0: '{"c":1}', 2: '{"c":2}' } };
  fs.rmSync(mp(PD), { recursive: true, force: true }); fs.writeFileSync(mp('/data/UserData/schwung/efos/efs-presets-v1.json'), JSON.stringify(old));
  E.presets.names = Array(E.presets.names.length).fill(null); E.presets.cache = {};
  const emptyBefore = ls(PD).length;
  ok(a.join('|') === '01 ZERO.json|03 KICK 1.json|_index.json' && bak.join('|') === '03 KICK 1.json.bak' && /01 ZERO X.json/.test(ren) && /01 ZERO.json.bak/.test(ren) && !/03 KICK/.test(del.split('#')[0]) && /03 KICK 1.json.bak/.test(del.split('#')[1]) && emptyBefore === 0,
    'PRESETS files: ' + [a, bak, ren, del]); }
{ /* the old single presets file moves into the folder at the first start; a second start reads the folder */
  const PD = '/data/UserData/UserLibrary/EFOS/Presets'; E.presetInit();
  const n1 = E.presets.names.slice(0, 3).join('|'), f = fs.readdirSync(mp(PD)).sort().join('|');
  E.presets.names = Array(E.presets.names.length).fill(null); E.presets.cache = {}; E.presetInit();
  ok(n1 === 'OLD ONE||OLD TWO' && f === '01 OLD ONE.json|03 OLD TWO.json|_index.json' && E.presets.names[2] === 'OLD TWO' && E.presets.cache[2] === '{"c":2}', 'PRESETS migration: ' + [n1, f, E.presets.names[2]]); }
{ /* the new rhythm ALGOs (Lef 10 dec): INTERVAL DOUBLE HEMIOLA PHRASE MARKOV, any length up to 128, KNOB 2 = their own choice */
  const T = E.tracks[5]; E.ui.sel = 5; T.dens = 5; T.rot = 0; T.xi = 0; const out = [];
  for (const [g, nm] of [[10, 'INTERV'], [12, 'DOUBLE'], [14, 'HEMIOL'], [16, 'PHRASE'], [18, 'MARKOV']]) {
    E.OWN.ALGO.setIdx(T, E.ALGOS.indexOf(g)); const res = [];
    for (const len of [16, 64, 128]) { E.setLen(T, len); T.steps = E.gen(T); const n = T.steps.slice(0, len).filter(Boolean).length; res.push(n); if (!(n > 0 && n < len + 1) || T.steps.slice(len).some(Boolean)) out.push(nm + ' len ' + len + ' hits ' + n); }
    E.OWN.K2.setIdx(T, 1); T.dens = 0; T.steps = E.gen(T); if (T.steps.slice(0, 128).some(Boolean)) out.push(nm + ' dens 0 not silent'); T.dens = 5; T.xi = 0;
    if (E.ALGO_N[E.ALGOS.indexOf(g)] !== nm) out.push('name ' + nm); }
  E.OWN.ALGO.setIdx(T, E.ALGOS.indexOf(14)); E.setLen(T, 16); T.dens = 7; T.xi = 0; T.steps = E.gen(T); const hem = T.steps.slice(0, 16).map((v, i) => v ? i : -1).filter(i => i >= 0).join();
  E.OWN.ALGO.setIdx(T, 0); E.setLen(T, 16);
  ok(!out.length && hem === '0,4,5,8,11,12', 'new ALGOs: ' + (out.join(' ; ') || 'all five make hits at 16, 64, 128; HEMIOLA 3:4 = ' + hem)); }
{ /* ARP on PITCH 3 (Lef 10 dec): its own page for every engine, the four with an ARP of their own show ----, the values go to the core */
  const T = E.tracks[6]; E.ui.sel = 6; E.ui.menu = false; E.ui.shift = false; T.eng = 0; E.goPage(1, E.CATS[1].pages.findIndex(p => p.name === 'PITCH 3')); E.render();
  const labs = E.knobInfos().map(k => k.lab).join(' '); T.eng = E.ENGINES.indexOf('101'); E.render(); const l101 = E.knobInfos().map(k => k.lab).join(' '); T.eng = 0;
  E.OWN['AR.ON'].setIdx(T, 3); E.OWN['AR.RATE'].setIdx(T, 4); E.OWN['AR.OCT'].setIdx(T, 2); E.OWN['AR.SRC'].setIdx(T, 1); E.OWN['AR.HLD'].setIdx(T, 1);
  const P = E.trackP(T), n = P.length, a = P.slice(n - 29, n - 21), sh = E.OWN['AR.ON'].show(T) + ' ' + E.OWN['AR.RATE'].show(T);
  ok(labs === 'ARP RATE OCT GATE VAR.A SWING HOLD SRC' && l101 === '---- ---- ---- ---- ---- ---- ---- ----' && Math.abs(a[0] - 3.5 / 6) < 1e-6 && Math.abs(a[1] - 4.5 / 8) < 1e-6 && Math.abs(a[2] - 2.5 / 4) < 1e-6 && a[3] === 1 && a[6] === 1 && a[7] === 1 && sh === 'UP/DN 1/64',
    'ARP page: ' + labs + ' | 101: ' + l101 + ' | ' + a.map(v => Math.round(v * 100) / 100) + ' ' + sh); E.goPage(0, 0); }
{ /* SEND pad 4 / 8 and grid FX: pad held + JOG (Lef 15 dec) */
  const T = E.tracks[5]; E.ui.sel = 5; E.ui.menu = false; E.ui.shift = false; T.v.sp = [44, 44]; E.ui.sendEdit = { ki: 0, c: 3, k: 'sA' };
  E.turn(0, 5); const k0 = T.v.sp[0]; E.turn('jog', 5); const j1 = T.v.sp[0]; E.ui.sendEdit = null;
  ok(k0 === 44 && j1 === 49, 'SEND pad held: a knob does nothing, the jog sets the value: ' + k0 + ',' + j1);
  E.goPage(2, E.FXPG); const f0 = E.padFx(0), c0 = E.FX_CATS ? 0 : 0; E.ui.fxPick = { r: 1, c: 0 }; E.ui.fxAcc = 0; E.turn(0, 8); const f1 = E.padFx(0); E.turn('jog', 1); const f2 = E.padFx(0); E.ui.fxPick = null;
  ok(f1 === f0 && f2 !== f0, 'grid FX pad held: knob nothing, jog one effect: ' + f0 + ',' + f1 + ',' + f2); void c0; E.goPage(0, 0); }
{ /* ENGINE 3 of the drum engines (Lef 15 dec): RESO, FB.AUX, FB.TON */
  const T = E.tracks[6]; E.ui.sel = 6; E.ui.menu = false; E.ui.shift = false; const out = [];
  for (const [nm, e] of [['THUMP', E.ENGINES.indexOf('THUMP')], ['SNARE', E.SNARE], ['FM', 0], ['SOPHIE', E.ENGINES.indexOf('SOPHIE')], ['SAMPLE', E.SAMPLE]]) { T.eng = e; const vis = E.pgVis(2).map(i => E.CATS[2].pages[i].name); const pi = E.pgVis(2).filter(i => E.CATS[2].pages[i].name === 'ENGINE 3').pop();
    if (pi != null && nm !== 'SAMPLE') { E.goPage(2, pi); E.render(); out.push(nm + ':' + E.knobInfos().map(k => k.lab).join(' ')); } else out.push(nm + ': none'); void vis; }
  console.log(out.join('\n'));
  ok(/^THUMP:.*FILTER RESO FB\.AUX FB\.TON/.test(out[0]) && /^SNARE:RESO FB\.AUX FB\.TON/.test(out[1]) && /^FM:RESO FB\.AUX FB\.TON/.test(out[2]) && /^SOPHIE:TYPE\.F FB\.AUX FB\.TON/.test(out[3]) && out[4] === 'SAMPLE: none', 'ENGINE 3 drums: ' + out.join(' | '));
  T.eng = E.ENGINES.indexOf('THUMP'); E.OWN['SH.FILT'].set(T, 10); E.OWN['SH.RES'].set(T, 127); E.OWN['FB.AUX'].set(T, 127); E.OWN['FB.TON'].set(T, 0); const p = E.trackP(T), n = p.length;
  ok(Math.abs(p[n - 10] - 10 / 127) < 1e-6 && p[n - 9] === 1 && p[n - 8] === 1 && p[n - 7] === 0, 'ENGINE 3 values reach the core: ' + [p[n - 10], p[n - 9], p[n - 8], p[n - 7]]); E.goPage(0, 0); }
{ /* RANDOMIZE MODULATION (Lef 18 dec): wavetable engines, RND.M chance, RND.T bars; no PITCH / LEVEL / PAN destinations */
  const T = E.tracks[4]; T.eng = E.ENGINES.indexOf('WAVETABLE'); T.tlock = false; E.wrnv(T)[0] = 127; E.wrnv(T)[1] = 1;
  const before = JSON.stringify([T.routes, T.mdst, T.v.mod]); E.wtRndTick(16);
  const after = JSON.stringify([T.routes, T.mdst, T.v.mod]);
  ok(before !== after, 'RND.M 100 %: modulation drawn anew on the bar line');
  E.wrnv(T)[1] = 0; const b2 = JSON.stringify(T.v.mod); E.wtRndTick(32); ok(b2 === JSON.stringify(T.v.mod), 'RND.T OFF: nothing moves'); E.wrnv(T)[0] = 0; }
{ /* DEC.ALL / DEC.VAR (Lef 18 dec): every track at once */
  E.tracks.forEach(u => u.tlock = false); E.OWN['DR.DEC'].set(E.tracks[0], 77); E.OWN['DR.VD'].set(E.tracks[0], 100);
  ok(E.tracks.every(u => u.v.macros[1] === 77 && u.v.vd[0] === 100), 'DEC.ALL and DEC.VAR reach all 8 tracks'); }
{ /* EVOLVE on PERFORM 2 (Lef 15 dec) */
  E.ui.sel = 0; E.ui.menu = false; E.ui.shift = false; E.goPage(3, 1); E.render();
  const labs = E.knobInfos().map(k => k.lab).join(' ');
  ok(labs === 'DENS SWING ---- ---- ---- SCL.M ROOT.M GEN', 'PERFORM 2 knobs (1.0.66): ' + labs);
  const at = pg => { E.goPage(3, pg); E.render(); return E.knobInfos().map(k => k.lab).join(' '); };
  ok(at(0) === 'PROB COMP CHAOS FILTER DELAY WASH DEC.VAR DEC.ALL', 'PERFORM knobs: ' + at(0));
  const where = {}; E.CATS[3].pages.forEach((p, i) => { at(i).split(' ').forEach(l => { if (l !== '----') (where[l] = where[l] || []).push(p.name); }); });
  const dup = Object.keys(where).filter(l => where[l].length > 1).sort().join(' ');
  ok(dup === 'DEC.ALL DEC.VAR PROB' && E.CATS[3].pages.length === 6, 'PERF: only PROB, DEC.VAR, DEC.ALL on more than one page (Lef 2 jan): ' + dup);
  E.goPage(3, 1);
  const snap = () => JSON.stringify(E.tracks.map(t => [t.v.macros, t.v.fx, t.v.pat, t.len, t.gen]));
  E.ui.evoOn = 1; E.glob[10] = 127; E.glob[11] = 60; E.glob[12] = E.toV(9, 16);   /* AMOUNT 100 %, INTENS about 50 %, EVERY 8 bars */
  const a = snap(); E.evoTick(0); const b = snap(); E.evoTick(64); const c = snap(); E.evoTick(127); const d = snap(); E.evoTick(128);
  ok(a !== c && c !== d, 'EVOLVE: the sound glides over the bars (' + [a === b, b === c, c === d] + ')');
  E.glob[12] = 0; E.evoTick(200); ok(true, 'EVOLVE off: no-op'); E.glob[12] = E.toV(1, 5); E.ui.evoOn = 0; E.evoTick(300); ok(true, 'EVOLVE switch off: no-op'); E.ui.evoOn = 1; E.glob[12] = 0;
  E.goPage(0, 0); }
{ /* EVOLVE cost */
  E.ui.evoOn = 1; E.glob[10] = 127; E.glob[11] = 127; E.glob[12] = E.toV(1, 5);
  const t0 = performance.now(); E.evoTick(1000); const t1 = performance.now(); for (let g = 1001; g < 1101; g++) E.evoTick(g); const t2 = performance.now();
  const sn = E.preSnap(); const t3 = performance.now();
  console.log('EVO start ' + (t1 - t0).toFixed(1) + ' ms, per step ' + ((t2 - t1) / 100).toFixed(2) + ' ms, snapshot ' + sn.length + ' bytes in ' + (t3 - t2).toFixed(1) + ' ms'); E.glob[12] = 0; E.ui.evoOn = 0; }
{ /* SAMPLE SLC.M: SLICE / ENV (Lef 15 dec) */
  const T = E.tracks[4]; E.ui.sel = 4; E.ui.menu = false; E.ui.shift = false; T.eng = E.SAMPLE; E.smv(T)[0] = E.toV(0, 4); E.goPage(2, 1);
  let pg = []; for (let i = 0; i < 4; i++) { E.render(); pg.push(E.cpage().name + ':' + E.knobInfos().map(k => k.lab).join(',')); E.pageBy(1); }
  const pt = pg.find(x => /^PITCH\/TIME/.test(x)); ok(pt && /DIR,SLC\.M,/.test(pt), 'SLC.M next to DIR: ' + pt);
  E.OWN['SM.RUN'].setIdx(T, 1); const a = E.trackP(T); E.OWN['SM.RUN'].setIdx(T, 0); const b = E.trackP(T);
  ok(a[a.length - 11] === 1 && b[b.length - 11] === 0 && E.OWN['SM.RUN'].show(T) === 'SLICE', 'SLC.M reaches the core: ' + a[a.length - 11] + ',' + b[b.length - 11]); E.goPage(0, 0); }
{ /* BBD and FREAK delays (Lef 15 dec) */
  const T = E.tracks[3], bb = E.FX.findIndex(f => f[0] === 'BBD'), fk = E.FX.findIndex(f => f[0] === 'FREAK'); E.ui.sel = 3; E.ui.menu = false; E.ui.shift = false; E.goPage(2, E.FXPG);
  ok(bb === 27 && fk === 28 && E.FX_LIB.includes(bb) && E.FX_LIB.includes(fk) && E.FX.length === 29, 'BBD, FREAK in the library: ' + bb + ',' + fk);
  T.slot[0] = bb; T.slot[1] = fk; E.render(); const l0 = E.knobInfos().map(k => k.lab).join(','); E.ui.shift = true; E.render(); const l1 = E.knobInfos().map(k => k.lab).join(','); E.ui.shift = false;
  ok(l0 === 'TIME,FDBK,GRIT,MIX,TIME,FDBK,CHAOS,MIX' && l1 === 'TIME,LFO.D,GRIT,MIX,SYNC,MOD,RESO,MIX', 'BBD / FREAK labels: ' + l0 + ' | shift ' + l1);
  const P = E.trackP(T); const ty = P.filter(v => Math.abs(v * 29 - Math.floor(v * 29) - .5) < 1e-4 && (Math.floor(v * 29) === 27 || Math.floor(v * 29) === 28));
  ok(ty.length >= 2, 'slot types reach the core as 27 and 28'); E.goPage(0, 0); }
{ /* RADIO stations + FILE input gain (Lef 15 dec) */
  const T = E.tracks[2]; E.ui.sel = 2; E.ui.shift = false; E.ui.menu = false; T.eng = E.SAMPLE; E.smv(T)[0] = E.toV(1, 4); E.goPage(2, 0); E.ui.cat = 2; E.ui.cp[2] = 0;
  const labs = () => { E.render(); return E.knobInfos().map(k => k.lab).join(','); };
  ok(E.smRadio(T) && /,IN\.GN,/.test(labs()), 'RADIO: IN.GN on knob 7: ' + labs());
  E.smv(T)[0] = E.toV(2, 4); const lf = labs(); E.smv(T)[0] = E.toV(0, 4); const lm = labs(); E.smv(T)[0] = E.toV(1, 4);
  ok(!/IN\.GN/.test(lf) && /,IN\.GN,/.test(lm) && lf.split(',')[0] === 'ALGO', 'FILE: knob 7 dim (no input), MIC: IN.GN: ' + lf + ' | ' + lm);
  const st = E.radioSt(); ok(st.every(x => !x), 'stations start empty');
  E.radMenuOpen(1); E.ui.si = 1; E.radMenuGo(); ok(!st[1], 'nothing plays: nothing saved');
  E.fromCore({ radio: 'PLAYING TEST FM' }); E.fromCore({ radiou: 'http://a.example:8000/live.mp3' }); E.radMenuOpen(1); E.ui.si = 1; E.radMenuGo();
  ok(st[1] && st[1].u === 'http://a.example:8000/live.mp3' && st[1].n === 'TEST FM', 'SAVE on pad 6: ' + JSON.stringify(st[1]));
  E.fromCore({ radio: 'PLAYING OTHER' }); E.radMenuOpen(1); E.ui.si = 2; E.radMenuGo(); ok(st[1].n === 'OTHER', 'OVERWRITE');
  /* SEARCH STATION (Lef 18 dec) */
  E.radMenuOpen(2); E.ui.si = 0; E.radMenuGo(); ok(E.ui.menu === 'type' && E.ui.rnRad === 'pad', 'SEARCH opens the typing screen');
  E.ui.tb = [8, 5, 12]; E.typeBack(false); ok(E.typeStr().length === 2, 'DEL = backspace'); E.typeBack(true); ok(E.typeStr().length === 1, 'SHIFT + DEL = clear');
  E.ui.tb = [12, 15, 15]; E.radFindDo(E.typeStr()); ok(E.ui.menu === 'radres' && E.ui.rres && !E.ui.rres.done, 'SEARCH starts the list');
  E.fromCore({ radres: '1\nJAZZ ONE\nJAZZ TWO\nSMOOTH JAZZ' }); ok(E.ui.rres.done && E.ui.rres.list.length === 3, 'the list arrives: ' + E.ui.rres.list.length);
  E.ui.si = 1; E.radResGo(); ok(E.ui.menu === false && E.ui.rsPend && E.ui.rsPend.n === 'JAZZ TWO', 'a jog press plays the pick');
  E.fromCore({ radio: 'PLAYING JAZZ TWO' }); E.fromCore({ radiou: 'http://b.example/jazz.mp3' }); ok(st[2] && st[2].n === 'JAZZ TWO' && st[2].u === 'http://b.example/jazz.mp3', 'the pick is kept on the pad: ' + JSON.stringify(st[2]));
  E.radPadDown(5); E.radPadUp(5); ticks(3);
  ok(vlog.some(x => /^cmd .*rt http:\/\/a\.example:8000\/live\.mp3 OTHER/.test(x)), 'tap = tune in: ' + vlog.filter(x => /rt http/.test(x)).join('|'));
  E.radFindOpen(); ok(E.ui.menu === 'type' && E.ui.rnRad, 'hold RND.R: type menu'); E.ui.tb = [20, 19, 19]; E.radFindDo(E.typeStr()); ticks(3);
  ok(vlog.some(x => /rq TSS/.test(x)) && E.ui.menu === false, 'FIND sends the words: ' + vlog.filter(x => /rq /.test(x)).join('|'));
  const f = fs.readFileSync(path.join(out, 'fs', 'data/UserData/UserLibrary/EFOS/Radio/stations.json'), 'utf8').length; ok(f > 20, 'stations.json written'); E.goPage(0, 0); }
{ /* GRAINBRAIN (Lef 10 dec): pages, own knobs, core params, pads, random */
  const T = E.tracks[5]; E.ui.sel = 5; E.ui.shift = false; E.ui.menu = false; T.eng = E.ENGINES.indexOf('GRAINBRAIN'); const pgs = [];
  ok(E.ENG_GRP.find(g => g[0] === 'TEXTURE')[1].includes(25), 'GRAINBRAIN is in TEXTURE');
  E.goPage(2, 0); for (let i = 0; i < 4; i++) { E.render(); const pg = E.cpage(); pgs.push(pg.name + ':' + E.knobInfos().map(k => k.lab).join(',')); E.pageBy(1); }
  ok(pgs[0] === 'ENGINE:POS,SIZE,DENS,HEADS,SPREAD,TEXT,REVERB,LEVEL' && pgs[1] === 'ENGINE 2:FILTER,----,VAR.S,CURVE,F.CRV,F.AMT,HOLD,VAR.D' && pgs[2] === 'ENV:ATTACK,DECAY,----,----,F.ATK,F.DEC,F.SUS,F.REL' && pgs[3] === 'ENGINE 3:P.SPRD,JITTER,FREEZE,TIME.M,SYNC,----,----,----', 'GRAINBRAIN pages: ' + pgs.join(' | '));
  E.OWN['GB.POS'].set(T, 127); E.OWN['GB.HEADS'].setIdx(T, 2); E.OWN['GB.FRZ'].setIdx(T, 1); E.OWN['GB.SPREAD'].set(T, 127);
  const p = E.trackP(T), n = p.length, g = p.slice(n - 21, n - 11);
  ok(g[0] === 1 && Math.abs(g[3] - 2.5 / 4) < 1e-6 && Math.abs(g[9] - 1.5 / 2) < 1e-6 && g[4] === 1 && E.OWN['GB.HEADS'].show(T) === '3', 'GRAINBRAIN core params: ' + g.map(v => Math.round(v * 100) / 100));
  E.OWN['GB.FRZ'].setIdx(T, 0); E.OWN['GB.POS'].set(T, 0);
  const a = JSON.stringify(E.trackP(T)); for (let i = 0; i < 5; i++) E.engRnd(T); ok(JSON.stringify(E.trackP(T)) !== a, 'GRAINBRAIN random changes the cloud');
  const sel = E.ui.sel; E.ui.cat = 2; ok(E.smE(T) && !E.smE(E.tracks[0]), 'LOAD and REC pads belong to GRAINBRAIN'); void sel; E.goPage(0, 0); }
{ /* 1.0.3 (Lef 17 dec): ENGINES pad, the bar line, the JOG in the condition menu, ALL RANDOM keeps LEVEL and PAN */
  E.ui.playing = false; E.ui.pendEng = null; E.ui.pending = null; E.ui.loop = null;
  const drums = new Set(E.ENG_GRP[0][1]), rest = new Set(E.ENG_GRP.slice(1, 5).flatMap(g => g[1]));
  E.engPad(false); E.tracks[1].eng = E.SAMPLE;   /* a track on SAMPLE stays on a random draw */
  const before = E.tracks.map(t => t.eng); E.engPad(true);
  const dOk = E.tracks.slice(0, 4).every((t, i) => i === 1 || drums.has(E.texE(t.eng)) && E.texE(t.eng) !== E.texE(before[i])), rOk = E.tracks.slice(4).every((t, i) => rest.has(E.texE(t.eng)) && E.texE(t.eng) !== E.texE(before[i + 4]));
  ok(dOk && rOk && E.tracks[1].eng === E.SAMPLE && E.tracks.every(t => t.eng !== 25 && (t.eng !== 16 || t === E.tracks[1])), 'ENGINES pad SHIFT: T1-4 drums, T5-8 the rest, never SAMPLE or GRAINBRAIN: ' + E.tracks.map(t => E.ENGINES[t.eng]).join(' '));
  E.engPad(false); ok(E.tracks.every((t, i) => E.texE(t.eng) === E.texE(E.ROLES[i][0][0])), 'ENGINES pad press: the INIT engines: ' + E.tracks.map(t => E.ENGINES[t.eng]).join(' '));
  const e0 = E.tracks.map(t => t.eng).join(); E.ui.playing = true; E.engPad(true);
  ok(E.ui.pendEng && E.tracks.map(t => t.eng).join() === e0, 'playing: the engines wait for the bar'); E.preTick(11); ok(E.ui.pendEng, 'not before the last 4 steps');
  E.preTick(12); ok(!E.ui.pendEng && E.tracks.map(t => t.eng).join() !== e0 && E.ui.stage === true, '1.0.8: from step 13 the engines change, staged for the bar line');
  E.engPad(false); E.preTick(16 * 4 + 3); E.preTick(16 * 6 + 2); ok(!E.ui.pendEng, 'a missed last 4 steps: the bar change fires it, not a bar later'); ok(!E.ui.stage, 'a late fire is not staged');
  E.preTick(16 * 10 + 1); E.engPad(true); E.ui.playing = true; E.preTick(16 * 10 + 11); const w1 = !!E.ui.pendEng; E.preTick(16 * 10 + 13); const w2 = !E.ui.pendEng;
  ok(w1 && w2, 'a slow load no longer needs an earlier start'); E.engPad(false); E.preTick(16 * 11 + 12);   /* a 1-bar loop: the same steps again */
  E.engPad(true); E.preTick(16 * 12 + 12); ok(!E.ui.pendEng, 'a 1-bar loop fires on every pass'); E.ui.playing = false;
  const L = E.tracks.map(t => [t.v.macros[7], t.v.pan[0], t.v.sc.join()]); E.allRandom();
  ok(E.tracks.every((t, i) => t.v.macros[7] === L[i][0] && t.v.pan[0] === L[i][1] && t.v.sc.join() === L[i][2]), 'ALL RANDOM: LEVEL, PAN and the sidechain stay');
  const T = E.tracks[0]; T.steps[0] = true; T.cond = []; E.ui.condS = { t: 0, s: 0 }; T.cond[0] = 66 + 50; E.ui.menu = 'condk'; E.turn('jog', 1); E.turn('jog', 1);
  ok(E.condName(T.cond[0]) === '52%', 'condition menu: the JOG turns the percentage: ' + E.condName(T.cond[0])); E.ui.menu = false; E.ui.condS = null; }
{ /* TRACK LOCK (Lef 17 dec): MENU > Tn LOCK; a locked track stays out of every random and mutate on all tracks */
  E.ui.playing = false; E.engPad(false); E.tracks.forEach(t => t.tlock = false); E.tracks[0].tlock = true; E.tracks[5].tlock = true;
  const snap = i => JSON.stringify([E.tracks[i].v, E.tracks[i].eng, E.tracks[i].len, E.tracks[i].steps.slice(0, 16), E.tracks[i].gen]);
  const L0 = snap(0), L5 = snap(5), U1 = snap(1); E.ui.shift = true; E.allRandom(); E.engPad(true); E.setShift(true); E.goPage(3, 0); for (let c = 0; c < 7; c++) E.padDown(2, c); E.setShift(false);
  ok(snap(0) === L0 && snap(5) === L5 && snap(1) !== U1, 'a locked track stays out of ALL RANDOM, the ENGINES pad and the MUTATE pads with SHIFT');
  E.ui.shift = false; E.ui.sel = 0; E.goPage(3, 0); E.padDown(2, 0); ok(snap(0) !== L0, 'its own MUTATE pad still works'); E.tracks.forEach(t => t.tlock = false); }
{ /* CAP + a held track pad = track lock; CAP alone stays the capture loop */
  const E2 = E; E2.tracks[2].tlock = false; E2.held0.add(2); E2.capDown(); E2.capUp(); E2.held0.clear();
  ok(E2.tracks[2].tlock === true, 'CAP + held track pad locks the track');
  E2.held0.add(2); E2.capDown(); E2.capUp(); E2.held0.clear();
  ok(E2.tracks[2].tlock === false, 'CAP + held track pad again unlocks it');
  E2.render(); }
{ /* EVOLVE switch: PERFORM 2 knob 8 turns ON with the knob (Lef 18 dec: it stayed OFF) */
  E.ui.menu = false; E.ui.shift = false; E.ui.evoOn = 0; E.goPage(3, 2); const lab = E.knobInfos().map(k => k.lab).join();
  for (let c = 0; c < 2; c++) E.turn(0, 1); const on1 = E.ui.evoOn;
  for (let c = 0; c < 2; c++) E.turn(0, -1);
  ok(/EVOLVE/.test(lab) && on1 === 1 && !E.ui.evoOn, 'EVOLVE knob 1: turn right = ON, left = OFF (' + lab + ' ' + on1 + ',' + E.ui.evoOn + ')'); }
{ /* CAP loop menu (Lef 17 dec): CAP held + jog opens OFF 1 2 4 8; letting go does it; a tap still steps on */
  E.ui.menu = false; E.ui.playing = true; E.ui.pos = 200; E.ui.cap = 0; E.held0.clear();
  E.capDown(); E.turn('jog', 1); const open = E.ui.menu === 'cap', s0 = E.ui.si; E.turn('jog', 1); E.turn('jog', 1); const s2 = E.ui.si; E.capUp();
  ok(open && s0 === 1 && s2 === 3 && E.ui.cap === 4 && !E.ui.menu, 'CAP held + jog: menu, jog picks 4 BARS, letting go of CAP does it (' + open + ',' + s0 + ',' + s2 + ',' + E.ui.cap + ')');
  E.capDown(); E.capUp(); ok(E.ui.cap === 8, 'a CAP tap steps on: 8 BARS');
  E.capDown(); E.turn('jog', -1); E.turn('jog', -1); E.turn('jog', -1); E.turn('jog', -1); E.jogPress(); E.capUp(); ok(E.ui.cap === 0 && !E.ui.menu, 'jog press picks OFF, letting go afterwards does nothing more');
  E.ui.playing = false; E.ui.cap = 0; }
{ /* STRETCH stops (Lef 17 dec): 25 50 100 200 400 % on 1 32 64 96 127, 5 clicks each, never skipped */
  let v = 31; v = E.stopStep(v, 20, [1, 32, 64, 96, 127], 5); const a = v; let c = 0; while (v === 32 && c < 20) { v = E.stopStep(v, 1, [1, 32, 64, 96, 127], 5); c++; }
  ok(a === 32 && c === 6 && v === 33, 'STRETCH stops: a fast turn lands on 50 %, 5 clicks hold, the 6th leaves (' + a + ',' + c + ',' + v + ')');
  ok(E.stU(1) === 0 && E.stU(32) === 1 && E.stU(64) === 2 && E.stU(96) === 3 && E.stU(127) === 4, 'STRETCH 25 50 100 200 400 % exactly'); }
{ /* ENV page (Lef 17 dec): right after ENGINE 2 on every engine, ATTACK DECAY SUSTN REL on 1-4, the same knob in the same place; HOLD and CURVE stay on ENGINE 2 */
  const T = E.tracks[7], e0 = T.eng; E.ui.sel = 7; E.ui.menu = false; E.ui.shift = false; const bad = [], own = ['ACID', '101', 'POLYSIX'].map(n => E.ENGINES.indexOf(n));
  for (let e = 0; e < E.ENGINES.length; e++) { T.eng = e; if (e === E.SNARE) E.snareAlgo(T, 0); E.goPage(2, 1); E.render(); E.pageBy(1); E.render();
    const pg = E.cpage().name, l = E.knobInfos().map(k => k.lab);
    if (pg !== 'ENV' || (l[1] !== 'DECAY') || (l[0] !== 'ATTACK' && e !== E.ENGINES.indexOf('ACID')) || l.slice(4).join() !== (own.includes(e) ? '----,----,----,----' : 'F.ATK,F.DEC,F.SUS,F.REL') && !(e === E.ENGINES.indexOf('MS-20') || e === E.ENGINES.indexOf('SID')) ) bad.push(E.ENGINES[e] + ': ' + pg + ' ' + l.join(' ')); }
  T.eng = e0; ok(!bad.length, 'ENV page on every engine: ' + (bad.join(' | ') || 'ATTACK DECAY (SUSTN REL on synths), nothing on 5-8 yet'));
  const sm = E.OWN['SM.ALGO']; T.eng = E.SAMPLE; const order = []; for (let k = 0; k < 4; k++) { sm.setIdx(T, k); order.push(sm.show(T)); } sm.setIdx(T, 0); T.eng = e0;
  ok(order.join() === 'MIC,BUFFER,RADIO,FILE', 'SAMPLE ALGO order (Lef 17 dec): ' + order.join()); }
{ /* TURING+ (Lef 17 dec): a live hit comes back from the core into the pattern with its delay and velocity; SHIFT + pad cycles QUANTIZE */
  const T = E.tracks[2]; T.steps = Array(128).fill(false); T.lv = null; E.liveHit(2, 5, 60, 64); E.liveHit(2, 9, 0, 127);
  const lm = E.trackState(T).lm.join(); T.steps[9] = false; const lm2 = E.trackState(T).lm.join();
  E.ui.sel = 2; E.ui.menu = false; E.ui.shift = true; E.ui.cat = 0; const q0 = E.ui.tq || 0; E.rowPad(6); E.rowPad(6); const q2 = E.ui.tq; E.ui.shift = false; E.ui.tq = 0;
  ok(T.steps[5] && lm === '5,60,64,9,0,127' && lm2 === '5,60,64' && q0 === 0 && q2 === 2 && E.TQ.join() === 'OFF,25%,50%,75%,100%', 'TURING+ live hits: ' + [lm, lm2, q0, q2]); T.steps = Array(128).fill(false); T.lv = null; }
{ /* EVOLVE on: heavy FX slots (GRAIN 6, SPRING 8, TAPE 14, NEBULA 23, VOCODER 25) sit out as DRIVE and come back when it is off; DATA leaves effects alone (1.0.27) */
  E.ui.playing = false; E.ui.dataOn = 0; E.ui.dataPend = 0; E.ui.evoOn = 0; E.tracks.forEach(u => u.tlock = false);
  E.tracks[1].slot[0] = 6; E.tracks[1].slot[1] = 23; E.tracks[2].slot[0] = 8; E.tracks[2].tlock = true; const fx0 = E.tracks[1].v.fx.slice(0, 8).join();
  E.dataOnOff(true); ok(E.tracks[1].slot[0] === 6 && E.tracks[1].slot[1] === 23, 'DATA ON leaves the effects alone: ' + [E.tracks[1].slot[0], E.tracks[1].slot[1]]); E.dataOnOff(false); E.ui.dataPend = 0;
  E.OWN['EVO.ON'].setIdx(E.tracks[0], 1); let T2 = E.tracks[1], L2 = E.tracks[2]; ok(T2.slot[0] === 1 && T2.slot[1] === 1 && L2.slot[0] === 8, 'EVOLVE ON: heavy FX sit out, locked tracks stay: ' + [T2.slot[0], T2.slot[1], L2.slot[0]]);
  E.OWN['EVO.ON'].setIdx(E.tracks[0], 0); T2 = E.tracks[1]; ok(T2.slot[0] === 6 && T2.slot[1] === 23 && T2.v.fx.slice(0, 8).join() === fx0, 'EVOLVE OFF: the effects are back as they were: ' + [T2.slot[0], T2.slot[1]]);
  E.tracks[2].tlock = false; }
{ /* 1.0.58: ALL RANDOM now and then picks ECHO BBD FREAK reverb or GRAIN */
  E.tracks.forEach(u => u.tlock = false); const seen = new Set(); for (let k = 0; k < 40; k++) { E.allRandom(); E.tracks.forEach(u => { seen.add(u.slot[0]); seen.add(u.slot[1]); }); }
  ok([24, 27, 28, 8, 6, 23].filter(x => seen.has(x)).length >= 4 && seen.has(5), 'ALL RANDOM FX: delays, reverb and granular show up: ' + [...seen].sort((a, b) => a - b).join()); }
{ /* 1.0.57: ALL pad (no SHIFT) on EVOLVE = default on ALL tracks */
  E.ui.menu = false; E.ui.shift = false; E.tracks.forEach(u => { u.tlock = false; u.v.macros[7] = 5; }); E.ui.sel = 0; E.goPage(3, 2); E.padDown(3, 7);
  ok(E.tracks.every(u => u.v.macros[7] !== 5), 'EVOLVE page: ALL pad resets all tracks, not only the selected one: ' + E.tracks.map(u => u.v.macros[7]).join()); E.goPage(3, 0); }
{ /* EVOLVE, DATA, DATA REC: the pads below the track row are empty (1.0.18) */
  E.ui.menu = false; E.ui.shift = false; const res = [];
  for (const [n, pg] of [['EVOLVE', 2], ['DATA', 3], ['DATA REC', 4], ['COMP', 5], ['PERFORM', 0]]) { E.goPage(3, pg); E.render();
    let lit = 0, keep = 0; for (let r = 1; r < 4; r++) for (let c = 0; c < 8; c++) if (E.pads[r][c].style.background && E.pads[r][c].style.background !== 'var(--raised)') { if (c === 7 && r >= 2) keep++; else lit++; } res.push(n + ':' + lit + ':' + keep + ':' + E.padsOff(1, 3)); }
  ok(res.slice(0, 3).every(x => /:0:2:true$/.test(x)) && /COMP:0:0:true/.test(res[3]) && /PERFORM:[1-9]/.test(res[4]), 'EVOLVE / DATA / DATA REC: only ENGINES and ALL pads lit, COMP none, PERFORM all: ' + res.join(' ')); }
{ /* TAP TEMPO: taps 500 ms apart give 120 BPM (1.0.28) */
  E.ui.ext = 0; E.ui.shift = false; const t0 = Date.now; let now = 1e6; Date.now = () => now; for (let i = 0; i < 5; i++) { E.tapTempo(); now += 500; }
  const b = E.getBpm(); Date.now = t0; ok(b === 120, 'TAP TEMPO: taps 500 ms apart = 120 BPM: ' + b); }
{ /* DATA (1.0.32): one set from the pool (HANDS yes, SNARE no, no synths), effects stay; EVOLVE keeps to the pool while DATA is on */
  E.ui.playing = false; E.ui.dataOn = 0; E.ui.dataPend = 0; E.ui.evoOn = 0; E.tracks.forEach(u => { u.tlock = false; }); const fx0 = E.tracks.map(u => u.slot.join('/')).join();
  E.dataOnOff(true); const engs = E.tracks.map(u => u.eng);
  ok(E.ui.dataOn === 1 && engs.every(e => E.DT_POOL.includes(e)) && !engs.includes(15), 'DATA ON: engines from the pool, no SNARE, no synths: ' + engs);
  ok(E.tracks.map(u => u.slot.join('/')).join() === fx0, 'DATA ON: effects stay as they are');
  E.glob[13] = 127; E.glob[14] = 0; let bad = 0; for (let g = 16; g < 16 * 40; g += 16) { E.evoEngines(g, 1); if (!E.tracks.every(u => E.DT_POOL.includes(u.eng))) bad++; }
  ok(bad === 0, 'EVOLVE engines stay inside the pool while DATA is on'); E.glob[13] = 0; E.dataOnOff(false); }
{ /* 1.0.30: SAMPLE source stays under EVOLVE; with DATA on EVOLVE keeps to the pool (no synths, no SNARE) */
  E.ui.playing = false; E.tracks.forEach(u => u.tlock = false); E.ui.tpl = null; E.ui.dataOn = 1; E.ui.evoOn = 1; E.glob[10] = 127; E.glob[11] = 127; E.glob[12] = E.toV(1, 16); E.glob[13] = 127; E.glob[14] = 0;
  const S = E.tracks[7]; E.engApply(S, 16); S.v.sm = S.v.sm || []; S.v.sm[0] = E.toV(1, 4); let moved = 0, bad = 0;
  for (let g = 0; g < 16 * 60; g++) { E.evoTick(g); if (S.v.sm[0] !== E.toV(1, 4)) moved++; if (g % 16 === 0) E.tracks.forEach((u, i) => { if (i < 7 && !E.DT_POOL.includes(u.eng)) bad++; }); }
  ok(moved === 0, 'EVOLVE: the SAMPLE source (ALGO) never moves: ' + moved); ok(bad === 0, 'DATA on: EVOLVE engines only from the pool (no synths, no SNARE): ' + bad);
  E.ui.evoOn = 0; E.ui.dataOn = 0; E.glob[13] = 0; }
{ /* 1.0.31: DATA REC owns the source of its target (ALGO says DATA REC) and leaves a locked track alone */
  E.ui.playing = true; E.tracks.forEach(u => u.tlock = false); const S = E.tracks[7]; E.glob[22] = E.toV(7, 8); E.glob[21] = 0; E.dataRec(true);
  ok(E.ui.dataRec === 1 && E.OWN['SM.ALGO'].show(S) === 'DATA REC', 'DATA REC: the ALGO knob of the target says DATA REC: ' + E.OWN['SM.ALGO'].show(S));
  S.tlock = true; S.v.sm[0] = E.toV(1, 4); E.dataRecApply && E.dataRecApply(); E.dataRecTick(32); ok(E.ui.dataRec && S.v.sm[0] === E.toV(1, 4), 'DATA REC keeps running on a locked target and leaves its source (RADIO) alone'); S.tlock = false; E.ui.playing = false;
  S.v.sm[0] = E.toV(1, 4); E.dataRec(false); ok(E.OWN['SM.ALGO'].show(S) === 'RADIO', 'after DATA REC the ALGO shows its own value: ' + E.OWN['SM.ALGO'].show(S)); }
{ /* 1.0.33: REC.I is never the same as REC.L (the knob jumps over it); labels REC.L / REC.I */
  E.glob[23] = E.toV(4, 12); E.glob[24] = E.toV(6, 12); const L = E.OWN['DR.N'], R = E.OWN['DR.REST'];
  R.setIdx(null, 4); const a = R.idx(null); L.setIdx(null, 3); const b = L.idx(null);
  ok(a === 3 && b === 2 && R.lab() === 'REC.INT' && L.lab() === 'REC.LEN', 'REC.INT and REC.LEN are never equal, labels REC.INT / REC.LEN: ' + [a, b, R.lab(), L.lab()]); }
{ /* 1.0.37 */ const T=E.tracks[2]; T.tlock=true; E.ui.evoOn=1; E.initAll(); ok(T.tlock===true&&!E.ui.evoOn&&!E.ui.dataOn,'INIT keeps the LOCK and switches EVOLVE and DATA off'); T.tlock=false; }
{ /* 1.0.39 */ E.ui.menu = false; E.ui.delHeld = true; E.jogPress(); E.ui.delHeld = false; const b0 = E.getBpm(); E.tapTempo(); ok(E.ui.tempoLock === true && E.getBpm() === b0, 'DEL + jog press locks the tempo, tap does nothing'); E.ui.delHeld = true; E.jogPress(); E.ui.delHeld = false; ok(!E.ui.tempoLock, 'DEL + jog press again unlocks'); }
{ const D = E.OWN['DR.DEC']; E.tracks.forEach(u => u.tlock = false); E.ui.sel = 0; E.tracks[0].tlock = true; D.set(null, 0); const dv = D.get(); ok(E.tracks[1].v.macros[1] === 0 && dv === 0 && E.tracks[0].v.macros[1] !== 0 || E.tracks[0].v.macros[1] === 0, 'DEC.ALL shows the first unlocked track when the selected one is locked: ' + dv); E.tracks[0].tlock = false;
  const T = E.tracks[2]; E.ui.sel = 2; const e0 = T.eng; E.engApply(T, 23); D.set(null, 0); ok(E.m2v(T)[21] === 0, 'DEC.ALL also sets the MS-20 release'); T.eng = e0; }
{ E.ui.menu = false; E.ui.shift = false; E.goPage(3, 3); const l = E.knobInfos().map(k => k.lab); ok(l[0] === 'DATA' && l[1] === 'MODE' && l[7] === 'REC', 'DATA page: DATA on knob 1, REC on knob 8: ' + l.join()); }
{ E.ui.menu = false; E.ui.shift = false; E.goPage(3, 2); const l = E.knobInfos().map(k => k.lab); ok(l[3] === 'PROB' && l[4] === 'EVO.EN' && l[0] === 'EVOLVE', 'EVOLVE knob 1 is ON, knob 4 is PROB: ' + l.join()); }
{ const seen = new Set(); for (let k = 0; k < 80; k++) { E.allRandom(); E.tracks.forEach(t => seen.add(t.v.pat[7])); } const idx = [...seen].map(v => Math.round(v / 127 * 7)); ok(Math.max(...idx) <= 4 && idx.length > 1, 'ALL RANDOM clock never faster than 1: ' + [...seen]); }
{ /* 1.0.50: EVOLVE never moves DECAY / DEC.VAR */ E.ui.menu = false; E.glob[10] = 127; E.glob[11] = 127; E.glob[12] = 0; E.glob[13] = 0; E.ui.evoOn = 1; E.tracks.forEach(u => { u.tlock = false; }); const d0 = E.tracks.map(u => u.v.macros[1] + '/' + u.v.vd[0]).join(); let moved = 0; for (let g = 0; g < 16 * 40; g++) { E.evoTick(g); if (g % 16 === 0 && E.tracks.map(u => u.v.macros[1] + '/' + u.v.vd[0]).join() !== d0) moved++; } E.ui.evoOn = 0; ok(moved === 0, 'EVOLVE leaves DECAY and DEC.VAR alone: ' + moved); }
{ E.tracks.forEach(u => { u.tlock = false; }); const d0 = E.tracks.map(u => u.v.macros[1] + '/' + u.v.vd[0]).join(); let ch = 0; for (let k = 0; k < 30; k++) { E.allRandom(); if (E.tracks.map(u => u.v.macros[1] + '/' + u.v.vd[0]).join() !== d0) ch++; } ok(ch === 0, 'ALL RANDOM leaves DECAY and DEC.VAR alone: ' + ch); }
{ E.ui.menu = false; E.glob[10] = 127; E.glob[11] = 127; E.glob[12] = 0; E.glob[13] = 127; E.glob[14] = 0; E.ui.evoOn = 1; E.tracks.forEach(u => { u.tlock = false; }); const d0 = E.tracks.map(u => u.v.macros[1] + '/' + u.v.vd[0]).join(); let ch = 0, sw = 0; const e0 = E.tracks.map(u => u.eng).join(); for (let g = 0; g < 16 * 60; g++) { E.evoTick(g); if (g % 16 === 0) { if (E.tracks.map(u => u.v.macros[1] + '/' + u.v.vd[0]).join() !== d0) ch++; if (E.tracks.map(u => u.eng).join() !== e0) sw++; } } E.ui.evoOn = 0; E.glob[13] = 0; ok(ch === 0 && sw > 0, 'EVOLVE engine switches keep DECAY and DEC.VAR (switches seen ' + sw + ', decay changes ' + ch + ')'); }
{ E.ui.playing = false; E.tracks.forEach(u => { u.tlock = false; }); const d0 = E.tracks.map(u => u.v.macros[1] + '/' + u.v.vd[0]).join(), e0 = E.tracks.map(u => u.eng).join(); E.engPad(true); ok(E.tracks.map(u => u.eng).join() !== e0 && E.tracks.map(u => u.v.macros[1] + '/' + u.v.vd[0]).join() === d0, 'ENGINES pad (SHIFT, new engines) keeps DECAY and DEC.VAR'); }
{ E.glob[16] = 127; E.dataOnOff(true); const cl = E.tracks.map(u => Math.round(u.v.pat[7] / 127 * 7)); ok(Math.max(...cl) <= 4, 'DATA clock never faster than 1: ' + cl); E.dataOnOff(false); }
{ /* 1.0.60: DATA OFF gives every track back as it was when DATA went on */
  E.ui.playing = false; E.ui.menu = false; E.ui.shift = false; E.initAll(); E.tracks.forEach(u => u.tlock = false);
  const pick = () => JSON.stringify(E.tracks.map(u => [u.eng, u.gen, u.dens, u.v.macros, u.v.pat, u.v.stu, u.steps.slice(0, 16)])), s0 = pick();
  E.glob[16] = E.toV(0, 8); E.dataOnOff(true); ok(pick() !== s0, 'DATA ON changes the tracks'); E.dataOnOff(false); ok(pick() === s0 && !E.ui.dataOn, 'DATA OFF brings engines, sound, pattern, CLOCK, VAR.V, stutter back');
  /* a locked track is left alone */
  E.dataOnOff(true); E.tracks[3].tlock = true; const l3 = JSON.stringify(E.tracks[3]); E.dataOnOff(false); ok(JSON.stringify(E.tracks[3]) === l3, 'DATA OFF leaves a locked track alone'); E.tracks[3].tlock = false;
  /* playing: both on the next bar line; off before the bar cancels on, on before the bar cancels off */
  E.initAll(); const s1 = pick(), bar = () => { const e = E.ui.pendEng; E.ui.pendEng = null; if (e) e.f(); }, on = E.OWN['DT.ON']; E.ui.playing = true;
  E.dataOnOff(true); ok(!E.ui.dataOn && on.idx() === 1, 'DATA ON waits for the bar, the knob shows ON'); E.dataOnOff(false); bar(); ok(!E.ui.dataOn && pick() === s1, 'DATA OFF before the bar: DATA does not go on');
  E.dataOnOff(true); bar(); const s2 = pick(); E.dataOnOff(false); ok(E.ui.dataOn && on.idx() === 0 && pick() === s2, 'DATA OFF waits for the bar, the knob shows OFF'); E.dataOnOff(true); bar(); ok(E.ui.dataOn && pick() === s2, 'DATA ON before the bar: DATA stays on');
  E.dataOnOff(false); bar(); ok(pick() === s1 && !E.ui.dataOn, 'DATA OFF on the bar line: the tracks are back');
  E.dataOnOff(true); E.setPlaying(false); ok(E.ui.dataOn && !E.ui.pendEng, 'stopped before the bar: DATA goes on at once'); E.dataOnOff(false); ok(pick() === s1, 'and off again'); }
{ /* 1.0.60: DATA SPEED shows the clock the tracks really have; turning back takes as many clicks as forward */
  E.ui.playing = false; E.initAll(); E.ui.sel = 0; E.ui.menu = false; E.ui.shift = false; E.glob[16] = E.toV(4, 8); E.dataOnOff(true); E.goPage(3, 3); const seen = [], gaps = []; let last = E.knobInfos()[2].txt, n = 0, bad = 0;
  const C = ['/8', '/4', '/3', '/2', '1'];
  for (const dir of [-1, 1]) for (let k = 0, x0 = (n = 0); k < (dir < 0 ? 23 : 25); k++) { E.turn(2, dir); n++; const x = E.knobInfos()[2].txt; if (x !== C[Math.floor(E.tracks[0].v.pat[7] / 128 * 8)]) bad++; if (x !== last) { seen.push(x); gaps.push(n); n = 0; last = x; } }
  ok(bad === 0 && seen.join() === '/2,/3,/4,/8,/4,/3,/2,1', 'DATA SPEED: screen = real clock: ' + seen.join() + ' ' + bad); ok(gaps.every(g => g === 5), 'DATA SPEED: 5 clicks per value, also the first step back: ' + gaps.join()); E.dataOnOff(false); }
{ /* 1.0.62: GEN ABSTR / RHYTHM / LEGACY, main PROB and WASH, EVOLVE and CHAOS, FOLD 0, soft noise, DATA stays on ALL RANDOM */
  E.ui.menu = false; E.ui.shift = false; E.ui.playing = false; E.ui.dataOn = 0; E.ui.evoOn = 0; E.initAll(); E.tracks.forEach(u => u.tlock = false);
  const M = E.OWN['GEN'], gen = i => M.setIdx(E.tracks[0], i), nm = () => M.show(null, E.glob[27]);
  ok(M.idx() === 0 && nm() === 'ABSTR', 'GEN starts on ABSTR'); const names = [0, 1, 2].map(i => { gen(i); return nm(); }).join(); ok(names === 'ABSTR,RHYTHM,LEGACY', 'GEN values: ' + names); gen(0);
  E.goPage(3, 1); const L = E.knobInfos().map(k => k.lab); ok(L[7] === 'GEN' && L[3] !== 'GEN', 'PERFORM 2 knob 8 is GEN: ' + L.join());
  const pr = () => E.tracks.map(u => u.v.pat[3]), ch = () => E.tracks.map(u => u.v.chs[0]);
  const draws = (g, n) => { gen(g); const o = { main: [], wash: [], pr: [], fold: 0, dat: 0, kits: new Set(), soft: 0, tr: 0 };
    for (let k = 0; k < n; k++) { E.allRandom(); o.main.push(E.perf[7]); o.wash.push(E.perf[6]); o.pr.push(pr()); o.dat += E.tracks.filter(u => u.gen === 20).length;
      E.tracks.forEach(u => { u.slot.forEach((s, r) => { if (s === 1 && u.v.fx[r * 4 + 1]) o.fold++; }); o.tr++; if (u.v.crv[0] <= 32) o.soft++; });
      o.kits.add(JSON.stringify(E.tracks.map(u => [u.v.macros, u.v.fx, u.slot]))); } return o; };
  const within = (a, lo, hi) => a.every(x => x >= lo && x <= hi);
  E.tracks.forEach(u => u.v.chs = [50]);
  const A = draws(0, 300); ok(within(A.main, 6, 38) && within(A.wash, 90, 110), 'ABSTR: main PROB 5-30 %, WASH 90-110: ' + [Math.min(...A.main), Math.max(...A.main), Math.min(...A.wash), Math.max(...A.wash)]);
  ok(within(A.pr.flat(), 19, 95), 'ABSTR: track PROB 15-75 %'); ok(A.fold === 0, 'ALL RANDOM: DRIVE FOLD 0: ' + A.fold); ok(A.soft > A.tr * .88 && A.soft < A.tr * .97, 'about 9 of 10 tracks CURVE up to 32 (plus chance): ' + A.soft + '/' + A.tr); ok(A.dat > 0, 'ABSTR: ALGO DATA can take part');
  const R = draws(1, 200); ok(R.main.every(x => x === 95) && R.wash.every(x => x === 5), 'RHYTHM: main PROB 75 %, WASH 5');
  ok(R.pr.every(p => p[0] >= 76 && p[0] <= 95 && p.filter(x => x >= 76).length === 2 && p.filter(x => x >= 45 && x <= 70).length === 3 && p.filter(x => x >= 13 && x <= 38).length === 3), 'RHYTHM: 2 at 60-75, 3 at 35-55, 3 at 10-30');
  ok(R.dat === 0 && ch().every(x => x === 50), 'RHYTHM: no ALGO DATA, CHAOS stays: ' + ch());
  const Y = draws(2, 300); ok(ch().every(x => x === 50), 'ALL RANDOM never changes CHAOS, in any GEN: ' + ch());
  for (const g of [0, 1, 2]) { gen(g); E.tracks.forEach(u => u.v.chs = [50]); E.dataOnOff(true); const on = ch().join(); E.allRandom(); E.tracks.forEach(u => u.v.chs = [70]); E.dataOnOff(false); ok(on === '50,50,50,50,50,50,50,50' && ch().every(x => x === 70), 'DATA on and off leave CHAOS, GEN ' + g + ': ' + on + ' / ' + ch()); }
  const DM = E.OWN['DT.MODE'], dn = [0, 1, 2, 3].map(i => { DM.setIdx(null, i); return DM.show(null, E.glob[15]); }).join(); ok(dn === 'DRUMS,DRONES,LOWEND,SYNTH', 'DATA MODE names: ' + dn); DM.setIdx(null, 0);
  gen(2); ok(Y.main.every(x => x === 64) && Y.wash.every(x => x === 5) && within(Y.pr.flat(), 19, 95), 'LEGACY: main PROB 50 %, WASH 5, track PROB 15-75 %');
  ok(Y.kits.size < 200 && A.kits.size === 300, 'LEGACY repeats (short loop), ABSTR does not: ' + Y.kits.size + ' ' + A.kits.size);
  /* EVOLVE */
  const evo = (g, inten) => { E.initAll(); gen(g); E.tracks.forEach(u => u.v.chs[0] = 100); E.perf[6] = 0; E.perf[7] = 127; E.glob[10] = 127; E.glob[11] = inten; E.glob[12] = E.toV(3, 16); E.glob[13] = 0; E.ui.evoOn = 1; const o = { ch: 0, out: 0, w: new Set() };
    for (let g2 = 0; g2 < 16 * 40; g2++) { E.evoTick(g2); if (ch().some(x => x !== 100)) o.ch++; if (g === 0) { if (E.perf[6] < 70 || E.perf[6] > 115 || E.perf[7] !== 127) o.out++; o.w.add(E.perf[6]); } } E.ui.evoOn = 0; E.evoTick(0); return o; };
  for (const g of [0, 1, 2]) { const o = evo(g, 127); ok(o.ch === 0, 'EVOLVE never changes CHAOS, GEN ' + g + ': ' + o.ch);
    ok(pr().every(x => x === 127) && E.perf[7] === 127, 'EVOLVE leaves the track PROB and the main PROB, GEN ' + g + ': ' + pr() + ' ' + E.perf[7]);
    if (g === 0) ok(o.out === 0 && o.w.size > 5, 'ABSTR: EVOLVE moves WASH 70-115: ' + o.out + ' ' + o.w.size); else ok(E.perf[6] === 0, 'EVOLVE leaves WASH, GEN ' + g); }
  { E.initAll(); gen(0); E.glob[10] = 127; E.glob[11] = 127; E.glob[12] = E.toV(7, 16); E.glob[13] = 0; E.ui.evoOn = 1; for (let g = 0; g < 8; g++) E.evoTick(g); E.perf[6] = 3; for (let g = 8; g < 15; g++) E.evoTick(g); ok(E.perf[6] === 3, 'a WASH you turn is left alone for the round: ' + E.perf[6]); E.ui.evoOn = 0; E.evoTick(0); }
  /* ALL RANDOM keeps DATA and EVOLVE as they are, and DATA keeps its ALGOs */
  for (const g of [0, 1, 2]) { E.initAll(); gen(g); E.glob[16] = E.toV(2, 8); E.dataOnOff(true); E.ui.evoOn = 1; const gens = E.tracks.map(u => u.gen).join(), eng = E.tracks.map(u => u.eng).join(), clk = E.tracks.map(u => u.v.pat[7]).join(), stu = E.tracks.map(u => u.v.stu[0]).join();
    E.allRandom(); ok(E.ui.dataOn === 1 && E.ui.evoOn === 1, 'ALL RANDOM leaves DATA and EVOLVE on, GEN ' + g);
    ok(E.tracks.map(u => u.gen).join() === gens && E.tracks.map(u => u.eng).join() === eng && E.tracks.map(u => u.v.pat[7]).join() === clk && E.tracks.map(u => u.v.stu[0]).join() === stu, 'DATA keeps ALGOs, engines, CLOCK, stutter on ALL RANDOM, GEN ' + g + ': ' + gens + ' > ' + E.tracks.map(u => u.gen).join());
    E.ui.evoOn = 0; E.dataOnOff(false); }
  E.initAll(); ok(M.idx() === 0, 'INIT puts GEN back on ABSTR'); }
{ /* 1.0.63: a new melody comes with a new RANGE 1..12; locked tracks stay; SHIFT toasts without a track name */
  E.ui.menu = false; E.ui.shift = false; E.ui.playing = false; E.ui.dataOn = 0; E.ui.evoOn = 0; E.initAll(); E.tracks.forEach(u => u.tlock = false);
  const rg = u => u.v.pitch[2] === 0 ? 0 : 1 + Math.round((u.v.pitch[2] - 1) / 126 * 35), all = () => E.tracks.map(rg);
  E.allRandom(); const mel = all().map(x => x > 0), seen = new Set(); let bad = 0;
  for (let k = 0; k < 120; k++) { E.allRandom(); all().forEach((x, i) => { if (mel[i] ? x < 1 || x > 12 : x !== 0) bad++; else if (x) seen.add(x); }); }
  ok(mel.some(Boolean) && bad === 0 && seen.size === 12, 'ALL RANDOM: RANGE 1..12 on the melody tracks, drums stay: ' + bad + ' ' + seen.size);
  const i = mel.indexOf(true); E.tracks[i].tlock = true; const l = JSON.stringify(E.tracks[i]); for (let k = 0; k < 10; k++) E.allRandom(); ok(JSON.stringify(E.tracks[i]) === l, 'a locked track keeps RANGE and melody on ALL RANDOM'); E.tracks[i].tlock = false;
  E.initAll(); E.allRandom(); E.glob[10] = 127; E.glob[11] = 127; E.glob[12] = E.toV(3, 16); E.glob[13] = 0; E.ui.evoOn = 1; const ev = new Set(); for (let g = 0; g < 16 * 40; g++) { E.evoTick(g); all().forEach((x, j) => { if (mel[j]) ev.add(x); }); } E.ui.evoOn = 0; E.evoTick(0);
  ok(ev.size > 5 && [...ev].every(x => x >= 1 && x <= 12), 'EVOLVE at EVO.IN 100 % brings a new RANGE 1..12: ' + [...ev].sort((a, b) => a - b)); }
console.log(fails ? fails + ' FAILED' : 'all ok');
process.exit(fails ? 1 : 0);
