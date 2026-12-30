
/* ---------- MIRROR SCREEN (Lef 19 nov): a QR code with the address of Schwung's mirror page ----------
   The address uses the Move's own IP (Android phones often can't find move.local); without one it falls back to move.local.
   The QR encoder (byte mode, ECC L, versions 1..6) follows Project Nayuki's QR Code generator library (MIT,
   Copyright (c) Project Nayuki, https://www.nayuki.io/page/qr-code-generator-library). */
function _mirIp() {
  /* /proc/net/fib_trie lists every local address as "|-- a.b.c.d" followed by "/32 host LOCAL" */
  let txt = null;
  try { const f = _std.open('/proc/net/fib_trie', 'r'); if (f) { txt = f.readAsString(); f.close(); } } catch (e) {}
  if (!txt) return null;
  const L = txt.split('\n'), out = [];
  for (let i = 1; i < L.length; i++) if (/\/32 host LOCAL/.test(L[i])) {
    const m = /\|--\s*(\d+\.\d+\.\d+\.\d+)/.exec(L[i - 1]);
    if (m && !/^127\./.test(m[1]) && !/^169\.254\./.test(m[1]) && out.indexOf(m[1]) < 0) out.push(m[1]);
  }
  /* the address on the network of the default route (the wifi), read from /proc/net/route: an iPhone hotspot is 172.20.10.x,
     while 172.16.254.x is the Move's own USB link to a computer, never the phone's network (Lef 19 nov) */
  const ip2n = a => a.split('.').reduce((n, x) => n * 256 + (+x), 0);
  let rt = null;
  try { const f = _std.open('/proc/net/route', 'r'); if (f) { rt = f.readAsString(); f.close(); } } catch (e) {}
  if (rt) {
    const rows = rt.split('\n').slice(1).map(l => l.trim().split(/\s+/)).filter(r => r.length >= 8);
    const hx = h => { const v = parseInt(h, 16) >>> 0; return ((v & 255) * 16777216) + (((v >>> 8) & 255) << 16) + (((v >>> 16) & 255) << 8) + (v >>> 24); };   /* little-endian hex */
    const def = rows.find(r => r[1] === '00000000' && r[7] === '00000000');
    if (def) for (const r of rows) if (r[0] === def[0] && r[7] !== '00000000') {
      const net = hx(r[1]), mask = hx(r[7]), hit = out.find(a => ((ip2n(a) & mask) >>> 0) === ((net & mask) >>> 0));
      if (hit) return hit;
    }
  }
  const lan = out.filter(a => !/^172\.16\.254\./.test(a));
  const priv = lan.find(a => /^192\.168\./.test(a)) || lan.find(a => /^172\.20\.10\./.test(a)) || lan.find(a => /^10\./.test(a)) || lan.find(a => /^172\.(1[6-9]|2\d|3[01])\./.test(a));
  return priv || lan[0] || null;
}

const _QR_ECC = [-1, 7, 10, 15, 20, 26, 18];        /* ECC L: error-correction codewords per block, versions 1..6 */
const _QR_BLK = [-1, 1, 1, 1, 1, 1, 2];             /* ECC L: number of blocks */
function _qrMul(x, y) { let z = 0; for (let i = 7; i >= 0; i--) { z = (z << 1) ^ ((z >>> 7) * 0x11D); z ^= ((y >>> i) & 1) * x; } return z & 0xFF; }
function _qrDivisor(deg) { const r = new Array(deg).fill(0); r[deg - 1] = 1; let root = 1;
  for (let i = 0; i < deg; i++) { for (let j = 0; j < deg; j++) { r[j] = _qrMul(r[j], root); if (j + 1 < deg) r[j] ^= r[j + 1]; } root = _qrMul(root, 0x02); }
  return r; }
function _qrRem(data, div) { const r = div.map(() => 0);
  for (const b of data) { const f = b ^ r.shift(); r.push(0); div.forEach((c, i) => { r[i] ^= _qrMul(c, f); }); }
  return r; }
function _qrRaw(v) { let r = (16 * v + 128) * v + 64; if (v >= 2) { const n = Math.floor(v / 7) + 2; r -= (25 * n - 10) * n - 55; } return r; }
/* returns {size, dark(x, y)} or null when the text is too long */
function _qrMake(text) {
  const bytes = []; for (let i = 0; i < text.length; i++) bytes.push(text.charCodeAt(i) & 0xFF);
  let ver = 1, cap = 0;
  for (; ver <= 6; ver++) { cap = Math.floor(_qrRaw(ver) / 8) - _QR_ECC[ver] * _QR_BLK[ver]; if (4 + 8 + bytes.length * 8 <= cap * 8) break; }
  if (ver > 6) return null;
  /* data bits: mode 0100, 8-bit count, the bytes, terminator, pad */
  const bits = [], put = (v, n) => { for (let i = n - 1; i >= 0; i--) bits.push((v >>> i) & 1); };
  put(4, 4); put(bytes.length, 8); bytes.forEach(b => put(b, 8));
  put(0, Math.min(4, cap * 8 - bits.length)); put(0, (8 - bits.length % 8) % 8);
  const data = []; for (let i = 0; i < bits.length; i += 8) { let b = 0; for (let j = 0; j < 8; j++) b = (b << 1) | bits[i + j]; data.push(b); }
  for (let p = 0xEC; data.length < cap; p ^= 0xEC ^ 0x11) data.push(p);
  /* error correction per block, then interleave */
  const nb = _QR_BLK[ver], ecl = _QR_ECC[ver], raw = Math.floor(_qrRaw(ver) / 8), nShort = nb - raw % nb, shortLen = Math.floor(raw / nb);
  const div = _qrDivisor(ecl), blocks = [];
  for (let i = 0, k = 0; i < nb; i++) { const d = data.slice(k, k + shortLen - ecl + (i < nShort ? 0 : 1)); k += d.length;
    const e = _qrRem(d, div); if (i < nShort) d.push(0); blocks.push(d.concat(e)); }
  const cw = [];
  for (let i = 0; i < blocks[0].length; i++) blocks.forEach((b, j) => { if (i !== shortLen - ecl || j >= nShort) cw.push(b[i]); });
  /* the grid */
  const size = ver * 4 + 17, mod = [], fn = [];
  for (let y = 0; y < size; y++) { mod.push(new Array(size).fill(false)); fn.push(new Array(size).fill(false)); }
  const setF = (x, y, d) => { mod[y][x] = d; fn[y][x] = true; };
  for (let i = 0; i < size; i++) { setF(6, i, i % 2 === 0); setF(i, 6, i % 2 === 0); }
  [[3, 3], [size - 4, 3], [3, size - 4]].forEach(([cx, cy]) => {
    for (let dy = -4; dy <= 4; dy++) for (let dx = -4; dx <= 4; dx++) { const x = cx + dx, y = cy + dy, dist = Math.max(Math.abs(dx), Math.abs(dy));
      if (x >= 0 && x < size && y >= 0 && y < size) setF(x, y, dist !== 2 && dist !== 4); } });
  if (ver >= 2) { const p = size - 7;   /* versions 2..6 have one alignment pattern */
    for (let dy = -2; dy <= 2; dy++) for (let dx = -2; dx <= 2; dx++) setF(p + dx, p + dy, Math.max(Math.abs(dx), Math.abs(dy)) !== 1); }
  const format = mask => { const d = (1 << 3) | mask; let r = d; for (let i = 0; i < 10; i++) r = (r << 1) ^ ((r >>> 9) * 0x537);
    const b = ((d << 10) | r) ^ 0x5412, bit = i => ((b >>> i) & 1) !== 0;   /* ECC L = format bits 01 */
    for (let i = 0; i <= 5; i++) setF(8, i, bit(i));
    setF(8, 7, bit(6)); setF(8, 8, bit(7)); setF(7, 8, bit(8));
    for (let i = 9; i < 15; i++) setF(14 - i, 8, bit(i));
    for (let i = 0; i < 8; i++) setF(size - 1 - i, 8, bit(i));
    for (let i = 8; i < 15; i++) setF(8, size - 15 + i, bit(i));
    setF(8, size - 8, true); };
  format(0);   /* reserves the format areas before the data goes in */
  let i = 0;
  for (let right = size - 1; right >= 1; right -= 2) { if (right === 6) right = 5;
    for (let v = 0; v < size; v++) for (let j = 0; j < 2; j++) { const x = right - j, up = ((right + 1) & 2) === 0, y = up ? size - 1 - v : v;
      if (!fn[y][x] && i < cw.length * 8) { mod[y][x] = ((cw[i >>> 3] >>> (7 - (i & 7))) & 1) !== 0; i++; } } }
  const MASK = [(x, y) => (x + y) % 2 === 0, (x, y) => y % 2 === 0, (x, y) => x % 3 === 0, (x, y) => (x + y) % 3 === 0,
    (x, y) => (Math.floor(x / 3) + Math.floor(y / 2)) % 2 === 0, (x, y) => x * y % 2 + x * y % 3 === 0,
    (x, y) => (x * y % 2 + x * y % 3) % 2 === 0, (x, y) => ((x + y) % 2 + x * y % 3) % 2 === 0];
  const apply = m => { for (let y = 0; y < size; y++) for (let x = 0; x < size; x++) if (!fn[y][x] && MASK[m](x, y)) mod[y][x] = !mod[y][x]; };
  /* the mask with the lowest penalty (runs, 2x2 blocks, dark balance) */
  const score = () => { let p = 0, dark = 0;
    for (let a = 0; a < size; a++) { let rx = 1, ry = 1;
      for (let b = 1; b < size; b++) {
        if (mod[a][b] === mod[a][b - 1]) { rx++; if (rx === 5) p += 3; else if (rx > 5) p++; } else rx = 1;
        if (mod[b][a] === mod[b - 1][a]) { ry++; if (ry === 5) p += 3; else if (ry > 5) p++; } else ry = 1; } }
    for (let y = 0; y < size - 1; y++) for (let x = 0; x < size - 1; x++) { const c = mod[y][x]; if (c === mod[y][x + 1] && c === mod[y + 1][x] && c === mod[y + 1][x + 1]) p += 3; }
    for (let y = 0; y < size; y++) for (let x = 0; x < size; x++) if (mod[y][x]) dark++;
    return p + Math.floor(Math.abs(dark * 20 - size * size * 10) / (size * size)) * 10; };
  let best = 0, bestP = Infinity;
  for (let m = 0; m < 8; m++) { apply(m); format(m); const s = score(); if (s < bestP) { bestP = s; best = m; } apply(m); }
  apply(best); format(best);
  return { size, ver, dark: (x, y) => mod[y][x] };
}
/* turns Schwung's Mirror Display on when it is off (Lef 19 nov); display_mirror_get/set are Schwung's shadow-UI bindings
   (docs/API.md); without them nothing happens. Returns true when it was switched on now. */
function _mirOn() {
  try { if (typeof display_mirror_set === 'function') {
    const on = typeof display_mirror_get === 'function' ? !!display_mirror_get() : false;
    if (!on) { display_mirror_set(1); return true; } } } catch (e) {}
  return false;
}
globalThis.efosMirror = {
  on: _mirOn,
  /* our own page (move/web/efos-mirror.html, shipped in the module folder), served by Schwung's manager at module-assets (Lef 19 nov) */
  url() { const ip = _mirIp(); return 'http://' + (ip || 'move.local') + ':7700/api/remote-ui/module-assets/efos/efos-mirror.html'; },
  ip: _mirIp,
  qr: _qrMake
};
