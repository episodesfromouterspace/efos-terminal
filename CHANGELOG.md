# Changelog

All notable changes to EFOS Terminal are listed here, newest first. The latest build is always in [`latest/`](latest/).

## 1.0.66

No knob is on two PERF pages any more, apart from PROB, DEC.VAR and DEC.ALL. PERFORM 2: DENS, SWING, SCL.M, ROOT.M, GEN; the KEY page is gone. CHAOS stays where you set it: ALL RANDOM, DATA and DATA OFF no longer change it. The DATA modes are renamed: TEST is DRUMS, DPLX is DRONES, SUPER is LOWEND.

## 1.0.65

New layout of the PERF pages. PERFORM: PROB, COMP, CHAOS, FILTER, DELAY, WASH, DEC.VAR, DEC.ALL. PERFORM 2: EVO.ON, EVO.AM, EVO.IN, DATA, MODE, SPEED, DENS, GEN. New page KEY: SCL.M, ROOT.M, SWING. DEC.VAR is on knob 7 and DEC.ALL on knob 8 on EVOLVE and DATA REC too.

## 1.0.64

EVOLVE no longer changes PROB, not per track and not the main PROB. The PROB values of GEN are set by ALL RANDOM only.

## 1.0.63

A new melody now also gets a new RANGE from 1 to 12: the PITCH pad, RND.M, ALL RANDOM and EVOLVE (EVOLVE from EVO.IN above 75 %). Locked tracks keep theirs when all tracks are done (before, they got a new melody). With SHIFT the randomize and default pads say ALL NEW ... or ALL DEFAULT ..., without a track name.

## 1.0.62

R.MODE is now GEN, on PERFORM 2 knob 8, with three values. ALL RANDOM sets: ABSTR (default) main PROB 5 to 30 %, track PROB 15 to 75 %, WASH 90 to 110; RHYTHM main PROB 75 %, two tracks at 60 to 75 %, three at 35 to 55 %, three at 10 to 30 %, WASH 5; LEGACY the old random generator (it repeats itself), main PROB 50 %, track PROB 15 to 75 %, WASH 5. In all three: 9 of 10 tracks get CURVE up to 32 and NOISE up to 32 % (on SOPHIE: METAL), DRIVE gets FOLD 0 against long noise sweeps, and DATA stays on with its ALGOs. EVOLVE never changes CHAOS; in ABSTR it also moves WASH (70 to 115) and the main PROB (5 to 30 %).

## 1.0.61

New knob R.MODE (PERFORM 2, knob 4) for ALL RANDOM, EVOLVE and DATA. ABSTRACT (default) draws as before. RHYTHM spreads PROB over the tracks (T1 and one other track at 80 to 100 %, three at 35 to 60 %, three at 10 to 30 %), keeps the CLOCK at 1 in 85 % of cases, sets CHAOS to 0, never picks the ALGO DATA and picks the special delay, reverb and granular effects 1 time in 10. With RHYTHM, EVOLVE also gives a track a new PROB when it gives it new triggers (EVO.IN above 50 %). In both modes the random generator no longer repeats itself after a short while.

## 1.0.60

DATA off now gives every track back as it was when DATA went on (engine, sound, pitch, pattern, CLOCK, VAR.V, stutter), on the next bar line. Changes made while DATA was on are dropped (UNDO brings them back). A locked track is left alone, and so is the whole set after loading a preset. DATA SPEED shows the speed the tracks really have (it showed X4 for 1). Turning a knob the other way starts counting from zero.

## 1.0.59

All knobs turn by one table of categories (see How the knobs turn). EVOLVE leaves CLOCK and PROB alone. With DATA on, SHIFT + ALL (ALL RANDOM) keeps the CLOCK, so DATA SPEED stays. DATA SPEED, DYN, STUT.L and STUT.E show their own value, also with a locked track selected.

## 1.0.58

ALL RANDOM now and then picks a delay (ECHO, BBD, FREAK), a reverb or a granular effect for an FX slot (about 1 in 4).

## 1.0.57

On the EVOLVE, DATA and DATA REC pages the ALL pad (row 4 pad 8) brings ALL tracks back to default; SHIFT + ALL is still ALL RANDOM.

## 1.0.56

DEC.ALL also sets the MS-20 release, and shows the first unlocked track when the selected track is locked (DEC.VAR too).

## 1.0.55

DATA page: DATA on/off now on knob 1 (like EVOLVE), REC on knob 8; MODE knob needs 3 clicks per mode; the PLAY button pulses white on every quarter note while playing.

## 1.0.54

BEAT BLINK is now worked out from the tempo and the time since the last step on every tick, instead of from the step messages, so it stays even at any BPM.

## 1.0.53

DATA SPEED now goes from /8 up to 1 and never faster (no X2, X3 or X4); a saved faster value is held at 1.

## 1.0.52

When EVOLVE (EVO.EN), the ENGINES pad (SHIFT) or DATA switch an engine, the DECAY and DEC.VAR of that track stay as they were (a new engine used to bring its own decay).

## 1.0.51

ALL RANDOM (SHIFT + ALL pad) no longer changes the DECAY of the tracks either.

## 1.0.50

EVOLVE no longer moves DECAY and DEC.VAR of the tracks (the DEC.ALL and DEC.VAR knobs stay put), and DATA no longer sets a long decay on the low engines when it goes on.

## 1.0.49

CAP loop: when you make the loop longer, the new bars stay silent instead of repeating (EVOLVE with EVO.AM / EVO.IN above 0 fills them in slowly).

## 1.0.48

CAP loop: a longer loop keeps what is there and the new bars stay silent (2 bars to 4 bars = the 2 bars, then 2 silent bars), and with EVOLVE on, EVO.AM and EVO.IN slowly add, move and remove hits in the loop itself, a little more the higher they are; at 0 the loop stays exactly as it is.

## 1.0.47

EVOLVE, DATA and DATA REC: the pads are still off, except ENGINES (row 3 pad 8) and ALL (row 4 pad 8, SHIFT = ALL RANDOM), which stay lit and work as on PERFORM. COMP keeps all pads off.

## 1.0.46

BEAT BLINK: a 5 by 5 box in the bottom right corner of the bottom line, always shown and filled on every quarter note (two steps on, two off); the dot in the top right is gone.

## 1.0.45

EVOLVE page: PROB moves to knob 4, EVO.EN to knob 5.

## 1.0.44

ALL RANDOM and EVOLVE now also pick the CLOCK of each track, but never faster than 1: mostly 1, otherwise /2, /3 or /4. EVOLVE page: EVOLVE ON / OFF on knob 1, then EVO.AM, EVO.IN, PROB (all tracks), EVO.EN, EVO.BR, DEC.ALL, DEC.VAR.

## 1.0.43

EVOLVE page: knob 4 is PROB, a copy of the PERFORM knob (the chance of all tracks).

## 1.0.42

TEMPO LOCK (hold DEL, press the jog wheel) now really works on the Move: the jog press opened the menu instead.

## 1.0.41

EVOLVE page: EVO.BR moves to knob 5, EVO.ON to knob 6, and DEC.ALL and DEC.VAR (the same knobs as on DATA REC, same places 7 and 8) are added, so the decay of all tracks can be set while EVOLVE runs.

## 1.0.40

BEAT BLINK: a small box in the top right corner flashes on every quarter note while the sequencer runs (1.0.46: now a 5 by 5 box in the bottom right corner, always shown, filled on every quarter note).

## 1.0.39

TEMPO LOCK: hold DEL and press the jog wheel once to lock the tempo; the jog wheel and tap tempo then leave it alone. Press again to unlock. Not saved in a preset, off at start.

## 1.0.38

CAP held: the bottom line shows the current loop (LOOP: OFF, LOOP: 1 BAR, ...) and PRESS JOG TO CHANGE.

## 1.0.37

A track LOCK now survives INIT (SHIFT + DEL) and DEL > TRACK / ALL TRACKS: the track is cleaned but stays locked until you unlock it. INIT also switches EVOLVE and DATA off.

## 1.0.36

DATA is as in 1.0.28 again: MODE knob on knob 1 (TEST, DPLX, SUPER, SYNTH) with the 1.0.28 sets, except that SNARE is replaced by HANDS. While DATA is on, EVOLVE and the ENGINES pad (SHIFT) never pick synths or SNARE.

## 1.0.35

DATA REC no longer switches itself off when its target track is locked: a locked track keeps its own source (a RADIO track stays on RADIO) and is still recorded.

## 1.0.34

DATA: the MODE knob is back on knob 1 (TEST, DPLX, SUPER, SYNTH; no SNARE, no synths in any mode); EVOLVE and the ENGINES pad pick from the engines of the chosen mode while DATA is on. DATA REC: labels REC.LEN and REC.INT, and the bottom line shows WAIT (starts in n bars), RECORDING (n bars left, with a bar) or NEXT REC IN n bars.

## 1.0.33

DATA REC: INTVL is now called REC.I (record interval, the number of bars after a recording is done before the source is recorded again); REC.L and REC.I are never the same length (the knob jumps over it).

## 1.0.32

No templates and no modes: MENU > TEMPLATES and the DATA templates of 1.0.29 to 1.0.31 are gone, and the DATA page has no MODE knob (knob 1 is empty). DATA on (knob 8) puts one set on the tracks on the next bar line (UNDO = back): engines from THUMP, WT DRUM, FM-PERC, NOISE, SOPHIE, WAVETABLE (bass) and HANDS, no SNARE and no synths, a start pick of rhythm ALGOs and a density of 3 to 6; the effects stay as they are. DATA is a layer on EVOLVE and also works without it; with DATA on EVOLVE and the ENGINES pad (SHIFT) pick engines only from the same pool.

## 1.0.31

DATA REC: while it runs, the ALGO knob of its target track shows DATA REC (the source comes from SRC, turning the knob does nothing), and a locked track is left alone: locking the target stops DATA REC.

## 1.0.30

With DATA on, EVOLVE and the ENGINES pad (SHIFT) pick engines only from the DATA pool (no synths, no SNARE), also when the template was not loaded. DATA SPEED holds longer on each value (about 8 clicks, one step per turn). EVOLVE never moves the SAMPLE source (ALGO) of a track.

## 1.0.29

MENU > TEMPLATES > DATA loads one finished set on all tracks (on the next bar line, UNDO = back): engines from a pool of deep basses and percussion (THUMP, WT DRUM, FM-PERC, NOISE, SOPHIE, WAVETABLE; no SNARE), a start pick of ALGOs, light effects only. EVOLVE keeps working and picks its engines from the same pool until a preset is loaded. The DATA page has no MODE knob any more (knob 1 is empty); DATA (knob 8) only switches the moving layer on: SPEED, DYN, CLICK, STUT.L, STUT.E. Tap tempo now gives whole BPM.

## 1.0.27

DATA is back as in 1.0.14: modes TEST, DPLX, SUPER, SYNTH with their old engine sets (no AMBI), no effect swapping and no forced melody-off. Only EVOLVE puts the heavy effects (GRAIN, SPRING, TAPE, NEBULA, VOCODER) aside as DRIVE while it runs, and gives them back when it stops. All pages, MONITOR and the other options of 1.0.26 stay.

## 1.0.26

DATA ON switches the melody off on every track (RANGE 0), so there are no musical pitch changes; AMBI is now noise, dust, low wavetables and textures. MENU > VERSION also shows where the time of a tick goes (POLL, LEDS, SEND, SCREEN FLUSH, TICK TOTAL, in ms per second).

## 1.0.25

While EVOLVE or DATA is on, the heavy effects (GRAIN, SPRING, TAPE, NEBULA, VOCODER) sit out as DRIVE to save CPU; when both are off they come back exactly as they were. Replaces the 1.0.20 swap that was permanent.

## 1.0.24

The pads below the track row are also off on COMP (PERF pages 3 to 6: EVOLVE, DATA, DATA REC, COMP).

## 1.0.23

Fix: on EVOLVE, DATA and DATA REC the pads below the track row are now really off (no light) and do nothing; in 1.0.18 to 1.0.22 the check looked at the wrong page name and never worked.

## 1.0.22

EVOLVE page: EVO.BR (the length, 1/16 to 64 bars, no OFF any more) sits on knob 7 and EVOLVE ON / OFF alone on knob 8. A new session starts on 4 BAR.

## 1.0.20

PERF pages: SEND A, SEND B, ALL ENGINE and ALL TRIGGERS removed; PERFORM 2 has only SWING, SCL.M and ROOT.M (the EVO knobs are on EVOLVE). DATA ON swaps the heavy effects (GRAIN, SPRING, TAPE, NEBULA, VOCODER) for DRIVE (UNDO brings them back). Radio SEARCH and FIND also find https-only stations and try them on plain http.

## 1.0.2 - 2026-12-16

### Added
- Two showcase PDFs (Arsenal and All Engines) in `latest/`. All PDFs (manual, quickstart, both showcases) are now also attached to the GitHub Release as separate files.
- All documents follow one naming scheme, `EFOS-Terminal-<Type>-<version>.pdf` (Manual, Quickstart, Arsenal, All-Engines), with exactly one file per document in `latest/` and in the release. The module stays `efos-module.tar.gz` in the release.

### Changed
- Text that does not fit on the screen now scrolls as a marquee: the hint line, toasts, the value of the touched knob and the picked row of a list. No sound changes.

## 1.0.1 - 2026-12-16

### Changed
- Count knobs now hold on musical values. SLICES (SAMPLE engine) and CLAPS (HANDS engine) stop on 1, 2, 4, 8, 16, 32, 64, 128 (5 clicks each) and on 3, 6, 12, 24, 48, 96 (2 clicks each).
- Other count-like knobs (TIME.M, CLOCK, loop BARS, SYNC, HEADS, VOICES) already were lists and are unchanged.

## 1.0.0 - 2026-12-16

First release. Same content as development build 0.118.227; only the version and date changed.

### Included
- Full module for Ableton Move via Schwung.
- `help.json` (on-device help) and screen reader support, as required for the Schwung catalog.
- User manual and quickstart (PDF).
