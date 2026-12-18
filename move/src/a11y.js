/* ---------- screen reader (Schwung accessibility) ----------
   Speaks what changes, the same way as Schwung's shared/screen_reader.mjs announce(): through the host's
   host_send_screenreader (D-Bus screen reader or on-device TTS), only when the host has it. Copied rather than
   imported so EFOS still loads on a host without that file. Announced: the page (key / page name), the menu
   item, the name of a touched knob, and every message on the bottom line (toast). */
let _srLast = '', _srT = 0;
function _announce(text) {
  if (typeof text !== 'string' || !text) return;
  try {
    if (typeof shadow_get_display_mode === 'function' && shadow_get_display_mode() !== 1) return;
    if (typeof host_send_screenreader !== 'function') return;
    const now = Date.now();
    if (text === _srLast && now - _srT < 1000) return;      /* the same words twice in a second: once */
    _srLast = text; _srT = now;
    host_send_screenreader(text);
  } catch (e) {}
}
const _toast0 = toast;
toast = function (msg, ms) { const r = _toast0.apply(this, arguments); _safe('a11y', () => _announce(String(msg))); return r; };
const _knobTouch0 = _knobTouch;
_knobTouch = function (k, on) { _knobTouch0(k, on); if (on) _safe('a11y', () => _announce(encName(k))); };
let _srView = '';
function _a11yView() {
  const v = ui.menu ? 'MENU ' + ui.menu : catName() + ' / ' + cpage().name;
  if (v !== _srView) { _srView = v; _announce(v.toUpperCase()); }
}
const _tick0 = globalThis.tick;
globalThis.tick = function () { _tick0(); if (_n % 10 === 5) _safe('a11y', _a11yView); };
