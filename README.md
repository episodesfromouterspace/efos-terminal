# EFOS Terminal

A generative drum, bass and synth instrument for the Ableton Move, as a module for [Schwung](https://github.com/charlesvestal/schwung). Eight tracks write their own rhythms, melodies and sounds; you steer, mutate, record and perform them. EFOS Terminal takes over the whole Move (screen, pads, knobs and buttons).

**Version 1.0.2** (16 December 2026).

## Highlights

- **Drums, bass and synths** with a pile of engines, all calculated by EFOS's own C engine. No samples needed.
- **Generative rhythms**: Euclidean patterns plus extra rhythm algorithms (interval, double, hemiola, phrase, Markov).
- **Mutate and evolve**: randomise, or let it drift slowly over many bars (EVOLVE).
- **Arpeggiator, trig conditions** and its own sequencer, with presets.
- **Sends and FX** on the Move's own controls, including dirty BBD and freaky delays.
- **Performance pages** for playing it live.
- **Sampler, granular and radio engines**: load your own WAV/.sfz files if you like.

## Install

1. Install Schwung on your Move.
2. Open the Schwung Manager in a browser on the same network: <http://move.local:7700>.
3. **Install Custom Module > From Tarball** and pick `efos-module-1.0.2.tar.gz` from the [`latest/`](latest/) folder.
4. Start **EFOS Terminal** from Schwung's overtake modules.

Installing a newer tarball later updates EFOS; your presets and settings stay.

## Documents

- [`latest/EFOS-Terminal-Quickstart-1.0.2.pdf`](latest/EFOS-Terminal-Quickstart-1.0.2.pdf): two pages, enough to start playing.
- [`latest/EFOS-Terminal-Manual-1.0.2.pdf`](latest/EFOS-Terminal-Manual-1.0.2.pdf): the full manual.
- [`latest/EFOS-Terminal-Arsenal-1.0.2.pdf`](latest/EFOS-Terminal-Arsenal-1.0.2.pdf) and [`latest/EFOS-Terminal-All-Engines-1.0.2.pdf`](latest/EFOS-Terminal-All-Engines-1.0.2.pdf): showcase sheets.

## Audio files

**No audio files are included.** Every sound is calculated by the engine. To use your own samples, copy WAV or `.sfz` files to `/data/UserData/UserLibrary/Samples/` on the Move (any folders); wavetables go in `/data/UserData/UserLibrary/Samples/Wavetables/`. The module also contains `nosleep.mp4`, a 4-second silent 64x64 video used by the MIRROR SCREEN page to keep a phone awake; it is not a sample.

## Source and building

The source is in this repository: `core/` (the C sound engine), `move/` (the Move module: DSP wrapper, UI glue and `build.py`), `webapp/src/` (the interface code that `build.py` packs into the module) and `fonts/`. No audio files are included.

To build the module you need Python 3 and an aarch64 cross compiler (`gcc-aarch64-linux-gnu`, `libc6-dev-arm64-cross`):

```
python3 move/build.py
```

This writes `move/dist/efos/` and `move/dist/efos-module.tar.gz`. `core/build.sh` builds the WebAssembly copy of the engine used by the tests (needs clang with the wasm32 target).

## License

EFOS Terminal's own code is licensed under the [PolyForm Noncommercial License 1.0.0](LICENSE): you may read it, build it, change it and share patches, but commercial use needs permission. Code, fonts and ideas from others keep their own licenses, listed file by file with the full texts in [`THIRD-PARTY.md`](THIRD-PARTY.md).

Releases v1.0.0 to v1.0.2 were published under the MIT License and stay under it.

## AI tools

EFOS Terminal, its manual and this repository were developed with Claude Code (Anthropic, Claude models).
