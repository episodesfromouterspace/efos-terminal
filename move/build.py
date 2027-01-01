"""Build EFOS Terminal as a Schwung overtake module for Ableton Move.

  python3 move/build.py            -> move/dist/efos/ (module.json, ui.js, dsp.so) and move/dist/efos-module.tar.gz

ui.js = the web app's own code (webapp/src) with a stand-in for the page (move/src/prelude.js), the sound
part swapped for the module's DSP (move/src/glue.js) and the Move layer (move/src/postlude.js).
dsp.so = the EFOS core (core/) with the Schwung plugin wrapper (move/dsp/efos_plugin.c), built for aarch64
without a C library. Needs aarch64-linux-gnu-gcc."""
import base64, json, os, re, shutil, subprocess, sys, tarfile

D = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(D)
OUT = os.path.join(D, 'dist', 'efos')

def read(*p):
    with open(os.path.join(ROOT, *p)) as f:
        return f.read()

def once(s, old, new):
    n = s.count(old)
    if n != 1:
        sys.exit(f'build: expected 1 x {old[:60]!r}, found {n}')
    return s.replace(old, new)

def ui_js():
    head = read('webapp', 'src', 'head.part')
    head = head[head.index('<script>') + len('<script>'):]
    body = read('webapp', 'src', 'body.part')
    body = body[:body.rindex('</script>')]
    js = head + body
    glyphs = json.dumps(json.loads(read('fonts', 'font4x5.json')), separators=(',', ':'))
    js = once(js, '__GLYPHS__', glyphs)
    js = once(js, 'function pix(e,s,k){', 'function pix(e,s,k){return e;')
    a = js.index('const WASM=Uint8Array')
    end = "document.addEventListener('pointerdown',()=>startAudio(),{capture:true});"
    b = js.index(end) + len(end)
    js = js[:a] + read('move', 'src', 'glue.js') + js[b:]
    js = once(js, 'function sync(){', 'function syncNow(){')
    js = once(js, 'function helpRender(){', 'function helpRender(){}function _helpRenderWeb(){')
    # this runtime runs no promise jobs: the storage here answers at once, so the async code runs straight through
    js = re.sub(r'\basync\s+(?=function\b|\(|[A-Za-z_$][\w$]*\s*=>)', '', js)
    js = re.sub(r'\bawait\s+', '', js)
    js = js.replace('.catch(()=>null)', '')
    js = js.replace('Promise.all(', 'PALL(')
    ver = json.loads(read('move', 'module.json'))['version']   # MENU > VERSION shows it
    return read('move', 'src', 'prelude.js') + 'const EFOS_VERSION = ' + json.dumps(ver) + ';\n' + js + '\n' + read('move', 'src', 'postlude.js') + read('move', 'src', 'samples.js') + read('move', 'src', 'wavetables.js') + read('move', 'src', 'mirror.js') + '\n' + read('move', 'src', 'a11y.js')

def dsp_so(dst):
    cc = os.environ.get('CC_AARCH64', 'aarch64-linux-gnu-gcc')
    thump = sorted(os.path.join(ROOT, 'core', 'thump', f) for f in os.listdir(os.path.join(ROOT, 'core', 'thump')) if f.endswith('.c'))
    cmd = [cc, '-O2', '-shared', '-fPIC', '-nostdlib', '-ffreestanding', '-fno-math-errno', '-fvisibility=hidden',
           '-DEFS_FREESTANDING', '-U_FORTIFY_SOURCE', '-D_FORTIFY_SOURCE=0', '-Wall', '-Wno-unused-function', '-Wno-misleading-indentation',
           '-o', dst, os.path.join(D, 'dsp', 'efos_plugin.c'), os.path.join(ROOT, 'core', 'efs_wasm_libc.c'), *thump, '-lgcc']
    subprocess.run(cmd, check=True)

def main():
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(OUT)
    with open(os.path.join(OUT, 'ui.js'), 'w') as f:
        f.write(ui_js())
    shutil.copy(os.path.join(D, 'module.json'), OUT)
    shutil.copy(os.path.join(D, 'help.json'), OUT)          # on-device help (Schwung shows it per module)
    shutil.copy(os.path.join(ROOT, 'LICENSE'), OUT)
    shutil.copy(os.path.join(ROOT, 'THIRD-PARTY.md'), OUT)
    for f in os.listdir(os.path.join(D, 'web')):   # the mirror page and its keep-awake video, served by Schwung at module-assets/efos/
        shutil.copy(os.path.join(D, 'web', f), OUT)
    dsp_so(os.path.join(OUT, 'dsp.so'))
    # every knob has a category and turns the way KNOB_CAT says (Core Principle, Lef 1 jan 2027): no package otherwise
    tgz = os.path.join(D, 'dist', 'efos-module.tar.gz')
    if os.path.exists(tgz):
        os.remove(tgz)
    if subprocess.run(['node', os.path.join(D, 'test', 'knobs.mjs'), os.path.join(D, 'dist', 'knobtest'), os.path.join(OUT, 'ui.js')]).returncode:
        sys.exit('build: knob test failed')
    shutil.rmtree(os.path.join(D, 'dist', 'knobtest'), ignore_errors=True)
    with tarfile.open(tgz, 'w:gz') as t:
        t.add(OUT, arcname='efos')
    print('built', tgz, os.path.getsize(tgz), 'bytes')

if __name__ == '__main__':
    main()
