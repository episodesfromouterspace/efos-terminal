# EFOS Terminal

A generative drum, bass and synth instrument for the Ableton Move, as a module for [Schwung](https://github.com/charlesvestal/schwung). Eight tracks write their own rhythms, melodies and sounds; you steer, mutate, record and perform them. EFOS Terminal takes over the whole Move (screen, pads, knobs and buttons).

**Version 0.118.227** (15 December 2026). This is a test version: it has not been tested widely on a Move yet.

## Install

1. Install Schwung on your Move.
2. Open the Schwung Manager in a browser on the same network: <http://move.local:7700>.
3. **Install Custom Module > From Tarball** and pick `efos-module-0.118.227.tar.gz` from this repository.
4. Start **EFOS Terminal** from Schwung's overtake modules.

Installing a newer tarball later updates EFOS; your presets and settings stay.

## Documents

- [`EFOS-Terminal-quickstart.pdf`](EFOS-Terminal-quickstart.pdf): two pages, enough to start playing.
- [`EFOS-Terminal-manual.pdf`](EFOS-Terminal-manual.pdf): the full manual.

## Audio files

**No audio files are included.** Every sound is calculated by the engine. To use your own samples, copy WAV or `.sfz` files to `/data/UserData/UserLibrary/Samples/` on the Move (any folders); wavetables go in `/data/UserData/UserLibrary/Samples/Wavetables/`. The module also contains `nosleep.mp4`, a 4-second silent 64x64 video used by the MIRROR SCREEN page to keep a phone awake; it is not a sample.

## License

MIT, see [`LICENSE`](LICENSE). Third-party code, fonts and ideas: [`THIRD-PARTY.md`](THIRD-PARTY.md).

## AI tools

EFOS Terminal, its manual and this repository were developed with Claude Code (Anthropic, Claude models).
