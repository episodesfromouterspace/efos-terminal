# Changelog

All notable changes to EFOS Terminal are listed here, newest first. The latest build is always in [`latest/`](latest/).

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
