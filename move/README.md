# EFOS Terminal on Ableton Move (Schwung module)

The whole web app (v118) as a Schwung **overtake** module: it takes over the Move's screen, pads, knobs and buttons.

## Install

Schwung Manager (http://move.local:7700) > **Install Custom Module** > **From Tarball** > `efos-module.tar.gz`
(in `move/dist/`). EFOS appears under the overtake modules. Exit: **Shift + touch Volume + Jog click**.
Back suspends it and the sequencer keeps playing; Shift + Back quits.

## Controls

The same as the web app, on the Move's own controls:

| Web app | Move |
|---|---|
| 4 left keys TRIGGERS / PITCH / ENGINE / PERF (keys 9 0 - =) | the 4 track buttons left of the pads, top to bottom |
| pads 4 x 8, steps 1-16, knobs 1-8 | pads, step buttons, knobs (touch = show the knob) |
| CAP REC / LOOP MUTE / DEL COPY / UNDO SHIFT | Capture, Sample / Loop, Mute / Delete, Copy / Undo, Shift |
| MENU, BACK (<), PLAY, REC | Menu, Back, Play, Record |
| < > and + - | Left / Right and Up / Down |
| jog (tempo, menus), jog press, volume | jog wheel, jog click, volume knob |

## MIDI clock

When the Move follows an external MIDI clock, EFOS follows it 1:1: **Start** = play from step 1, **Stop** = stop and
back to step 1. Steps stay locked to the clock ticks (6 per 16th): the step clock is pulled onto the incoming clock,
a big gap jumps at once. The tempo is measured over the last 4 beats and held until the clock really changes, so synced
delays and LFOs do not warble. PLAY on EFOS while a clock ticks (no START seen) starts at once and stays on the clock.
When EFOS opens while Move's own set plays on Move's own clock, Move's transport is stopped first (room for EFOS);
when Move follows an external clock it keeps running and EFOS follows.

## Storage

Settings, presets and the last state are files in `/data/UserData/schwung/efos/` (they survive module updates).

## Build

`python3 move/build.py` (needs `aarch64-linux-gnu-gcc`): `ui.js` = `webapp/src` with `move/src/*.js` around it,
`dsp.so` = `core/` with `move/dsp/efos_plugin.c`, built without a C library (no dependencies on the Move).
Tests: `node move/test/run_ui.mjs <dir> move/dist/efos/ui.js` (UI with a stand-in host) and `move/test/dsp_test.c`
(DSP built for the computer: sound, MIDI clock follow, START/STOP).

## Not on the Move yet

MIDI notes in / out (the web app's MIDI menu), LOAD / EXPORT of preset files, mouse-over labels.
