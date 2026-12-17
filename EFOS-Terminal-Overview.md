# EFOS Terminal: Overview

**EFOS Terminal** (Episodes From Outerspace) is a playfield with a very wide palette of sounds, for the Ableton Move via [Schwung](https://github.com/charlesvestal/schwung). It is a performative, generative drum synth, synthesizer and sampler, plus an effects box. Eight tracks write their own rhythms, melodies and sounds, and you steer, mutate, record and perform them. It takes over the whole Move: screen, pads, knobs and buttons.

Version 1.0.2. Only the module is published here; this repository contains no source code.

## Downloads and links

| What | Link |
| --- | --- |
| Release v1.0.2 | <https://github.com/episodesfromouterspace/efos-terminal/releases/tag/v1.0.2> |
| Module (direct download) | <https://github.com/episodesfromouterspace/efos-terminal/releases/download/v1.0.2/efos-module.tar.gz> |
| Module in the repo | [`latest/efos-module-1.0.2.tar.gz`](latest/efos-module-1.0.2.tar.gz) |
| Manual (direct download) | <https://github.com/episodesfromouterspace/efos-terminal/releases/download/v1.0.2/EFOS-Terminal-Manual-1.0.2.pdf> |
| Quickstart (direct download) | <https://github.com/episodesfromouterspace/efos-terminal/releases/download/v1.0.2/EFOS-Terminal-Quickstart-1.0.2.pdf> |
| Arsenal (direct download) | <https://github.com/episodesfromouterspace/efos-terminal/releases/download/v1.0.2/EFOS-Terminal-Arsenal-1.0.2.pdf> |
| All Engines (direct download) | <https://github.com/episodesfromouterspace/efos-terminal/releases/download/v1.0.2/EFOS-Terminal-All-Engines-1.0.2.pdf> |
| Manual in the repo | [`latest/EFOS-Terminal-Manual-1.0.2.pdf`](latest/EFOS-Terminal-Manual-1.0.2.pdf) |
| Quickstart in the repo | [`latest/EFOS-Terminal-Quickstart-1.0.2.pdf`](latest/EFOS-Terminal-Quickstart-1.0.2.pdf) |
| Arsenal in the repo | [`latest/EFOS-Terminal-Arsenal-1.0.2.pdf`](latest/EFOS-Terminal-Arsenal-1.0.2.pdf) |
| All Engines in the repo | [`latest/EFOS-Terminal-All-Engines-1.0.2.pdf`](latest/EFOS-Terminal-All-Engines-1.0.2.pdf) |
| Changelog | [`CHANGELOG.md`](CHANGELOG.md) |
| README (install steps) | [`README.md`](README.md) |
| `release.json` (used by Schwung) | [`release.json`](release.json) |

## The 23 engines

**Drums**
- **THUMP**: kick, 9 algos (PURE, STACK, WAVE, SKIN, SLAM, BITS, TRANS, 808, 909). After the Omega kick models (James Fish) and the Plaits 808 bass drum (Mutable Instruments).
- **SNARE**: body, ring and wires; 808, 909, XXX (FM body with cross-mod), 000; wires WHITE, PINK, CLAP, BLACK. After the Mutable Instruments Plaits 808 and 909 snares.
- **FM-PERC**: 2-operator FM drums (ratio, index, fold, drive, noise).
- **SOPHIE**: metal FM, 6 models (FUSE, STACK, SPLIT, SHARD, PIPE, BOOM). After Sophie by mestela.
- **HANDS**: claps, from one hand to applause (1-40 claps).
- **WT DRUM**: wavetable one-shot. After the gin wavetable oscillator (Roland Rabien), via TinyHouse.

**Bass**
- **ACID**: 303-style bass with per-step accent and slide. After Open303 (Robin Schmidt) and the Devil Fish decay (Robin Whittle).
- **SHARK**: Moog-style mono bass, 24 dB ladder. After the transistor ladder model (Antti Huovilainen).
- **SID**: C64 chip bass, 6581 or 8580, own arp at the 50 Hz frame rate. After the MOS SID chip, port of jsSID (Hermit).
- **101**: mono bass with sub, 4-pole resonant filter, LFO, arp and slide. After the Roland SH-101.
- **MS-20**: mono synth, 2 VCOs, HP + LP filters, 2 envelopes. After the Korg MS-20.

**Synth**
- **J60**: poly chord synth (SINGLE, TRIAD, SPREAD, DEEP), chords that always fit the scale, chorus, analog drift. After the Roland Juno-60 / 106.
- **POLYSIX**: 6-voice poly with ensemble and arp. After the Korg Polysix.
- **HIVE**: 8-oscillator swarm (ORGAN, STRING, DRONE, REED, METAL, CHIP, GRAIN, NOISE). After the Eowave Quadrantid Swarm.
- **WAVETABLE**: 2-layer oscillator with FM, ring, scan, unison and warp modes. After the gin wavetable oscillator (Roland Rabien), via TinyHouse.

**Texture**
- **TEX**: wavetable textures (FM, RING, SYNC, SWARM).
- **DUST**: crackle, pops and odd tones from a chaotic oscillator ringing 4 resonators; drone mode.
- **MATTER**: "black matter", broken and atonal (VOICE, CRACK, SCRAPE, RUMBLE, DRIFT, DROP, BREAK).
- **NOISE**: 12 noise types with 3 variations each, five filter models and a 4-core filter. After the Intellijel Cascadia ALT noise and the Make Noise QPAS principle.
- **GRAINBRAIN**: granular sampler with 1-4 heads; load a WAV or .sfz, or record. After Mutable Instruments Clouds (grain reverb).

**FX**
- **TANK**: two filters you play, with ping or noise excitation and feedback howl; also a grid FX. After the Sherman Filterbank 2 and Malefond court-cirKuit.
- **NEBULA**: grains cut live from another track or its own oscillator. After Mutable Instruments Clouds.

**Sample**
- **SAMPLE**: 4 sources (MIC, RADIO, FILE, BUFFER), slicer and recorder.

## What it can do

- **Rhythm**: 10 rhythm algos (EUCL, TURING, ALG.G with a 16-groove library, ROLL, OTOMAT, INTERV, DOUBLE, HEMIOL, PHRASE, MARKOV). Per track: density, rotate, probability, length 1-128, clock divide/multiply, pattern variations, trig conditions per step and P-locks.
- **Melody and pitch**: 40 scales in 4 groups (basic, conventional, dissonant, microtonal), a global key, harmony modes, melody variations and generators, and a Turing-machine melody.
- **Arpeggiator**: modes UP, DOWN, UP/DN, RND, ORDER; rates 1/4 to 1/64 with triplets; octaves, gate, swing and hold. The 101, MS-20, POLYSIX and SID have their own arps.
- **Modulation**: 4 LFOs per track, 2 envelopes, 2 random sources, and motion recording of any knob.
- **Effects**: 28 grid FX (filter, distortion, dynamics, modulation, delay, reverb, granular, stereo), 2 insert slots per track, and 2 sends (A and B) with 14 send types, plus a channel strip with EQ, saturation and compressor, sidechain from any track to any, and a master section with a glue/punch/smash compressor and limiter.
- **Sampling**: microphone and line-in recording, internet radio (with search and 3 station memories), a file browser for WAV and .sfz instruments, up to 128 slices, wavetables from the built-in tables, your own recordings or any WAV, and granular playback. No audio files are included.
- **Mutate and evolve**: MUTATE per track (sound, triggers, pitch, length, FX, probability, chaos), BACK to undo one part, ALL RANDOM, and EVOLVE, which does ALL RANDOM in slow motion over 8-64 bars.
- **Performance**: capture and loop the last 1-8 bars, mute and solo, group mute, stutter and note repeat, sweeps, a preset looper and song mode.
- **Presets**: 64 slots, load patterns only or sounds only, rename, overwrite, automatic backups, and 16 steps of undo/redo.
- **MIDI and sync**: MIDI clock in and out, USB-A controllers (Faderfox EC4 / UC4 / E16, ATOV Faderpunk), MIDI learn with saved mappings, and a MIDI monitor.
- **Screen and access**: 4x5 pixel UI with touch-a-knob names and values, screensaver, screen mirror to a phone via QR code, screen reader speech and built-in help pages.

For the full detail, see the [manual](latest/EFOS-Terminal-Manual-1.0.2.pdf).
