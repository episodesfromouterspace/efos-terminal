// Core Principle (Lef 1 jan 2027): every knob has a category in KNOB_CAT (webapp/src/body.part) and turns the way that category says.
// Walks every page of every engine, effect and trigger ALGO in the built module, plain and with SHIFT, and fails (exit 1) on:
//   - a knob without a category
//   - a stepped knob whose screen value differs from the value it really has (DATA SPEED, 1.0.60)
//   - a choice knob whose clicks per value differ from the table's rule, at a slow turn or with 5 ticks in one message
// Usage: node move/test/knobs.mjs <outdir> [ui.js]     (move/build.py runs it after every build)
import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
const out = process.argv[2] || '/tmp/efos-knobs';
fs.mkdirSync(out, { recursive: true });
let NOW = 1e6; Date.now = () => NOW; globalThis.performance.now = () => NOW; globalThis.__adv = ms => { NOW += ms; };
globalThis.setTimeout = () => 0; globalThis.clearTimeout = () => {};
const files = {};
Object.assign(globalThis, {
  clear_screen() {}, fill_rect() {}, set_pixel() {}, print() {}, host_set_refresh_rate() {}, host_ensure_dir: () => true,
  host_file_exists: p => p in files, host_read_file: p => files[p] ?? null, host_write_file: (p, s) => { files[p] = s; return true; },
  move_midi_internal_send: () => 4, host_get_move_info: () => ({ valid: true, playing: 0, midiClockSync: 0, tempo: 120 }), move_midi_inject_to_move() {},
  host_module_set_param_blocking: () => true, host_module_set_param: () => true, host_module_get_param: () => null,
});
globalThis.__std = { SEEK_SET: 0, SEEK_END: 2, open: () => null };
globalThis.__os = { S_IFMT: 0o170000, S_IFDIR: 0o040000, readdir: () => [[], -2], stat: () => [null, -2], mkdir: () => 0, rename: () => 0, remove: () => 0 };
const src = fs.readFileSync(path.resolve(process.argv[3] || 'move/dist/efos/ui.js'), 'utf8')
  .replace("import * as _std from 'std';", 'const _std = globalThis.__std;').replace("import * as _os from 'os';", 'const _os = globalThis.__os;');
const tmp = path.join(out, 'ui-knobs.mjs'); fs.writeFileSync(tmp, src + '\nglobalThis.__ev=c=>eval(c);');
await import(pathToFileURL(tmp).href);
globalThis.init(); for (let i = 0; i < 20; i++) globalThis.tick();

const res = JSON.parse(globalThis.__ev(`(()=>{
render=()=>{};sync=()=>{};pushUndo=()=>{};toast=()=>{};draw=()=>{};
const snap=()=>JSON.stringify({tr:tracks,glob:glob,perf:perf,ss:sendShared,st:stutShared,d:[ui.dataOn||0,ui.evoOn||0,ui.dataRec||0]});
const put=(d,s)=>{for(const k of Object.keys(d))if(!(k in s))delete d[k];Object.assign(d,s);};
const load=s=>{const o=JSON.parse(s);o.tr.forEach((t,i)=>put(tracks[i],t));o.glob.forEach((v,i)=>glob[i]=v);o.perf.forEach((v,i)=>perf[i]=v);o.ss.forEach((a,i)=>a.forEach((v,j)=>sendShared[i][j]=v));o.st.forEach((v,i)=>stutShared[i]=v);[ui.dataOn,ui.evoOn,ui.dataRec]=o.d;
  ui.ownAcc=0;ui.ownId=null;ui.optC=null;ui.gAcc=0;ui.rgId=null;ui.stpAt=null;ui.detAcc=0;ui.semAt=null;ui.pendEng=null;ui.dataPend=0;ui.menu=false;ui.heldStep=null;ui.playing=false;};
const NOTHING_TO_PICK=['SM.INDEX'];   /* one slice: there is nothing to pick. SHIFT on a MOD destination shows OFF while it turns (as before 1.0.59) */
const missing={},wrong={},done=new Set();let knobs=0;
const txt=k=>String(knobInfo(k,{}).txt);
const msg=(k,d)=>{__adv(200);turn(k,d);};
const measure=(ctx,k,id)=>{const cat=catOf(id);if(!isChoice(cat))return;
  const key=id+'/'+ui.shift+'/'+tracks[ui.sel].eng;if(done.has(key))return;done.add(key);
  const s0=snap(),pos=[ui.cat,ui.cp[ui.cat]],sh=ui.shift;const back=()=>{load(s0);goPage(pos[0],pos[1]);ui.shift=sh;ui.playing=id==='RPT.T';};   /* LOOP.N turns only while playing, DATA ON waits for the bar line then */
  for(const d of [1,5]){back();let last=null,same=0;for(let n=0;n<900&&same<80;n++){msg(k,-16);const x=txt(k);if(x===last)same++;else{same=0;last=x;}}
    ui.ownAcc=0;if(ui.optC)ui.optC.acc=0;ui.gAcc=0;__adv(3000);
    let prev=txt(k),at=0,q=0;const gaps=[],n=[prev];for(let i=1;i<=1200&&q<80;i++){msg(k,d);const x=txt(k);if(x!==prev){gaps.push(i-at);at=i;prev=x;n.push(x);q=0;}else q++;}
    if(n.length<2){if(!NOTHING_TO_PICK.includes(id)&&!(sh&&/^(LFO[1-4]|ENV2?|RND[AB])[.]D$/.test(id)))wrong[id+(sh?' (SHIFT)':'')+' d='+d]=ctx+': the knob does not move';continue;}
    const sp=kSpec(k),own=sp.own&&OWN[sp.own],N=own&&ownStep(own,tracks[ui.sel])?own.n(tracks[ui.sel]):n.length;   /* two values may share a text: the index knows */
    const W=knobClicks(id,N),want=Math.ceil(W/d),got=gaps.slice(1).sort((a,b)=>a-b)[(gaps.length-1)>>1]??gaps[0];
    /* a list can show the same text for two neighbours: then there are fewer texts than values, and the clicks follow the values */
    if(Math.abs(got-want)>(d===1?0:1))wrong[id+(sh?' (SHIFT)':'')+' d='+d]=ctx+': '+n.length+' values, '+got+' messages per value, table says '+want;}
  back();};
/* the screen shows the value the knob really has, on every step it can take */
const shows=(ctx,k,id)=>{const sp=kSpec(k),o=sp.own&&OWN[sp.own],t=tracks[ui.sel];if(!o||!o.get||!ownStep(o,t)||['DT.ON','DT.REC'].includes(sp.own))return;
  const s0=snap(),pos=[ui.cat,ui.cp[ui.cat]],sh=ui.shift;for(let i=0;i<o.n(t);i++){o.setIdx(tracks[ui.sel],i);const real=String(o.show(tracks[ui.sel],o.get(tracks[ui.sel])));if(txt(k)!==real){wrong[id+' screen']=ctx+': the screen shows '+txt(k)+', the value is '+real;break;}}
  load(s0);goPage(pos[0],pos[1]);ui.shift=sh;};
const see=ctx=>{for(const sh of [false,true]){for(let k=0;k<8;k++){ui.shift=sh;const id=knobKey(k);if(!id)continue;knobs++;if(!catOf(id))missing[id]=ctx+' knob '+(k+1);else{shows(ctx,k,id);measure(ctx,k,id);}}}ui.shift=false;};
glob[0]=0;const S0=snap();
for(const e of ENG_GRP.flatMap(g=>g[1])){const variants=e===SNARE||e===SAMPLE?[0,1,2,3]:[0];
  for(const vr of variants){load(S0);ui.sel=0;engApply(tracks[0],e);if(e===SNARE)snareAlgo(tracks[0],vr);if(e===SAMPLE)smv(tracks[0])[0]=toV(vr,4);const E0=snap();
    for(let p=0;p<CATS[2].pages.length;p++){load(E0);goPage(2,0);if(!pgOk(2,p))continue;goPage(2,p);see(ENGINES[tracks[0].eng]+' / '+CATS[2].pages[p].name);}}}
for(const c of [1,3])for(let p=0;p<CATS[c].pages.length;p++){load(S0);ui.sel=0;goPage(c,0);if(!pgOk(c,p))continue;goPage(c,p);see(CATS[c].name+' / '+CATS[c].pages[p].name);}
for(const g of ALGOS)for(let p=0;p<CATS[0].pages.length;p++){load(S0);ui.sel=0;goPage(0,0);pickGen(tracks[0],g);if(!pgOk(0,p))continue;goPage(0,p);see(ALGO_N[g]+' / '+CATS[0].pages[p].name);}
const FXP=CATS[2].pages.findIndex(p=>p.name==='FX SLOTS');
for(let sl=0;sl<2;sl++)for(let ty=0;ty<FX_RANGE.length;ty++){load(S0);ui.sel=0;fxSet(tracks[0],sl,ty);goPage(2,FXP);see('FX type '+ty);}
return JSON.stringify({knobs,choices:done.size,missing,wrong});})()`));
const bad = Object.keys(res.missing).length + Object.keys(res.wrong).length;
for (const [id, where] of Object.entries(res.missing)) console.log('NO CATEGORY:', id, '(' + where + ')');
for (const [id, why] of Object.entries(res.wrong)) console.log('WRONG TURN:', id, why);
console.log(`knobs: ${res.knobs} positions walked, ${res.choices} choice knobs measured, ${bad} problems`);
process.exit(bad ? 1 : 0);
