// Runs move/dist/efos/ui.js in Node with a stand-in for the Schwung host, presses some Move controls,
// and writes what the module sent to the DSP (cmds.txt) and screen dumps. Usage:
//   node move/test/run_ui.mjs <outdir>
import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
const out = process.argv[2] || '/tmp/efos-test';
fs.mkdirSync(out, { recursive: true });
const files = process.env.LOAD ? JSON.parse(fs.readFileSync(process.env.LOAD, 'utf8')) : {};
const fb = new Uint8Array(128 * 64);
const cmds = [];
const leds = [];
const injects = [];
let pos = { g: -1, play: 0 };
Object.assign(globalThis, {
  clear_screen: () => fb.fill(0),
  fill_rect: (x, y, w, h, v) => { for (let r = y; r < y + h; r++) for (let c = x; c < x + w; c++) if (r >= 0 && r < 64 && c >= 0 && c < 128) fb[r * 128 + c] = v ? 1 : 0; },
  set_pixel: (x, y, v) => { fb[y * 128 + x] = v ? 1 : 0; },
  print: () => {},
  host_set_refresh_rate: () => {},
  host_ensure_dir: () => true,
  host_file_exists: p => p in files,
  host_read_file: p => files[p] ?? null,
  host_write_file: (p, s) => { files[p] = s; return true; },
  move_midi_internal_send: m => { leds.push(m); return 4; },
  host_get_move_info: () => ({ valid: true, playing: injects.length < 2 ? 1 : 0, midiClockSync: 0, tempo: 120 }),   /* Move's set plays on its own clock */
  move_midi_inject_to_move: m => { injects.push(m.join(',')); },
  host_module_set_param_blocking: (k, v) => { cmds.push(v); return true; },
  host_module_set_param: (k, v) => { cmds.push(v); return true; },
  host_module_get_param: k => {
    if (k !== 'pos') return null;
    const p = [pos.g, ...Array(8).fill(pos.g < 0 ? -1 : pos.g % 16), ...Array(8).fill(Math.max(0, pos.g >> 4)), ...Array(8).fill(pos.g < 0 ? -1 : pos.g % 16), 0, -150, pos.play, 0, 1200, 120];
    return p.join(' ');
  },
});
// ui.js imports QuickJS's std and os: here a stand-in on Node's fs (FS_ROOT maps the Move's paths into a folder)
const FS_ROOT = process.env.FS_ROOT || path.join(out, 'fs'), mp = p => path.join(FS_ROOT, p);
globalThis.__std = { SEEK_SET: 0, SEEK_END: 2,
  open(p, m) { try { const fd = fs.openSync(mp(p), m.startsWith('w') ? 'w' : 'r'); let pos = 0;
    return { seek(o, w) { pos = w === 2 ? fs.fstatSync(fd).size + o : o; }, tell: () => pos,
      read(b, o, n) { const r = fs.readSync(fd, new Uint8Array(b, o, n), 0, n, pos); pos += r; return r; },
      write(b, o, n) { const r = fs.writeSync(fd, new Uint8Array(b, o, n), 0, n, pos); pos += r; return r; }, close() { fs.closeSync(fd); } }; } catch (e) { return null; } } };
globalThis.__os = { S_IFMT: 0o170000, S_IFDIR: 0o040000,
  readdir(p) { try { return [fs.readdirSync(mp(p)), 0]; } catch (e) { return [[], -2]; } },
  stat(p) { try { return [{ mode: fs.statSync(mp(p)).mode }, 0]; } catch (e) { return [null, -2]; } },
  mkdir(p) { try { fs.mkdirSync(mp(p), { recursive: true }); return 0; } catch (e) { return -1; } },
  rename(a, b) { try { fs.renameSync(mp(a), mp(b)); return 0; } catch (e) { return -1; } },
  remove(p) { try { fs.unlinkSync(mp(p)); return 0; } catch (e) { return -1; } } };
const uiSrc = fs.readFileSync(path.resolve(process.argv[3] || 'move/dist/efos/ui.js'), 'utf8')
  .replace("import * as _std from 'std';", 'const _std = globalThis.__std;').replace("import * as _os from 'os';", 'const _os = globalThis.__os;');
const uiTmp = path.join(out, 'ui-node.mjs'); fs.writeFileSync(uiTmp, uiSrc);
const mod = await import(pathToFileURL(uiTmp).href);
const screen = name => { let s = ''; for (let r = 0; r < 64; r++) { for (let c = 0; c < 128; c++) s += fb[r * 128 + c] ? '#' : '.'; s += '\n'; } fs.writeFileSync(path.join(out, name + '.txt'), s); };
const ticks = n => { for (let i = 0; i < n; i++) globalThis.tick(); };
const midi = (a, b, c) => globalThis.onMidiMessageInternal([a, b, c]);
globalThis.init();
ticks(20);
screen('01-start');
{ const t0 = Date.now(); while (Date.now() - t0 < 800) ticks(1); }
console.log('stop Move on open, injected:', injects);
// TRIGGERS page (track button 1), press PLAY, let the sequencer run
midi(0xb0, 43, 127); midi(0xb0, 43, 0); ticks(5);
midi(0xb0, 85, 127); midi(0xb0, 85, 0); ticks(5);
pos.play = 1;
for (let g = 0; g < 32; g++) { pos.g = g; ticks(4); }
screen('02-playing');
// turn knob 1 while touching it
midi(0x90, 0, 127); for (let i = 0; i < 10; i++) { midi(0xb0, 71, 3); ticks(1); } midi(0x90, 0, 0); ticks(10);
screen('03-knob1');
// ENGINE category, select track 3 with pad row 1 column 3 (top row = note 92+)
midi(0xb0, 41, 127); midi(0xb0, 41, 0); ticks(3);
midi(0x90, 94, 100); midi(0x80, 94, 0); ticks(10);
screen('04-engine-t3');
const before = cmds.length; midi(0x90, 1, 127); for (let i = 0; i < 6; i++) { midi(0xb0, 72, 2); ticks(1); } midi(0x90, 1, 0); ticks(5);
console.log('engine knob 2 -> messages:', cmds.slice(before).map(s => s.slice(0, 40)));
screen('04b-engine-knob2');
// a step button on, PERFORM page, MENU open + jog
midi(0xb0, 43, 127); midi(0xb0, 43, 0); ticks(3);
midi(0x90, 20, 100); midi(0x80, 20, 0); ticks(5);
midi(0xb0, 40, 127); midi(0xb0, 40, 0); ticks(5);
screen('05-perform');
midi(0xb0, 50, 127); midi(0xb0, 50, 0); ticks(5); midi(0xb0, 14, 1); ticks(5);
screen('06-menu');
midi(0xb0, 51, 127); midi(0xb0, 51, 0); ticks(5);
// stop
midi(0xb0, 85, 127); midi(0xb0, 85, 0); pos.play = 0; pos.g = -1; ticks(10);
globalThis.onUnload();
fs.writeFileSync(path.join(out, 'cmds.txt'), cmds.join('\n---\n'));
fs.writeFileSync(path.join(out, 'files.json'), JSON.stringify(Object.keys(files).map(k => [k, files[k].length])));
if (process.env.DUMP) fs.writeFileSync(process.env.DUMP, JSON.stringify(files));
const last = {}; for (const m of leds) last[(m[0] === 9 ? 'n' : 'c') + m[2]] = m[3];
console.log('pad LEDs top row', [92,93,94,95,96,97,98,99].map(n => last['n' + n]), 'row2', [84,85,86,87,88,89,90,91].map(n => last['n' + n]), 'steps', [...Array(16)].map((_, i) => last['n' + (16 + i)]).join(','), 'cats', [43,42,41,40].map(c => last['c' + c]));
console.log('cmd messages', cmds.length, 'bytes', cmds.reduce((a, s) => a + s.length, 0), 'led msgs', leds.length, 'files', Object.keys(files).length);
